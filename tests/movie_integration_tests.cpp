#include "SmsMultitapFixture.h"
#include "core/LibretroHost.h"
#include "core/MovieSession.h"
#include "core/TasInputEditor.h"
#include "core/TasController.h"
#include <QThread>
#include "core/TasPlayback.h"
#include "core/RewindBuffer.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLibrary>
#include <QTemporaryDir>
#include <QtEndian>
#include <array>
#include <cstdio>
#include <chrono>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
void require(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
void writeFile(const QString& path, const QByteArray& data) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(data) == data.size(),
            "could not create fixture");
}
QByteArray readFile(const QString& path) {
    QFile file(path); require(file.open(QIODevice::ReadOnly), "could not read fixture");
    return file.readAll();
}
// Original v1 slot checkpoints contained three button masks per RLE run.
QByteArray asLegacyCheckpoint(const QByteArray& modern) {
    require(modern.size() >= 72+32 && modern.left(8) == QByteArrayLiteral("KRMCHK01") &&
            qFromLittleEndian<quint32>(modern.constData()+8) == 2,
            "modern checkpoint fixture invalid");
    const quint32 count = qFromLittleEndian<quint32>(modern.constData()+68);
    require(quint64(modern.size()) == 72 + quint64(count)*45 + 32,
            "modern checkpoint length invalid");
    QByteArray old = modern.left(72);
    qToLittleEndian<quint32>(1, old.data()+8);
    for (quint32 i = 0; i < count; ++i) {
        const char* run = modern.constData()+72+qsizetype(i)*45;
        old.append(run,10); old.append(run+20,25);
    }
    old.append(QCryptographicHash::hash(old,QCryptographicHash::Sha256));
    return old;
}
void makeSlotCheckpointLegacy(const QString& path) {
    const QByteArray slot = readFile(path);
    require(slot.size() >= 40+36 && slot.left(8) == QByteArrayLiteral("KRMSLOT1"),
            "movie slot fixture invalid");
    QByteArray payload = slot.mid(40);
    const quint32 state = qFromBigEndian<quint32>(payload.constData());
    const quint32 prefix = qFromBigEndian<quint32>(payload.constData()+4);
    require(quint64(36)+state+prefix <= quint64(payload.size()),
            "movie slot prefix range invalid");
    const QByteArray old = asLegacyCheckpoint(payload.mid(36+state,prefix));
    payload.replace(36+state,prefix,old);
    qToBigEndian<quint32>(quint32(old.size()),payload.data()+4);
    writeFile(path,QByteArrayLiteral("KRMSLOT1")+
            QCryptographicHash::hash(payload,QCryptographicHash::Sha256)+payload);
}
void putLong(QByteArray& data, int at, quint32 value) { qToBigEndian(value, data.data()+at); }

// Original 68000 program: sample port A every VBlank, store its value in
// cartridge SRAM and system RAM, and use it as the next backdrop colour.
QByteArray makeInputRom(bool interlaced=false) {
    QByteArray rom(64 * 1024, char(0xff));
    putLong(rom,0,0x00ff0000); putLong(rom,4,0x00000200);
    rom.replace(0x100,16,"SEGA GENESIS    ");
    rom.replace(0x120,16,"MOVIE INPUT TEST");
    rom.replace(0x150,16,"MOVIE INPUT TEST");
    rom.replace(0x180,2,"GM");
    putLong(rom,0x1a0,0); putLong(rom,0x1a4,quint32(rom.size()-1));
    putLong(rom,0x1a8,0x00ff0000); putLong(rom,0x1ac,0x00ffffff);
    rom.replace(0x1f0,1,"U");
    rom.replace(0x1b0,2,"RA"); rom[0x1b2]=char(0xf8); rom[0x1b3]=char(0x20);
    putLong(rom,0x1b4,0x00200000); putLong(rom,0x1b8,0x0020ffff);
    int pc=0x200;
    const auto word=[&](quint16 v) { rom[pc++]=char(v>>8); rom[pc++]=char(v); };
    // VDP display and backdrop, then port A TH high.
    word(0x33fc);word(0x8004);word(0x00c0);word(0x0004);
    word(0x33fc);word(0x8144);word(0x00c0);word(0x0004);
    word(0x33fc);word(0x8700);word(0x00c0);word(0x0004);
    if(interlaced) {word(0x33fc);word(0x8c87);word(0x00c0);word(0x0004);}
    word(0x13fc);word(0x0040);word(0x00a1);word(0x0009);
    word(0x13fc);word(0x0040);word(0x00a1);word(0x0003);
    word(0x7000);
    const int waitOn=pc;
    word(0x3239);word(0x00c0);word(0x0004);
    word(0x0241);word(0x0008);
    const int branchOn=pc;word(0x6700);
    word(0x23fc);word(0xc000);word(0x0000);word(0x00c0);word(0x0004);
    word(0x33c0);word(0x00c0);word(0x0000);
    // MOVE.B $A10003,D0; copy it into RAM and SRAM for input assertions.
    word(0x1039);word(0x00a1);word(0x0003);
    word(0x33c0);word(0x00ff);word(0x0000);
    word(0x13c0);word(0x0020);word(0x0000);
    const int waitOff=pc;
    word(0x3239);word(0x00c0);word(0x0004);
    word(0x0241);word(0x0008);
    const int branchOff=pc;word(0x6600);
    const int branchAgain=pc;word(0x6000);
    for (const auto [from,to] : {std::pair{branchOn,waitOn},
                                 std::pair{branchOff,waitOff},
                                 std::pair{branchAgain,waitOn}}) {
        const int displacement=to-(from+2);
        require(displacement >= -128 && displacement <= 127 && displacement != 0,
                "fixture branch out of range");
        rom[from+1]=char(displacement & 0xff);
    }
    return rom;
}
using Memory = void* (*)(unsigned);
QByteArray observation(LibretroHost& host, Memory memory) {
    const auto& frame=host.frame();
    require(!frame.isNull(), "fixture did not render video");
    const auto* ram=static_cast<const char*>(memory(RETRO_MEMORY_SYSTEM_RAM));
    const auto* sram=static_cast<const char*>(memory(RETRO_MEMORY_SAVE_RAM));
    require(ram && sram, "fixture did not expose RAM and SRAM");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayView(reinterpret_cast<const char*>(frame.constBits()),frame.sizeInBytes()));
    hash.addData(QByteArrayView(ram,64));
    hash.addData(QByteArrayView(sram,64));
    return hash.result();
}
MovieInput inputFor(int frame, bool alternate=false) {
    MovieInput input;
    input.buttons[0]=quint16(alternate ? ((frame & 1) ? 1u<<4 : 1u<<5)
                                          : ((frame % 3) ? 1u<<0 : 1u<<7));
    return input;
}
QByteArray step(MovieSession& movie, LibretroHost& host, Memory memory,
                const MovieInput& live, QString& error) {
    require(movie.beforeFrame(live,error), qPrintable(error));
    host.runFrame(true,false); movie.afterFrame();
    return observation(host,memory);
}
// Compare edited KRM playback with an independently assembled frame vector.
// This also exercises restored SRAM, soft reset, audio and actual PAL/NTSC clocks.
void tasEditorPlayback(const QString& core,bool pal) {
    QTemporaryDir temp;require(temp.isValid(),"TAS fixture directory");
    const auto romPath=temp.filePath("tas.md");
    auto rom=makeInputRom();rom.replace(0x1f0,16,QByteArray(16,' '));rom[0x1f0]=pal?'E':'U';writeFile(romPath,rom);
    QString error;LibretroHost host(core,temp.filePath("data"));
    require(host.load(romPath,error),qPrintable(error));
    QLibrary library(core);
    const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
    require(memory,"TAS memory API");
    MovieSession movie(host,temp.path());
    require(movie.startRecording(temp.filePath("source.krm"),error,false),qPrintable(error));
    std::vector<MovieInput> model;
    for(int f=0;f<120;++f){auto in=inputFor(f);if(f==80)in.commands=MovieTape::SoftReset;
        model.push_back(in);require(movie.beforeFrame(in,error),qPrintable(error));host.runFrame(true,true);movie.afterFrame();}
    MovieTape source;require(movie.detachRecording(source,error),qPrintable(error));
    require(pal?host.fps()<51:host.fps()>59,"TAS region fixture");
    TasInputEditor editor;require(editor.importTape(source,error),qPrintable(error));
    require(editor.setButtons(40,12,0,1u<<RETRO_DEVICE_ID_JOYPAD_RIGHT,true,error),qPrintable(error));
    for(size_t f=40;f<52;++f)model[f].buttons[0]|=1u<<RETRO_DEVICE_ID_JOYPAD_RIGHT;
    require(editor.splice(60,0,{{inputFor(1),7}},error),qPrintable(error));
    model.insert(model.begin()+60,7,inputFor(1));
    require(editor.undo() && editor.redo(),"TAS redo insertion");
    MovieTape edited,reference;require(editor.exportTape(edited,error),qPrintable(error));
    require(reference.create(source.metadata(),source.initialState(),error),qPrintable(error));
    for(const auto& in:model)require(reference.append(in,error),qPrintable(error));
    auto replay=[&](MovieTape tape) {
        std::vector<QByteArray> observed;
        require(movie.playPrepared(temp.filePath("play.krm"),std::move(tape),false,error),qPrintable(error));
        for(size_t f=0;f<model.size();++f) {
            require(movie.beforeFrame({},error),qPrintable(error));host.runFrame(true,true);movie.afterFrame();
            const auto& audio=host.audio();
            observed.push_back(observation(host,memory)+QCryptographicHash::hash(audio,QCryptographicHash::Sha256));
        }
        require(movie.finish(false,error),qPrintable(error));return observed;
    };
    const auto expected=replay(std::move(reference));
    const auto editedPath=temp.filePath("edited.krm");require(edited.save(editedPath,error),qPrintable(error));
    MovieTape loaded;require(loaded.load(editedPath,error),qPrintable(error));
    const auto actual=replay(std::move(loaded));
    for(size_t f=0;f<actual.size();++f)if(actual[f]!=expected[f]){
        std::fprintf(stderr,"TAS edited mismatch PAL=%d frame=%zu picture/RAM=%d audio=%d\n",pal,f,
            actual[f].left(32)==expected[f].left(32),actual[f].mid(32)==expected[f].mid(32));break;}
    require(actual==expected,"TAS edited playback diverged from reference");
    require(editor.undo() && editor.undo(),"TAS restore original");
    require(editor.exportTape(edited,error),qPrintable(error));
    model.resize(120);
    require(edited.metadata()==source.metadata() && edited.initialState()==source.initialState(),"TAS undo changed initial data");
    for(quint64 f=0;f<source.size();++f){MovieInput a,b;require(source.inputAt(f,a)&&edited.inputAt(f,b)&&a==b,"TAS undo changed input");}
    const auto restored=replay(std::move(edited)),original=replay(std::move(source));
    for(size_t f=0;f<restored.size();++f)if(restored[f]!=original[f]){
        std::fprintf(stderr,"TAS mismatch region=%d frame=%zu picture/RAM=%d audio=%d\n",pal,f,
            restored[f].left(32)==original[f].left(32),restored[f].mid(32)==original[f].mid(32));break;}
    require(restored==original,"TAS undo changed original playback");
    std::printf("TAS edited KRM + undo playback: %s passed\n",pal?"PAL":"NTSC");
}
void tasController(const QString& core) {
    QTemporaryDir temp;require(temp.isValid(),"TAS controller directory");
    const auto rom=temp.filePath("controller.md");writeFile(rom,makeInputRom());
    QString error;LibretroHost host(core,temp.filePath("data"));require(host.load(rom,error),qPrintable(error));
    MovieSession movie(host,temp.path());TasController tas(host,movie);
    auto command=[&](TasCommand::Kind kind,quint64 first=0,quint64 count=1,qint64 value=0) {
        TasCommand c;c.kind=kind;c.first=first;c.count=count;c.value=value;
        require(tas.command(c,error),qPrintable(error));
    };
    auto settle=[&] {for(int i=0;tas.seeking() && i<10000;++i){tas.tick(error);require(error.isEmpty(),qPrintable(error));}
        require(!tas.seeking(),"controller seek stuck");};
    command(TasCommand::New);require(tas.active() && tas.snapshot().frames==300,"controller new");
    TasCommand button;button.kind=TasCommand::Buttons;button.player=1;button.mask=1;button.first=10;button.count=100;button.value=1;
    require(tas.command(button,error),qPrintable(error));settle();
    command(TasCommand::Seek,20);settle();
    TasCommand record;record.kind=TasCommand::Record;record.mask=1;record.value=1;require(tas.command(record,error),qPrintable(error));
    for(int f=0;f<50;++f) {
        if(f==10) {TasCommand save;save.kind=TasCommand::AutoSave;save.path=temp.filePath("recovery.krtas");require(tas.command(save,error),qPrintable(error));require(tas.recording(),"autosave stopped recording");}
        tas.tick(error);require(error.isEmpty(),qPrintable(error));
        MovieInput live;live.buttons[0]=1u<<8;MovieInput actual;
        require(tas.beforeFrame(live,error,&actual),qPrintable(error));
        require(actual.buttons[0]==live.buttons[0] && actual.buttons[1]==1,"record overwrote other player");
        host.runFrame(true,true);tas.afterFrame();
    }
    command(TasCommand::Play,0,1,0);
    for(int i=0;tas.busy() && i<10000;++i){tas.tick(error);require(error.isEmpty(),qPrintable(error));QThread::msleep(1);}
    require(!tas.busy(),"autosave stuck");
    {TasCommand save;save.kind=TasCommand::AutoSave;save.path=temp.filePath("recovery.krtas");require(tas.command(save,error),qPrintable(error));
        for(int i=0;tas.busy() && i<10000;++i){tas.tick(error);require(error.isEmpty(),qPrintable(error));QThread::msleep(1);}
        require(!tas.busy(),"second autosave stuck");
        TasInputEditor backup;quint64 cursor=0;require(backup.loadProject(save.path+".bak",cursor,error),qPrintable(error));
        require(cursor==30,"automatic backup did not preserve the previous project");}
    require(tas.snapshot().frames==300 && tas.snapshot().position==70,"record trimmed suffix");
    command(TasCommand::Rows,0,300);auto after=tas.snapshot();
    require(after.rows[19].buttons[0]==0 && after.rows[20].buttons[0]==256 && after.rows[69].buttons[0]==256 && after.rows[70].buttons[0]==0,"record range boundary");
    command(TasCommand::Undo);settle();auto undone=tas.snapshot();
    require(undone.rows[20].buttons[0]==0 && undone.rows[20].buttons[1]==1,"record group undo");
    command(TasCommand::Redo);settle();
    const auto reference=host.captureMovieState(false);
    command(TasCommand::Seek,0);settle();command(TasCommand::Play,0,1,1);
    for(int f=0;f<70;++f){require(tas.beforeFrame({},error),qPrintable(error));host.runFrame(true,true);tas.afterFrame();}
    require(reference==host.captureMovieState(false),"controller live and replay differ");
    command(TasCommand::Seek,298);settle();require(tas.command(record,error),qPrintable(error));
    for(int f=0;f<10;++f){MovieInput live;live.buttons[0]=1;require(tas.beforeFrame(live,error),qPrintable(error));host.runFrame(true,true);tas.afterFrame();}
    require(tas.snapshot().frames==308 && tas.snapshot().position==308,"record did not extend past previous end");
    command(TasCommand::Play,0,1,0);require(tas.recording() && !tas.playing(),"pause disarmed recording");
    command(TasCommand::Play,0,1,1);require(tas.beforeFrame({},error),qPrintable(error));host.runFrame(true,true);tas.afterFrame();
    require(tas.snapshot().frames==309,"resume recording at end");
    command(TasCommand::Close);require(!tas.active() && tas.snapshot().inputBytes==0 && tas.snapshot().cacheBytes==0,"controller close retained data");
    {auto metadata=host.movieConfiguration();metadata.insert("gameIdentity",QString(64,QLatin1Char('0')));
        MovieTape wrongGame;require(wrongGame.create(metadata,host.captureMovieState(),error),qPrintable(error));
        require(wrongGame.appendRepeated({},300,error),qPrintable(error));
        const auto path=temp.filePath("wrong-game.krm");require(wrongGame.save(path,error),qPrintable(error));
        TasCommand load;load.kind=TasCommand::Import;load.path=path;require(tas.command(load,error),qPrintable(error));
        bool rejected=false;
        for(int i=0;tas.busy() && i<10000;++i){tas.tick(error);rejected|=!error.isEmpty();QThread::msleep(1);}
        require(rejected && !tas.busy() && !tas.active() && !movie.active() && tas.snapshot().inputBytes==0 && tas.snapshot().cacheBytes==0,
            "rejected game retained editor data or session");}
    std::puts("TAS controller recording/undo/replay passed");
}
void tasPicoValues(const QString& core) {
    QTemporaryDir temp;auto rom=makeInputRom();rom.replace(0x100,16,QByteArray("SEGA PICO       ",16));
    const auto path=temp.filePath("tas.pco");writeFile(path,rom);
    QString error;LibretroHost host(core,temp.filePath("data"));require(host.load(path,error) && host.isPico(),"TAS Pico fixture");
    MovieSession movie(host,temp.path());TasController tas(host,movie);TasCommand c;c.kind=TasCommand::New;require(tas.command(c,error),qPrintable(error));
    auto value=[&](unsigned field,qint64 value,unsigned bit=0,bool accepted=true){TasCommand edit;edit.kind=TasCommand::Value;edit.first=10;edit.field=field;edit.value=value;edit.player=bit;
        require(tas.command(edit,error)==accepted,"Pico value validation");};
    value(17,4);value(40,1023);value(41,513);value(42,-320);value(43,32767);
    value(44,1,0);value(44,1,3);value(45,1,2);value(46,1,20);value(47,1,1);
    value(33,0x1c);value(34,1);value(35,3);value(36,1);
    value(40,1024,0,false);value(42,-32769,0,false);value(17,8,0,false);value(46,1,21,false);
    c.kind=TasCommand::Rows;c.first=10;c.count=1;require(tas.command(c,error),qPrintable(error));
    const auto input=tas.snapshot().rows[0];require(kr_pico_input_valid(input.pico.data()),"invalid Pico canonical input");
    require(input.pico[0]==1 && input.pico[1]==4 && input.pico[2]==9 && input.pico[3]==4,"Pico page/contact/direction fields");
    require(input.pico[4]==255 && input.pico[5]==3 && input.pico[6]==1 && input.pico[7]==2,"Pico coordinates");
    require(qint16(quint16(input.pico[12])|quint16(input.pico[13])<<8)==-320 && input.pico[10]==16 && input.pico[16]==2,"Pico mouse/accessory fields");
    c.kind=TasCommand::Seek;c.first=30;require(tas.command(c,error),qPrintable(error));while(tas.seeking()){tas.tick(error);require(error.isEmpty(),qPrintable(error));}
    const auto reference=host.captureMovieState(false);
    c.first=0;require(tas.command(c,error),qPrintable(error));while(tas.seeking()){tas.tick(error);require(error.isEmpty(),qPrintable(error));}
    c.kind=TasCommand::Play;c.value=1;require(tas.command(c,error),qPrintable(error));
    for(int i=0;i<30;++i){require(tas.beforeFrame({},error),qPrintable(error));host.runFrame(true,true);tas.afterFrame();}
    require(reference==host.captureMovieState(false),"Pico editor seek differs from playback");
    require(tas.close(error),qPrintable(error));std::puts("TAS Pico fields/validation/replay passed");
}
void tasSeeking(const QString& core,bool pal,bool woven=false) {
    QTemporaryDir temp;require(temp.isValid(),"TAS seek directory");
    const auto romPath=temp.filePath("tas-seek.md");
    auto rom=makeInputRom(woven);rom.replace(0x1f0,16,QByteArray(16,' '));rom[0x1f0]=pal?'E':'U';writeFile(romPath,rom);
    QString error;LibretroHost host(core,temp.filePath("data"));
    require(host.load(romPath,error),qPrintable(error));
    MovieSession movie(host,temp.path());
    require(movie.startRecording(temp.filePath("source.krm"),error,false),qPrintable(error));
    for(int f=0;f<360;++f) {
        auto input=inputFor(f);if(f==144 || f==297)input.commands=MovieTape::SoftReset;
        require(movie.beforeFrame(input,error),qPrintable(error));host.runFrame(true,true);movie.afterFrame();
    }
    MovieTape tape;require(movie.detachRecording(tape,error),qPrintable(error));
    if(woven) {
        auto metadata=tape.metadata();auto options=metadata.value("options").toObject();
        options.insert("genesis_plus_gx_render","double field");metadata.insert("options",options);
        MovieTape full;require(full.create(metadata,tape.initialState(),error),qPrintable(error));
        require(tape.visitRuns(0,tape.size(),[&](const MovieInput& input,quint64 count){return full.appendRepeated(input,count,error);}),qPrintable(error));
        tape=std::move(full);
    }
    struct Sample {QByteArray state,picture,audio;};std::vector<Sample> samples;
    const auto hash=[](const QByteArray& b){return QCryptographicHash::hash(b,QCryptographicHash::Sha256);};
    const auto picture=[&]{const auto& im=host.frame();return hash(QByteArray(reinterpret_cast<const char*>(im.constBits()),im.sizeInBytes()));};
    auto reference=[&](MovieTape source) {
        samples.clear();require(movie.playPrepared({},std::move(source),false,error),qPrintable(error));
        samples.push_back({hash(host.captureMovieState(false)),{}, {}});
        while(movie.position()<movie.length()) {
            require(movie.beforeFrame({},error),qPrintable(error));host.runFrame(true,true);movie.afterFrame();
            samples.push_back({hash(host.captureMovieState(false)),picture(),hash(host.audio())});
        }
        require(movie.finish(false,error),qPrintable(error));
    };
    reference(tape);const auto originalSamples=samples;
    if(woven)require(host.frame().height()>400,"TAS interlace fixture did not weave fields");
    TasInputEditor input;require(input.importTape(tape,error),qPrintable(error));
    require(input.setButtons(40,12,0,1u<<RETRO_DEVICE_ID_JOYPAD_RIGHT,true,error),qPrintable(error));
    MovieTape edited;require(input.exportTape(edited,error),qPrintable(error));reference(edited);
    const auto editedSamples=samples;samples=originalSamples;require(input.undo(),"TAS prepare original");
    constexpr qsizetype budget=128*1024;
    TasPlayback seek(host,movie,input,budget,10);require(seek.open(error),qPrintable(error));
    require(seek.status().calculatedThrough==0,"new TAS contains calculated frames");
    auto check=[&](quint64 target) {
        const auto status=seek.status();
        require(status.frameValid && !status.seeking && status.position==target,"TAS seek boundary");
        const auto actual=hash(host.captureMovieState(false));
        if(actual!=samples[target].state)std::fprintf(stderr,"TAS seek state mismatch PAL=%d target=%llu\n",pal,(unsigned long long)target);
        require(actual==samples[target].state,"TAS seek state differs");
        if(target && picture()!=samples[target].picture) {
            std::fprintf(stderr,"TAS seek picture mismatch PAL=%d woven=%d target=%llu size=%dx%d\n",pal,woven,(unsigned long long)target,host.frame().width(),host.frame().height());
            require(false,"TAS seek picture differs");
        }
        require(host.audio().isEmpty(),"TAS seek emitted intermediate audio");
        require(status.cacheBytes<=budget,"TAS cache exceeded budget");
        require(status.calculatedThrough>=target,"TAS calculated prefix lost executed frames");
        require(host.flushSaveRam(error),qPrintable(error));
    };
    auto go=[&](quint64 target,unsigned slice=17) {
        require(seek.seek(target,error),qPrintable(error));
        unsigned loops=0;
        while(seek.status().seeking) {
            require(seek.advance(error,slice,8)!=TasPlayback::Result::Failed,qPrintable(error));
            require(++loops<1000,"TAS seek did not finish");
        }
        check(target);
    };
    for(quint64 frame:{0,1,2,59,60,61,143,144,145,298,360,219,358})go(frame,frame%7+1);
    // The following live frame must continue with the same sound and state.
    require(movie.beforeFrame({},error),qPrintable(error));host.runFrame(true,true);movie.afterFrame();
    require(hash(host.audio())==samples[359].audio,"TAS seek changed subsequent PCM");
    require(hash(host.captureMovieState(false))==samples[359].state,"TAS seek changed continuation");
    go(0);require(seek.seek(360,error),qPrintable(error));
    require(seek.advance(error,7,8)==TasPlayback::Result::Working,"TAS cancel fixture finished too early");
    require(seek.cancel(error),qPrintable(error));check(movie.position());
    // Cancel immediately after restoring a cached boundary, before advancing.
    go(360);require(seek.seek(219,error),qPrintable(error));require(seek.cancel(error),qPrintable(error));check(movie.position());
    // New requests replace unfinished ones. Stale revision results never publish.
    require(seek.seek(360,error),qPrintable(error));const auto request=seek.status().request;
    go(33);require(seek.status().request>request,"TAS request identity did not change");
    require(seek.seek(360,error),qPrintable(error));
    require(input.setButtons(40,12,0,1u<<RETRO_DEVICE_ID_JOYPAD_RIGHT,true,error),qPrintable(error));
    require(!seek.status().frameValid,"TAS stale revision is visible");
    require(seek.advance(error)==TasPlayback::Result::Cancelled,"TAS edit did not cancel old seek");
    require(seek.status().calculatedThrough==40,"TAS edited input did not invalidate calculated suffix");
    samples=editedSamples;go(360);go(40);go(80);
    require(seek.status().calculatedThrough==360,"backward seek invalidated unchanged results");
    require(seek.status().checkpoints>0,"TAS checkpoints not populated");
    // Edit after a populated cache without closing; reference is independent.
    require(input.undo(),"TAS seek undo");
    require(seek.advance(error)==TasPlayback::Result::Cancelled,"TAS undo did not invalidate");
    require(seek.status().frameValid,"TAS undo left a stale image");
    samples=originalSamples;go(360);go(80);go(360);
    // Missed multiple edits conservatively invalidate all cached states.
    require(input.setButtons(30,2,0,1,true,error),qPrintable(error));
    require(input.setButtons(100,2,0,2,true,error),qPrintable(error));
    require(seek.advance(error)==TasPlayback::Result::Cancelled,"TAS revision gap not cancelled");
    require(seek.status().checkpoints==0 && seek.status().position==0 && seek.status().calculatedThrough==0,"TAS revision gap reused stale cache");
    require(input.undo() && input.undo(),"TAS undo multiple edits");go(360);
    seek.setCacheLimit(0);require(seek.status().calculatedThrough==360,"cache eviction invalidated calculated input");require(seek.status().cacheBytes==0 && seek.status().checkpoints==0,"TAS cache clear");go(145,1);
    require(seek.close(error),qPrintable(error));require(!movie.active() && !seek.status().cacheBytes,"TAS close leaked session/cache");
    std::printf("TAS seeking/cache/cancel/continuation: %s%s passed\n",pal?"PAL":"NTSC",woven?" interlace":"");
}

void temporaryMovieStates(const QString& core) {
    QTemporaryDir temp;
    require(temp.isValid(), "temporary movie fixture directory failed");
    const QString romPath = temp.filePath("temporary.md");
    const QString tapePath = temp.filePath("temporary.krm");
    writeFile(romPath,makeInputRom());
    LibretroHost host(core,temp.filePath("data"));
    QString error;
    require(host.load(romPath,error),qPrintable(error));
    QLibrary library(core);
    const auto memory = reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
    require(memory,"core memory API missing");
    MovieSession movie(host,temp.filePath("data"));
    require(movie.startRecording(tapePath,error),qPrintable(error));
    const auto initialTapeFile = readFile(tapePath);

    std::array<QByteArray,9> expected;
    for (int frame=0; frame<4; ++frame)
        expected[frame] = step(movie,host,memory,inputFor(frame),error);
    const auto early = movie.captureTemporaryState(error);
    require(!early.isEmpty(),qPrintable(error));
    require(movie.captureTemporaryState(error,early.size()-1).isEmpty() && !error.isEmpty(),
            "temporary movie checkpoint exceeded its byte limit");
    for (int frame=4; frame<8; ++frame)
        expected[frame] = step(movie,host,memory,inputFor(frame),error);
    const auto later = movie.captureTemporaryState(error);
    require(!later.isEmpty(),qPrintable(error));
    const auto clock = host.runClock();
    expected[8] = step(movie,host,memory,inputFor(8),error);

    require(movie.restoreTemporaryState(early,error) && movie.position()==4,qPrintable(error));
    for (int frame=4; frame<6; ++frame) step(movie,host,memory,inputFor(frame,true),error);
    const auto divergent = movie.captureTemporaryState(error);
    require(!divergent.isEmpty(),qPrintable(error));
    auto corrupt = later;
    corrupt[128] ^= 1; // Corrupt the core payload while leaving the input checkpoint valid.
    require(!movie.restoreTemporaryState(corrupt,error) && movie.position()==6,
            "failed temporary movie restore changed the recording cursor");
    require(movie.captureTemporaryState(error)==divergent,
            "failed temporary movie restore changed the input branch or machine");

    for (int repeat=0; repeat<2; ++repeat) {
        require(movie.restoreTemporaryState(later,error) &&
                movie.position()==8 && movie.length()==8,qPrintable(error));
        require(host.runClock().frames==clock.frames && host.runClock().ticks==clock.ticks,
                "temporary movie restore did not restore the run clock");
        require(step(movie,host,memory,inputFor(8),error)==expected[8],
                "restored movie branch diverged in the real core");
    }
    require(readFile(tapePath)==initialTapeFile,"temporary movie state wrote to the recording file");

    require(movie.finish(false,error) && movie.play(tapePath,false,error),qPrintable(error));
    for (const auto& frame : expected)
        require(step(movie,host,memory,MovieInput{},error)==frame,
                "movie playback diverged after temporary branch restoration");
    require(movie.mode()==MovieSession::Finished &&
            !movie.restoreTemporaryState(divergent,error) &&
            movie.mode()==MovieSession::Finished && movie.position()==expected.size(),
            "read-only playback accepted a divergent temporary input prefix");
    require(movie.restoreTemporaryState(later,error) && movie.mode()==MovieSession::Playback &&
            movie.position()==8 && movie.length()==expected.size(),qPrintable(error));
    require(step(movie,host,memory,MovieInput{},error)==expected[8],
            "read-only temporary seek changed the published recording");
    require(movie.rerecord(temp.filePath("temporary-fork.krm"),error),qPrintable(error));
    require(!movie.restoreTemporaryState(later,error) && movie.position()==expected.size(),
            "fork accepted a temporary state from a different recording identity");
    require(movie.finish(false,error),qPrintable(error));
}
// Original Z80 loop; a four-byte CRC fixup selects the PAL metadata rule
// without including copyrighted game code or graphics.
QByteArray makeSmsRegionFixture() {
    QByteArray rom(0x80000,char(0));
    rom.replace(0,10,QByteArray::fromHex("f331f0df2100c03418fd"));
    rom.replace(0x7ff0,8,"TMR SEGA");rom[0x7fff]=char(0x41);
    const auto crc=[&](){
        quint32 value=0xffffffff;
        static const auto table=[](){std::array<quint32,256> t{};
            for(quint32 i=0;i<256;++i){quint32 v=i;for(int n=0;n<8;++n)v=(v>>1)^((v&1)?0xedb88320u:0);t[i]=v;}return t;}();
        for(const char byte:rom)value=table[(value^quint8(byte))&255]^(value>>8);
        return value^0xffffffff;
    };
    const int fix=rom.size()-4;const quint32 initial=crc();quint32 basis[32]{},masks[32]{};
    for(unsigned bit=0;bit<32;++bit){rom[fix+int(bit/8)]=char(1u<<(bit%8));quint32 v=crc()^initial,m=quint32(1)<<bit;rom[fix+int(bit/8)]=0;
        for(int k=31;k>=0;--k)if(v&(quint32(1)<<k)){if(basis[k]){v^=basis[k];m^=masks[k];}else{basis[k]=v;masks[k]=m;break;}}}
    quint32 delta=0xc8718d40u^initial,mask=0;
    for(int k=31;k>=0;--k)if(delta&(quint32(1)<<k)){require(basis[k]!=0,"SMS fixture CRC matrix failed");delta^=basis[k];mask^=masks[k];}
    for(int i=0;i<4;++i)rom[fix+i]=char(mask>>(8*i));
    require(crc()==0xc8718d40u,"SMS region fixture CRC mismatch");return rom;
}

void smsRegionRecording(const QString& core) {
    QTemporaryDir temp;require(temp.isValid(),"SMS movie temp failed");QString error;
    const auto rom=makeSmsRegionFixture();const QString path=temp.filePath("renamed-original-fixture.sms");writeFile(path,rom);
    LibretroHost host(core,temp.filePath("data"));host.setExpansionDevices(ExpansionMode::Auto, ExpansionMode::Auto);
    require(host.load(path,error),qPrintable(error));host.runFrame();
    require(host.isMasterSystem()&&std::abs(host.fps()-50.0)<1.0,"SMS region fixture did not select PAL AUTO");
    require(host.setRegion(2,error)&&host.hardReset(error),qPrintable(error));host.runFrame();
    const double ntsc=host.fps();require(std::abs(ntsc-60.0)<1.0,"SMS manual NTSC did not override PAL metadata");
    auto metadata=host.movieConfiguration();auto options=metadata.value("options").toObject();options.insert("genesis_plus_gx_region_detect","auto");metadata.insert("options",options);
    // Simulate an older AUTO recording whose native snapshot was made at NTSC.
    const auto snapshot=host.captureMovieState();MovieTape legacy;
    const QString oldPath=temp.filePath("legacy-auto-ntsc.krm");
    require(legacy.create(metadata,snapshot,error)&&legacy.append(MovieInput{},error)&&legacy.save(oldPath,error),qPrintable(error));
    MovieSession movie(host,temp.filePath("data"));
    require(movie.play(oldPath,false,error),qPrintable(error));
    require(std::abs(host.fps()-ntsc)<1e-9&&std::abs(movie.frameRate()-ntsc)<1e-9,"legacy SMS AUTO replay lost its native NTSC cadence");
    require(host.movieConfiguration().value("options").toObject().value("genesis_plus_gx_region_detect").toString()=="ntsc-u","legacy cadence was not movie-local pinned");
    require(movie.finish(false,error),qPrintable(error));
    // A pending user AUTO change must be applied for a new recording; its old
    // live NTSC frame rate must not be treated as legacy replay metadata.
    require(host.setRegion(0,error),qPrintable(error));
    const QString newPath=temp.filePath("new-auto-pal.krm");
    require(movie.startRecording(newPath,error),qPrintable(error));const double pal=host.fps();
    require(std::abs(pal-50.0)<1.0&&std::abs(movie.frameRate()-pal)<1e-9,"new SMS recording retained stale pre-reset NTSC cadence");
    MovieTape current;require(current.load(newPath,error),qPrintable(error));
    require(std::abs(current.metadata().value("frameRate").toDouble()-pal)<1e-9,"new SMS recording did not store actual PAL rate");
    require(current.metadata().value("options").toObject().value("genesis_plus_gx_region_detect").toString()=="auto","new recording unnecessarily pinned AUTO");
    require(movie.finish(false,error)&&movie.play(newPath,false,error),qPrintable(error));
    require(std::abs(host.fps()-pal)<1e-9&&host.movieConfiguration().value("options").toObject().value("genesis_plus_gx_region_detect").toString()=="auto","current SMS PAL recording did not keep AUTO");
    require(movie.finish(false,error),qPrintable(error));
    require(readFile(path)==rom,"SMS region fixture source changed");
}

void multitapRecording(const QString& core, bool sms) {
    QTemporaryDir temp; require(temp.isValid(), "multitap movie directory failed");
    const QString romPath=temp.filePath(sms?"multitap.sms":"multitap.md");
    const QString moviePath=temp.filePath("multitap.krm");
    const QString dataPath=temp.filePath("data");
    writeFile(romPath,sms?smsMultitapFixture(true):makeInputRom());
    QString error;
    LibretroHost host(core,dataPath);
    require(host.load(romPath,error),qPrintable(error));
    QLibrary library(core);
    const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
    require(memory,"multitap fixture memory API missing");
    require(host.setControllerAdapter(ControllerAdapter::TeamPlayerBoth,error),qPrintable(error));
    for (unsigned player=0;player<8;++player) {
        host.setControllerConnected(player,true);
        require(host.controllerConnected(player),"multitap player disconnected");
    }
    require(host.controllerPlayerCount()==8,"multitap player count wrong");
    MovieSession movie(host,dataPath);
    require(movie.startRecording(moviePath,error),qPrintable(error));
    const auto topology=QJsonDocument::fromJson(movie.controllers());
    require(topology.isObject() && topology.object().value("adapter").toInt()==3 &&
            topology.object().value("controllers").toArray().size()==8,
            "active movie did not expose eight-player adapter topology");
    std::vector<MovieInput> inputs;
    std::vector<QByteArray> expected;
    for (int i=0;i<8;++i) {
        MovieInput value=inputFor(i);
        value.buttons[2]=quint16(1u<<(i%8));
        value.buttons[3]=quint16(1u<<((i+2)%8));
        value.buttons[7]=quint16(1u<<((i+4)%8));
        inputs.push_back(value);
        expected.push_back(step(movie,host,memory,value,error));
        if (i==3) require(movie.saveSlot(1,error),qPrintable(error));
    }
    require(movie.finish(false,error),qPrintable(error));
    MovieTape tape;
    require(tape.load(moviePath,error) && tape.size()==8,qPrintable(error));
    require(tape.metadata().value("adapter").toInt()==3 &&
            tape.metadata().value("controllers").toArray().size()==8,
            "recorded multitap configuration missing");
    for (int i=0;i<8;++i) {
        MovieInput read;
        require(tape.inputAt(i,read) && read==inputs[size_t(i)],
                "player three, four or eight mask lost in movie file");
    }
    require(host.setControllerAdapter(ControllerAdapter::None,error),qPrintable(error));
    require(movie.play(moviePath,false,error),qPrintable(error));
    require(host.controllerAdapter()==ControllerAdapter::TeamPlayerBoth &&
            host.controllerPlayerCount()==8,"movie playback did not restore multitap adapter");
    for (int i=0;i<8;++i) {
        MovieInput decoy; decoy.buttons.fill(0xffff);
        require(step(movie,host,memory,decoy,error)==expected[size_t(i)],
                "multitap movie playback diverged");
    }
    QImage frame; double aspect=0; bool missing=false;
    require(movie.loadSlot(1,frame,aspect,missing,error) && movie.position()==4,
            "multitap movie checkpoint did not restore");
    for (int i=4;i<8;++i) {
        MovieInput decoy; decoy.buttons.fill(0xffff);
        require(step(movie,host,memory,decoy,error)==expected[size_t(i)],
                "multitap movie checkpoint replay diverged");
    }
    require(movie.finish(false,error),qPrintable(error));
    require(movie.play(moviePath,true,error) && movie.recording() && movie.position()==8,
            "multitap movie resume failed");
    MovieInput continued=inputs.back(); continued.buttons[7]=0x8000;
    step(movie,host,memory,continued,error);
    require(movie.finish(false,error) && tape.load(moviePath,error) &&
            tape.size()==9,qPrintable(error));
    MovieInput read;
    require(tape.inputAt(8,read) && read==continued,"resumed player eight input lost");
}

void movieScriptStateFiles(const QString& core) {
    QTemporaryDir temp;
    require(temp.isValid(),"movie script fixture directory failed");
    const QString romPath=temp.filePath("script-test.md");
    const QString moviePath=temp.filePath("script-test.krm");
    const QString dataPath=temp.filePath("data");
    writeFile(romPath,makeInputRom());
    QString error;
    LibretroHost host(core,dataPath);
    require(host.load(romPath,error),qPrintable(error));
    QLibrary library(core);
    const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
    require(memory,"movie script fixture memory API missing");
    MovieSession movie(host,dataPath);
    const QByteArray scriptData("movie script data");
    QByteArray pendingScriptData, restoredScriptData;
    quint64 restoredPosition=0;
    int captures=0, validations=0, restores=0;
    host.captureScriptData=[&] { ++captures; return pendingScriptData; };
    host.validateScriptData=[&](const QByteArray& data) { ++validations; return data==scriptData; };
    host.restoreScriptData=[&](const QByteArray& data) {
        ++restores;
        restoredScriptData=data;
        restoredPosition=movie.position();
    };

    require(movie.startRecording(moviePath,error),qPrintable(error));
    const auto startFile=readFile(moviePath);
    const auto rewind=movie.captureRewind();
    const auto temporary=movie.captureTemporaryState(error);
    require(!rewind.isEmpty() && !temporary.isEmpty() &&
            movie.restoreRewind(rewind,error) && movie.restoreTemporaryState(temporary,error) &&
            captures==0 && validations==0 && restores==0,
            "internal movie snapshots called script attachment callbacks");

    for (int i=0;i<3;++i) step(movie,host,memory,inputFor(i),error);
    require(movie.saveSlot(2,error),qPrintable(error));
    const QString slot=dataPath+"/states/movies/script-test_"+QString::fromLatin1(movie.id().toHex())+"/slot2.krs";
    const auto legacy=readFile(slot);
    require(legacy.mid(76,8)!="KRSCPT01","empty script data changed the movie slot format");
    step(movie,host,memory,inputFor(3),error);
    pendingScriptData=scriptData;
    require(movie.saveSlot(2,error),qPrintable(error));
    require(readFile(slot+QStringLiteral(".bak"))==legacy && readFile(slot).mid(76,8)=="KRSCPT01",
            "movie slot did not wrap script data and preserve its previous version");
    const QString named=temp.filePath("movie checkpoint.krs");
    require(movie.saveFile(named,error),qPrintable(error));
    require(captures==3 && readFile(moviePath)==startFile,
            "movie save callbacks or native recording file changed unexpectedly");

    for (int i=4;i<7;++i) step(movie,host,memory,inputFor(i),error);
    auto corrupt=readFile(named);
    const auto stateSize=qFromBigEndian<quint32>(corrupt.constData()+40);
    require(stateSize>0 && qsizetype(76)+stateSize<=corrupt.size(),"movie state range invalid");
    corrupt[76+qsizetype(stateSize)-1]=char(corrupt.at(76+qsizetype(stateSize)-1)^1);
    corrupt.replace(8,32,QCryptographicHash::hash(corrupt.mid(40),QCryptographicHash::Sha256));
    const QString corruptPath=temp.filePath("corrupt movie checkpoint.krs");
    writeFile(corruptPath,corrupt);
    QImage savedFrame; double aspect=0; bool missing=false;
    const auto before=host.serialize();
    require(!movie.loadFile(corruptPath,savedFrame,aspect,missing,error) && !missing &&
            movie.position()==7 && movie.length()==7 && host.serialize()==before &&
            validations==1 && restores==0, "invalid movie script attachment changed the recording or core");

    // A valid envelope/checksum must not let compressed pixels exceed their
    // declared dimensions, or mutate the live core/timeline on rejection.
    auto pixels=legacy.mid(40);
    const auto pixelOffset=36+qFromBigEndian<quint32>(pixels.constData())+
        qFromBigEndian<quint32>(pixels.constData()+4);
    const auto imageBytes=qFromBigEndian<quint32>(pixels.constData()+12)*
        qFromBigEndian<quint32>(pixels.constData()+16)*4;
    require(imageBytes>0,"movie checkpoint has no thumbnail for malformed-stream check");
    auto packed=qCompress(QByteArray(qsizetype(imageBytes)+1,'x'),1);
    qToBigEndian<quint32>(imageBytes,packed.data());
    pixels.truncate(pixelOffset); pixels.append(packed);
    qToBigEndian<quint32>(quint32(packed.size()),pixels.data()+8);
    writeFile(corruptPath,QByteArrayLiteral("KRMSLOT1")+
        QCryptographicHash::hash(pixels,QCryptographicHash::Sha256)+pixels);
    require(!movie.loadFile(corruptPath,savedFrame,aspect,missing,error) && !missing &&
            movie.position()==7 && movie.length()==7 && host.serialize()==before &&
            restores==0 && validations==1,"bad movie thumbnail changed the recording or core");

    require(movie.loadFile(named,savedFrame,aspect,missing,error) && !savedFrame.isNull() && aspect>0,
            qPrintable(error));
    require(movie.position()==4 && movie.length()==4 && restoredPosition==4 &&
            restoredScriptData==scriptData && validations==2 && restores==1,
            "named movie checkpoint did not restore script data after branching");
    require(movie.loadSlot(2,savedFrame,aspect,missing,error) && scriptData==restoredScriptData &&
            restores==2 && validations==3, "movie quick load lost script data");
    require(movie.loadFile(slot+QStringLiteral(".bak"),savedFrame,aspect,missing,error) &&
            movie.position()==3 && movie.length()==3 && restoredPosition==3 &&
            restoredScriptData.isEmpty() && restores==3 && validations==3,
            "legacy movie slot did not restore its branch and reset script data");
    require(movie.finish(false,error) && captures==3 && restores==3 && validations==3,
            "finishing the recording called script attachment callbacks");
}

void integration(const QString& core) {
    QTemporaryDir temp; require(temp.isValid(), "temporary directory failed");
    const QString romPath=temp.filePath("movie-test.md");
    const QString moviePath=temp.filePath("original.krm");
    const QString forkPath=temp.filePath("branch.krm");
    const QString dataPath=temp.filePath("data");
    writeFile(romPath,makeInputRom());
    QString error;
    LibretroHost host(core,dataPath);
    require(host.load(romPath,error),qPrintable(error));
    QLibrary library(core);
    const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
    require(memory,"core memory API missing");
    require(host.cheatsSupported(),"movie fixture requires cheat-capable core");
    require(host.setCheats({{QStringLiteral("00FF00:0000"),QStringLiteral("disabled test code"),false}},error),
            qPrintable(error));
    const auto recordedConfig=host.movieConfiguration();
    require(!recordedConfig.isEmpty(),"movie config was empty");
    require(host.saveState(0,error),qPrintable(error));
    const QString normalState=dataPath+"/states/movie-test.slot0.krs";
    const QByteArray normalBytes=readFile(normalState);
    MovieSession movie(host,dataPath);
    require(movie.startRecording(moviePath,error),qPrintable(error));
    require(movie.recording() && movie.position()==0 && host.movieConfiguration()==recordedConfig,
            "recording did not start from saved configuration");
    std::vector<QByteArray> expected;
    for (int i=0;i<10;++i) expected.push_back(step(movie,host,memory,inputFor(i),error));
    require(movie.saveSlot(0,error),qPrintable(error));
    require(movie.occupiedSlots() & 1u,"movie slot was not created");
    MovieTape slotMovie;
    require(slotMovie.load(moviePath,error),qPrintable(error));
    const QString sourceSlot=dataPath+"/states/movies/original_"+
        QString::fromLatin1(slotMovie.id().toHex())+"/slot0.krs";
    require(!QFileInfo::exists(sourceSlot + QStringLiteral(".bak")),
            "first movie quick save unexpectedly created a backup");
    makeSlotCheckpointLegacy(sourceSlot); // Exercise embedded v1 checkpoint during record and replay.

    const auto rewind=movie.captureRewind();
    require(!rewind.isEmpty(),"movie rewind snapshot unavailable");
    for (int i=10;i<16;++i) step(movie,host,memory,inputFor(i),error);
    require(movie.position()==16,"recording cursor did not advance");
    require(movie.restoreRewind(rewind,error) && movie.position()==10,qPrintable(error));
    for (int i=10;i<13;++i) step(movie,host,memory,inputFor(i,true),error);
    QImage savedFrame; double aspect=0; bool missing=false;
    require(movie.loadSlot(0,savedFrame,aspect,missing,error),qPrintable(error));
    require(movie.position()==10 && !savedFrame.isNull() && aspect>0,
            "movie slot did not restore its prefix and frame");
    const QString backupTestSlot = QFileInfo(sourceSlot).dir().filePath(QStringLiteral("slot1.krs"));
    require(movie.saveSlot(1,error),qPrintable(error));
    const QByteArray firstMovieSlot = readFile(backupTestSlot);
    error.clear();
    require(movie.saveSlot(1, error), qPrintable(error));
    require(readFile(backupTestSlot + QStringLiteral(".bak")) == firstMovieSlot,
            "movie quick slot backup did not preserve the previous save");
    const QByteArray secondMovieSlot = readFile(backupTestSlot);
    for (int i=10;i<14;++i) expected.push_back(step(movie,host,memory,inputFor(i,true),error));
    error.clear();
    require(movie.saveSlot(1, error), qPrintable(error));
    require(readFile(backupTestSlot + QStringLiteral(".bak")) == secondMovieSlot,
            "movie quick slot backup did not roll forward exactly once");
    const QByteArray thirdMovieSlot = readFile(backupTestSlot);
    require(QFile::remove(backupTestSlot + QStringLiteral(".bak")), "could not remove movie test backup");
    require(QDir().mkpath(backupTestSlot + QStringLiteral(".bak")), "could not block movie test backup path");
    error.clear();
    require(!movie.saveSlot(1, error) && !error.isEmpty(),
            "movie quick slot overwrote primary after backup failure");
    require(readFile(backupTestSlot) == thirdMovieSlot, "backup failure changed movie quick slot");
    require(QDir().rmdir(backupTestSlot + QStringLiteral(".bak")), "could not remove movie test backup directory");
    const auto savedClock=host.runClock();
    require(savedClock.frames==movie.position() && savedClock.ticks>0,
            "movie finish did not capture its elapsed frame clock");
    require(movie.finish(false,error),qPrintable(error));
    require(readFile(normalState)==normalBytes,"movie slot changed a normal quick state");
    require(host.movieConfiguration()==recordedConfig,"recording left a configuration overlay");

    // Make local preferences differ from the recording. Replay must use the
    // recorded configuration, then restore the user's current preferences.
    require(host.setRegion(3,error),qPrintable(error));
    require(host.setControllerConnected(1,true),"test topology did not change");
    require(host.setCheats({{QStringLiteral("00FF02:0000"),QStringLiteral("user code"),false}},error),
            qPrintable(error));
    const auto liveConfig=host.movieConfiguration();
    require(liveConfig!=recordedConfig,"test did not change live preferences");
    require(movie.play(moviePath,false,error),qPrintable(error));
    require(host.movieConfiguration()==recordedConfig,"replay did not apply recorded configuration");
    const QString savePath=dataPath+"/saves/movie-test.srm";
    const auto diskBattery=readFile(savePath);
    for (size_t i=0;i<expected.size();++i) {
        MovieInput decoy=inputFor(int(i),true); decoy.buttons[0]=0xffff;
        require(step(movie,host,memory,decoy,error)==expected[i],
                "replay future video or CPU/RAM diverged");
    }
    require(movie.mode()==MovieSession::Finished && movie.position()==expected.size(),
            "playback did not stop at recorded end");
    require(host.pollSaveRam(1000000,error),qPrintable(error));
    require(readFile(savePath)==diskBattery,"read-only playback changed user's battery save");
    require(movie.finish(false,error),qPrintable(error));
    require(host.movieConfiguration()==liveConfig,"playback did not restore user preferences");

    // Simulate a later launch by unloading and reloading the cartridge before
    // resuming the saved end state from disk.
    host.unload();
    require(host.load(romPath,error),qPrintable(error));
    require(movie.play(moviePath,true,error),qPrintable(error));
    require(movie.recording() && movie.position()==expected.size(),"resume cursor mismatch");
    const auto resumedClock=host.runClock();
    require(resumedClock.frames==savedClock.frames && resumedClock.ticks==savedClock.ticks,
            "movie resume did not restore the clock saved at finish");
    for (int i=14;i<17;++i) expected.push_back(step(movie,host,memory,inputFor(i),error));
    require(movie.finish(false,error),qPrintable(error));
    require(movie.play(moviePath,false,error),qPrintable(error));
    for (size_t i=0;i<expected.size();++i)
        require(step(movie,host,memory,inputFor(int(i),true),error)==expected[i],
                "replay after resume diverged");
    require(movie.mode()==MovieSession::Finished,"extended playback did not finish");
    require(movie.loadSlot(0,savedFrame,aspect,missing,error),qPrintable(error));
    require(movie.position()==10,"read-only slot did not seek to saved prefix");
    const auto originalBytes=readFile(moviePath);
    require(movie.rerecord(forkPath,error),qPrintable(error));
    require(movie.recording() && movie.position()==10,"takeover did not branch at cursor");
    MovieTape originalTape, forkTape;
    require(originalTape.load(moviePath,error) && forkTape.load(forkPath,error),qPrintable(error));
    const QString originalSlot=dataPath+"/states/movies/original_"+
        QString::fromLatin1(originalTape.id().toHex())+"/slot0.krs";
    const QString forkSlot=dataPath+"/states/movies/branch_"+
        QString::fromLatin1(forkTape.id().toHex())+"/slot0.krs";
    require(QDir().mkpath(QFileInfo(forkSlot).absolutePath()),"fork slot directory failed");
    writeFile(forkSlot,readFile(originalSlot));
    require(!movie.loadSlot(0,savedFrame,aspect,missing,error) && !missing,
            "fork accepted a slot from the original movie ID");
    error.clear();
    for (int i=10;i<12;++i) step(movie,host,memory,inputFor(i),error);
    require(movie.finish(false,error),qPrintable(error));
    require(readFile(moviePath)==originalBytes,"takeover overwrote original movie");
    require(readFile(normalState)==normalBytes,"movie work changed normal quick state");

    // The same core can be shipped in two emulator releases.
    auto metadata = originalTape.metadata();
    const auto release = metadata.value("emulatorVersion").toString();
    require(!release.isEmpty(), "missing emulator release in a new recording");
    for (const bool legacy : {false, true}) {
        if (legacy) metadata.remove("emulatorVersion");
        metadata.insert(legacy ? "coreVersion" : "emulatorVersion", QStringLiteral("0.0.1"));
        const auto path = temp.filePath(legacy ? "older-format.krm" : "other-release.krm");
        MovieTape differentRelease;
        require(differentRelease.create(metadata, originalTape.initialState(), error) &&
                differentRelease.append(inputFor(0), error) && differentRelease.save(path, error),
                qPrintable(error));
        require(movie.play(path, false, error), qPrintable(error));
        const auto warning = host.movieCompatibilityWarning();
        require(warning.contains("0.0.1") && warning.contains(release), "missing release mismatch warning");
        step(movie, host, memory, {}, error);
        require(movie.mode() == MovieSession::Finished && movie.finish(false, error), qPrintable(error));
    }

    // A valid movie envelope can still contain a corrupt native snapshot.
    // Preparation has already reset the core when that snapshot is rejected;
    // the failed start must put the former live game back exactly.
    // A restored user region option is pending until one normal frame. Settle
    // it before comparing the failed-start rollback against a stable baseline.
    step(movie,host,memory,inputFor(0),error);
    const auto beforeFailedPlay=host.captureMovieState();
    const auto beforeFailedConfig=host.movieConfiguration();
    const double beforeFailedFps=host.fps();
    require(!beforeFailedPlay.isEmpty() && !host.frame().isNull(),
            "failed-start baseline unavailable");
    const auto batteryPart=[](const QByteArray& state) {
        const quint32 nativeSize=qFromBigEndian<quint32>(state.constData()+72);
        return state.mid(128+nativeSize);
    };
    const auto beforeBattery=batteryPart(beforeFailedPlay);
    const QByteArray beforeRam(static_cast<const char*>(memory(RETRO_MEMORY_SYSTEM_RAM)),64*1024);
    std::vector<QByteArray> expectedAfterFailure;
    for (int i=0;i<4;++i) expectedAfterFailure.push_back(step(movie,host,memory,inputFor(i),error));
    require(std::abs(host.fps()-beforeFailedFps)<1e-9,
            "reference frames changed settled region timing");
    require(host.restoreMovieState(beforeFailedPlay,error),qPrintable(error));
    require(std::abs(host.fps()-beforeFailedFps)<1e-9,
            "reference state restore changed settled region timing");
    auto corruptInitial=beforeFailedPlay;
    corruptInitial[corruptInitial.size()-1] ^= 1;
    MovieTape badTape;
    const QString badPath=temp.filePath("bad-initial.krm");
    require(badTape.create(beforeFailedConfig,corruptInitial,error) &&
            badTape.save(badPath,error),qPrintable(error));
    require(!movie.play(badPath,false,error),"corrupt initial state was accepted");
    error.clear();
    require(host.loaded() && host.movieConfiguration()==beforeFailedConfig &&
            std::abs(host.fps()-beforeFailedFps)<1e-9,
            "failed playback did not restore live configuration");
    require(batteryPart(host.captureMovieState())==beforeBattery &&
            QByteArray(static_cast<const char*>(memory(RETRO_MEMORY_SYSTEM_RAM)),64*1024)==beforeRam,
            "failed playback did not restore RAM or battery");
    for (int i=0;i<4;++i)
        require(step(movie,host,memory,inputFor(i),error)==expectedAfterFailure[size_t(i)],
                "failed playback changed future video or CPU/RAM");

    // Fast-forward can suppress intermediate video without changing any
    // emulated frame. Compare its final native/battery state and rendered frame
    // against ordinary playback of the same recorded input sequence.
    const QString fastPath=temp.filePath("fast-forward.krm");
    require(movie.startRecording(fastPath,error),qPrintable(error));
    for (int i=0;i<24;++i) {
        require(movie.beforeFrame(inputFor(i),error),qPrintable(error));
        host.runFrame(i==23,false); movie.afterFrame();
    }
    const auto acceleratedState=host.captureMovieState();
    const auto acceleratedFrame=observation(host,memory);
    require(!acceleratedState.isEmpty(),"accelerated movie state unavailable");
    require(movie.finish(false,error),qPrintable(error));
    require(movie.play(fastPath,false,error),qPrintable(error));
    for (int i=0;i<24;++i) {
        require(movie.beforeFrame(inputFor(i,true),error),qPrintable(error));
        host.runFrame(true,false); movie.afterFrame();
    }
    require(movie.mode()==MovieSession::Finished,"accelerated replay did not reach its end");
    require(observation(host,memory)==acceleratedFrame,
            "accelerated recording changed final video or RAM");
    require(host.captureMovieState()==acceleratedState,
            "accelerated recording changed final full state");
    require(movie.finish(false,error),qPrintable(error));

    // The app captures a full movie state and reverse delta every other frame.
    // Measure this real-core path without imposing a machine-dependent limit.
    require(movie.startRecording(temp.filePath("rewind-benchmark.krm"),error),qPrintable(error));
    RewindBuffer history; history.configure(true);
    std::chrono::nanoseconds captureTime{0}, deltaTime{0};
    const auto allStart=std::chrono::steady_clock::now();
    for (int i=0;i<120;++i) {
        require(movie.beforeFrame(inputFor(i),error),qPrintable(error));
        host.runFrame(true,false); movie.afterFrame();
        if (!(i & 1)) {
            const auto started=std::chrono::steady_clock::now();
            const auto state=movie.captureRewind();
            const auto captured=std::chrono::steady_clock::now();
            require(!state.isEmpty() && history.capture(state,host.frame(),host.aspectRatio()),
                    "movie rewind capture failed");
            const auto finished=std::chrono::steady_clock::now();
            captureTime+=captured-started; deltaTime+=finished-captured;
        }
    }
    const auto totalTime=std::chrono::steady_clock::now()-allStart;
    require(movie.finish(false,error),qPrintable(error));
    std::printf("Movie rewind benchmark: 120 frames, 60 snapshots, %.1f ms total, %.2f ms host snapshot, %.2f ms reverse delta, %lld KiB retained\n",
        std::chrono::duration<double,std::milli>(totalTime).count(),
        std::chrono::duration<double,std::milli>(captureTime).count()/60.0,
        std::chrono::duration<double,std::milli>(deltaTime).count()/60.0,
        static_cast<long long>(history.bytesUsed()/1024));
    const auto nativeStart=std::chrono::steady_clock::now();
    for (int i=0;i<60;++i) require(!host.serialize().isEmpty(),"native benchmark state failed");
    const auto nativeEnd=std::chrono::steady_clock::now();
    for (int i=0;i<60;++i) require(!host.captureMovieState().isEmpty(),"movie benchmark state failed");
    const auto fullEnd=std::chrono::steady_clock::now();
    std::printf("State capture baseline: %.2f ms native, %.2f ms full movie per snapshot; %lld/%lld KiB\n",
        std::chrono::duration<double,std::milli>(nativeEnd-nativeStart).count()/60.0,
        std::chrono::duration<double,std::milli>(fullEnd-nativeEnd).count()/60.0,
        static_cast<long long>(host.serialize().size()/1024),
        static_cast<long long>(host.captureMovieState().size()/1024));

    // Region is pending until the power reset at record start. The file must
    // retain the actual post-reset cadence, including any fractional part.
    for (const int region : {2,3}) {
        const QString ratePath=temp.filePath(QStringLiteral("region-%1.krm").arg(region));
        require(host.setRegion(region,error),qPrintable(error));
        require(movie.startRecording(ratePath,error),qPrintable(error));
        const double actual=host.fps();
        require(std::abs(actual-(region==3 ? 50.0 : 60.0))<1.0,
                "record start did not apply requested PAL/NTSC region");
        require(std::abs(movie.frameRate()-actual)<1e-9,
                "active movie rate differs from post-reset core rate");
        MovieTape rateTape;
        require(rateTape.load(ratePath,error),qPrintable(error));
        require(std::abs(rateTape.metadata().value(QStringLiteral("frameRate")).toDouble()-actual)<1e-9,
                "initial movie file stored the pre-reset frame rate");
        for (int i=0;i<3;++i) {
            require(movie.beforeFrame(inputFor(i),error),qPrintable(error));
            host.runFrame(true,false); movie.afterFrame();
        }
        require(movie.finish(false,error),qPrintable(error));
        require(rateTape.load(ratePath,error) && rateTape.resumeFrame()==3,qPrintable(error));
        require(movie.play(ratePath,true,error),qPrintable(error));
        require(movie.recording() && movie.position()==3 &&
                std::abs(movie.frameRate()-actual)<1e-9 && std::abs(host.fps()-actual)<1e-9,
                "resumed movie lost its recorded fractional frame rate");
        require(movie.finish(false,error),qPrintable(error));
    }
}

QByteArray legacySnapshot(const QByteArray& state, const QByteArray& legacyHash) {
    require(state.size() >= 128 && state.startsWith("KRMOV002") && legacyHash.size() == 32,
            "legacy snapshot source invalid");
    QByteArray old = state;
    old.replace(0,8,"KRMOV001");
    old.replace(40,32,legacyHash);
    // The native payload and its digest at offset 96 are unchanged.
    return old;
}
struct RecordedSequence {
    std::vector<QByteArray> frames;
    std::vector<QByteArray> future;
};
void verifyPlayback(const QString& core, const QString& romPath, const QString& moviePath,
                    const QString& dataPath, const RecordedSequence& expected,
                    bool expectWarning) {
    QString error;
    require(QDir().mkpath(dataPath),"compatibility playback data directory failed");
    const QString workingMovie=dataPath+QStringLiteral("/working.krm");
    writeFile(workingMovie,readFile(moviePath));
    LibretroHost host(core,dataPath);
    require(host.load(romPath,error),qPrintable(error));
    QLibrary library(core);
    const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
    require(memory,"playback core memory API missing");
    MovieSession movie(host,dataPath);
    require(movie.play(workingMovie,false,error),qPrintable(error));
    require(host.movieCompatibilityWarning().isEmpty() != expectWarning,
            "unexpected core compatibility warning on playback");
    for (size_t i=0;i<expected.frames.size();++i) {
        MovieInput decoy=inputFor(int(i),true); decoy.buttons[0]=0xffff;
        require(step(movie,host,memory,decoy,error)==expected.frames[i],
                "cross-build replay video or CPU/RAM diverged");
    }
    require(movie.mode()==MovieSession::Finished && movie.position()==expected.frames.size(),
            "cross-build playback did not finish at recorded length");
    require(movie.finish(false,error),qPrintable(error));
    require(movie.play(workingMovie,true,error),qPrintable(error));
    require(host.movieCompatibilityWarning().isEmpty() != expectWarning,
            "unexpected core compatibility warning on resume");
    require(movie.recording() && movie.position()==expected.frames.size(),
            "cross-build resume cursor mismatch");
    for (size_t i=0;i<expected.future.size();++i)
        require(step(movie,host,memory,inputFor(int(expected.frames.size()+i),true),error)==
                expected.future[i], "cross-build resumed future diverged");
    require(movie.finish(false,error),qPrintable(error));
}
void compatibility(const QString& currentCore, const QString& legacyCore) {
    QTemporaryDir temp; require(temp.isValid(),"compatibility temporary directory failed");
    const QString romPath=temp.filePath("compatibility.md");
    const QString legacyPath=temp.filePath("legacy.krm");
    const QString modernPath=temp.filePath("modern.krm");
    const QString unknownOptionPath=temp.filePath("unknown-option.krm");
    const QString appendedCore=temp.filePath("same-contract-appended.so");
    const QString changedCore=temp.filePath("other-contract.so");
    writeFile(romPath,makeInputRom());
    const QByteArray legacyHash=QCryptographicHash::hash(readFile(legacyCore),QCryptographicHash::Sha256);
    require(legacyHash.toHex()=="83c593f3138f24439520fd91f7b9f1251b35cd0d63087cdc4f9dc9476e3b529a",
            "legacy fixture is not the verified original Linux core");
    QString error;
    RecordedSequence legacyExpected;
    {
        LibretroHost host(legacyCore,temp.filePath("old-data"));
        require(host.load(romPath,error),qPrintable(error));
        QLibrary library(legacyCore);
        const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
        require(memory,"legacy core memory API missing");
        MovieSession movie(host,temp.filePath("old-data"));
        const QString source=temp.filePath("old-source.krm");
        require(movie.startRecording(source,error),qPrintable(error));
        MovieTape sourceTape;
        require(sourceTape.load(source,error),qPrintable(error));
        for (int i=0;i<12;++i)
            legacyExpected.frames.push_back(step(movie,host,memory,inputFor(i),error));
        const QByteArray savedEnd=host.captureMovieState();
        for (int i=12;i<16;++i)
            legacyExpected.future.push_back(step(movie,host,memory,inputFor(i,true),error));
        require(movie.finish(false,error),qPrintable(error));
        QJsonObject oldMetadata=sourceTape.metadata();
        oldMetadata.insert(QStringLiteral("version"),1);
        oldMetadata.insert(QStringLiteral("coreIdentity"),QString::fromLatin1(legacyHash.toHex()));
        oldMetadata.remove(QStringLiteral("coreBuild"));
        oldMetadata.remove(QStringLiteral("emulatorVersion"));
        oldMetadata.remove(QStringLiteral("coreVersion"));
        oldMetadata.remove(QStringLiteral("coreCompatibility"));
        oldMetadata.remove(QStringLiteral("frameRate"));
        MovieTape legacyMovie;
        require(legacyMovie.create(oldMetadata,legacySnapshot(sourceTape.initialState(),legacyHash),error),
                qPrintable(error));
        for (int i=0;i<12;++i) require(legacyMovie.append(inputFor(i),error),qPrintable(error));
        require(legacyMovie.setResumeState(legacySnapshot(savedEnd,legacyHash),12,error) &&
                legacyMovie.save(legacyPath,error),qPrintable(error));
    }
    verifyPlayback(currentCore,romPath,legacyPath,temp.filePath("legacy-play-data"),
                   legacyExpected,false);

    RecordedSequence modernExpected;
    {
        LibretroHost host(currentCore,temp.filePath("modern-data"));
        require(host.load(romPath,error),qPrintable(error));
        QLibrary library(currentCore);
        const auto memory=reinterpret_cast<Memory>(library.resolve("retro_get_memory_data"));
        require(memory,"current core memory API missing");
        MovieSession movie(host,temp.filePath("modern-data"));
        require(movie.startRecording(modernPath,error),qPrintable(error));
        for (int i=0;i<12;++i)
            modernExpected.frames.push_back(step(movie,host,memory,inputFor(i),error));
        require(movie.finish(false,error),qPrintable(error));
        for (int i=12;i<16;++i)
            modernExpected.future.push_back(step(movie,host,memory,inputFor(i,true),error));
    }
    // A newer recording can mention a core option this build does not know.
    // Keep replay available and warn about the ignored value.
    MovieTape modernTape, unknownOptionMovie;
    require(modernTape.load(modernPath,error),qPrintable(error));
    QJsonObject unknownMetadata=modernTape.metadata();
    QJsonObject unknownOptions=unknownMetadata.value(QStringLiteral("options")).toObject();
    unknownOptions.insert(QStringLiteral("kegarefusion_test_future_option"),QStringLiteral("on"));
    unknownMetadata.insert(QStringLiteral("options"),unknownOptions);
    require(unknownOptionMovie.create(unknownMetadata,modernTape.initialState(),error),qPrintable(error));
    for (int i=0;i<12;++i) require(unknownOptionMovie.append(inputFor(i),error),qPrintable(error));
    require(unknownOptionMovie.setResumeState(modernTape.resumeState(),12,error) &&
            unknownOptionMovie.save(unknownOptionPath,error),qPrintable(error));
    verifyPlayback(currentCore,romPath,unknownOptionPath,temp.filePath("unknown-option-data"),
                   modernExpected,true);
    const QByteArray currentBytes=readFile(currentCore);
    writeFile(appendedCore,currentBytes+QByteArrayLiteral("compatible-rebuild-padding"));
    require(QCryptographicHash::hash(currentBytes,QCryptographicHash::Sha256) !=
            QCryptographicHash::hash(readFile(appendedCore),QCryptographicHash::Sha256),
            "appended core did not change binary hash");
    verifyPlayback(appendedCore,romPath,modernPath,temp.filePath("appended-data"),
                   modernExpected,false);

    const QByteArray oldAbi("kegarefusion-recording-v2");
    const QByteArray newAbi("kegarefusion-recording-v9");
    require(currentBytes.count(oldAbi)==1 && oldAbi.size()==newAbi.size(),
            "recording ABI marker not uniquely present in current core");
    QByteArray changedBytes=currentBytes;
    changedBytes.replace(oldAbi,newAbi);
    writeFile(changedCore,changedBytes);
    QLibrary changedLibrary(changedCore);
    const auto abi=reinterpret_cast<const char*(*)()>(changedLibrary.resolve("retro_kegarefusion_recording_abi"));
    require(abi && QByteArray(abi())==newAbi,"mutated core did not export changed ABI");
    verifyPlayback(changedCore,romPath,modernPath,temp.filePath("changed-modern-data"),
                   modernExpected,true);
    verifyPlayback(changedCore,romPath,legacyPath,temp.filePath("changed-legacy-data"),
                   legacyExpected,true);
}
}
int main(int argc, char** argv) {
    QCoreApplication app(argc,argv);
    if (argc!=2 && argc!=3) {
        std::fprintf(stderr,"usage: movie_integration_tests CORE [LEGACY_CORE|--sms-region]\n"); return 2;
    }
    try {
        if (argc==3 && QString::fromLocal8Bit(argv[2])==QLatin1String("--sms-region")) {
            smsRegionRecording(QString::fromLocal8Bit(argv[1]));
            std::puts("SMS movie region: legacy AUTO cadence, new pending AUTO and current PAL replay passed");
        } else if (argc==3) {
            compatibility(QString::fromLocal8Bit(argv[1]),QString::fromLocal8Bit(argv[2]));
            std::puts("Movie core compatibility: legacy, compatible rebuild, and advisory mismatch passed");
        } else {
            integration(QString::fromLocal8Bit(argv[1]));
            tasEditorPlayback(QString::fromLocal8Bit(argv[1]),false);
            tasEditorPlayback(QString::fromLocal8Bit(argv[1]),true);
            tasController(QString::fromLocal8Bit(argv[1]));
            tasPicoValues(QString::fromLocal8Bit(argv[1]));
            tasSeeking(QString::fromLocal8Bit(argv[1]),false);
            tasSeeking(QString::fromLocal8Bit(argv[1]),true);
            tasSeeking(QString::fromLocal8Bit(argv[1]),false,true);
            multitapRecording(QString::fromLocal8Bit(argv[1]),false);
            multitapRecording(QString::fromLocal8Bit(argv[1]),true);
            temporaryMovieStates(QString::fromLocal8Bit(argv[1]));
            movieScriptStateFiles(QString::fromLocal8Bit(argv[1]));
            std::puts("Movie integration: deterministic replay, slots, rewind, resume, battery guard, fork, multitap and temporary saves passed");
        }
        return 0;
    } catch (const std::exception& failure) {
        std::fprintf(stderr,"FAIL: %s\n",failure.what()); return 1;
    }
}
