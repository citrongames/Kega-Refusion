#include "PicoFixture.h"
#include "pico/Cartridge.h"
#include "core/LibretroHost.h"
#include "core/MovieTape.h"
#include "script/ScriptRuntime.h"
#include "core/MovieSession.h"
#include "net/NetplayTimeline.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QLibrary>
#include <QtEndian>
#include <cstdio>
#include <stdexcept>
namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
void require(bool ok,const QString& message){if(!ok)throw std::runtime_error(message.toStdString());}

}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
    require(argc>=2,"core path required");QTemporaryDir temp;require(temp.isValid(),"temp dir");
    auto rom=picoFixture();QString path=temp.filePath("fixture.pco");QFile f(path);require(f.open(QIODevice::WriteOnly),"fixture open");require(f.write(rom)==rom.size(),"fixture write");f.close();
    LibretroHost host(QString::fromLocal8Bit(argv[1]),temp.filePath("data"));QString error;
    host.setExpansionDevices(ExpansionMode::Connected,ExpansionMode::Connected);
    for(const auto& header:{QByteArray("SEGA PICO"),QByteArray("SEGATOYS PICO"),QByteArray("SEGA TOYS PICO"),QByteArray("SAMSUNG PICO"),QByteArray("IMA IKUNOUJYUKU "),QByteArray("IMA IKUNOJYUKU  ")}) {
        auto bytes=rom;bytes.replace(0x100,16,header.leftJustified(16,' ',true));
        require(PicoCartridge::header(bytes),"manufacturer-independent Pico console field");
        QFile variant(temp.filePath("vendor.md"));require(variant.open(QIODevice::WriteOnly),"header fixture open");variant.write(bytes);variant.close();
        require(host.load(variant.fileName(),error),error);require(host.isPico()&&!host.isCd(),"vendor header selects Pico before CD/32X attachments");
        host.runFrame();
    }
    for(const auto& header:{QByteArray("SEGA MEGA DRIVE"),QByteArray("SEGA GENESIS"),QByteArray("SEGA PICOFAKE"),QByteArray("SEGA NOTPICO")}) {
        auto bytes=rom;bytes.replace(0x100,16,header.leftJustified(16,' ',true));bytes.replace(0x120,9,"SEGA PICO");
        require(!PicoCartridge::header(bytes),"do not detect Pico from game title or partial word");
    }
    require(host.load(path,error),error);require(host.isPico()&&!host.isCd(),"Pico hardware/add-on isolation");
    require(host.achievementConsoleId()==68,"Pico achievements platform");
    const auto cpus=host.inspectionCpuTargets(0);require(cpus.size()==1 && cpus[0].cpu==KR_DEBUG_M68K,"Pico debugger exposes only 68000");
    const auto beforePeek=host.captureMovieState();uint8_t registers[24];
    require(host.inspectionPeek(0,KR_DEBUG_M68K,0x800000,registers,sizeof(registers)),"Pico safe peripheral peek");
    require(beforePeek==host.captureMovieState(),"debug peek must not advance device/FIFO");

    MovieInput in;in.pico[0]=1;in.pico[1]=3;in.pico[2]=3;in.pico[3]=4;
    qToLittleEndian<quint16>(123,in.pico.data()+4);qToLittleEndian<quint16>(890,in.pico.data()+6);
    host.setPicoInput(in.pico);for(int i=0;i<30;++i)host.runFrame();
    QByteArray ram;quint32 base;bool big;require(host.cheatMemory(ram,base,big,error),error);
    require((quint8(ram[0])&128)==0 && quint8(ram[1])==7,"Pico contact/page register");
    require(quint8(ram[2])==0 && quint8(ram[3])==123 && quint8(ram[4])==3 && quint8(ram[5])==122,"raw pen coordinates");
    require(qFromBigEndian<quint32>(ram.constData()+32)>0,"ADPCM FIFO IRQ3");
    require(qFromBigEndian<quint32>(ram.constData()+36)>0 && qFromBigEndian<quint32>(ram.constData()+40)==0,"Pico horizontal IRQ routes to 5, not MD level 4");
    auto saved=host.captureMovieState();require(!saved.isEmpty(),"capture Pico state");
    for(int i=0;i<12;++i)host.runFrame();auto expected=host.captureMovieState();
    require(host.restoreMovieState(saved,error),error);
    for(int i=0;i<12;++i)host.runFrame();auto actual=host.captureMovieState();

    require(expected==actual,"Pico deterministic save/load including sound");
    require(host.restoreMovieState(saved,error),error);
    for(int i=0;i<12;++i)host.runFrame(false,false);require(expected==host.captureMovieState(),"mute/render skip does not change Pico state");
    MovieTape tape;require(tape.create(QJsonObject{},saved,error),error);
    require(tape.append(in,error),error);in.pico[1]=255;require(tape.append(in,error),error);
    auto file=temp.filePath("pico.krm");require(tape.save(file,error),error);MovieTape restored;require(restored.load(file,error),error);MovieInput out;require(restored.inputAt(1,out)&&out==in,"Pico movie payload round-trip");
    auto wire=NetplayTimeline::inputBytes(in);require(wire.size()==72 && NetplayTimeline::parseInput(wire,out) && out==in,"Pico network input round-trip");
    auto merged=NetplayTimeline::merge({{1,in},{0,MovieInput{}}});require(merged.pico==in.pico,"Pico owner and spectator input");
    auto second=in;second.pico[3]=8;second.pico[2]=8;
    auto shared=NetplayTimeline::merge({{1,in},{1,second}});
    require(shared.pico[3]==0 && (shared.pico[2]&8),"shared Pico directions neutralize, red ORs");
    auto check=[&](bool ok,const char* stage){if(!ok)throw std::runtime_error((QString::fromLatin1(stage)+": "+error).toStdString());};
    MovieSession movie(host,temp.path());const auto moviePath=temp.filePath("session.krm");
    check(movie.startRecording(moviePath,error),"movie start");
    QByteArray checkpoint;
    for(int frame=0;frame<40;++frame) {
        MovieInput live=in;live.pico[1]=frame==10?2:255;qToLittleEndian<quint16>(100+frame,live.pico.data()+4);
        check(movie.beforeFrame(live,error),"movie live frame");host.runFrame();movie.afterFrame();
        if(frame==19)checkpoint=movie.captureRewind();
    }
    check(movie.restoreRewind(checkpoint,error),"movie rewind");require(movie.position()==20,"movie rewind cursor");
    for(int frame=20;frame<40;++frame){MovieInput live=in;live.pico[1]=frame==25?5:255;qToLittleEndian<quint16>(300+frame,live.pico.data()+4);check(movie.beforeFrame(live,error),"movie live frame");host.runFrame();movie.afterFrame();}
    auto movieEnd=host.captureMovieState();auto moviePcm=host.audio();check(movie.finish(false,error),"movie finish");
    check(movie.play(moviePath,false,error),"movie play");
    for(int frame=0;frame<40;++frame){check(movie.beforeFrame(MovieInput{},error),"movie replay frame");host.runFrame();movie.afterFrame();}
    require(movieEnd==host.captureMovieState()&&moviePcm==host.audio(),"Pico recording/rewind/replay hardware and PCM");check(movie.finish(false,error),"movie finish");
    // Restore the earlier input scene for the independent Lua snapshot check.
    require(host.restoreMovieState(saved,error),error);
    ScriptRuntime scripts;scripts.setHostPolicy(true,true,true,true,true);
    scripts.command({ScriptAction::Run,1,QStringLiteral("pico-fixture.lua"),QByteArray(R"(
local once=false
emu.on("beforeframe",function()
  assert(input.devices()[1].kind=="pico")
  if not once then
    assert(input.getPico().page==3)
    input.setPico{page=5,x=321,y=900,contact=true,proximity=true,accessory=123,dx=-13,key=28}
    once=true
  end
end)
)"),{}},host);
    for(auto u:scripts.takeUpdates())require(u.status!=ScriptStatus::Error,qPrintable(u.text));
    in.pico[1]=255;scripts.beforeFrame(host,0,host.runClock().frames,in);
    for(auto u:scripts.takeUpdates())require(u.status!=ScriptStatus::Error,qPrintable(u.text));
    require(in.pico[1]==5 && qFromLittleEndian<quint16>(in.pico.data()+4)==321 && in.pico[17]==28,"Lua Pico canonical input");
    host.setPicoInput(in.pico);host.runFrame();in.pico[1]=255;in.pico[12]=in.pico[13]=0;
    scripts.beforeFrame(host,0,host.runClock().frames,in);
    require(in.pico[1]==255 && in.pico[12]==0 && in.pico[17]==28,"Pico events are once-only, keys held");scripts.stopAll();

    // Select protocols for an original fixture through the core's device API,
    // without adding fake production cartridge hashes or modifying real ROMs.
    QFile portRom(temp.filePath("ports.pco"));require(portRom.open(QIODevice::WriteOnly),"port fixture");portRom.write(picoFixture(true));portRom.close();
    require(host.load(portRom.fileName(),error),error);QLibrary core(QString::fromLocal8Bit(argv[1]));require(core.load(),"device API library");
    auto profile=reinterpret_cast<void(*)(unsigned)>(core.resolve("retro_kegarefusion_pico_profile"));require(profile,"profile API");
    for(unsigned device:{1u,2u,3u,4u,5u,6u,7u,8u,9u,10u,11u,12u,256u,512u,1280u,2048u}) {
        profile(0x80000000u|device);host.reset();MovieInput port;port.pico[0]=1;port.pico[1]=2;port.pico[2]=19;port.pico[8]=0x55;port.pico[9]=0xaa;
        port.pico[12]=13;port.pico[14]=7;port.pico[16]=3;port.pico[17]=28;port.pico[18]=18;port.pico[19]=1;port.pico[20]=1;
        host.setPicoInput(port.pico);for(int i=0;i<8;++i)host.runFrame();auto snapshot=host.captureMovieState();
        QByteArray pcm;for(int i=0;i<8;++i){port.pico[17]=i%2?28:0;host.setPicoInput(port.pico);host.runFrame();pcm+=host.audio();}auto finish=host.captureMovieState();
        require(host.restoreMovieState(snapshot,error),error);QByteArray replay;
        for(int i=0;i<8;++i){port.pico[17]=i%2?28:0;host.setPicoInput(port.pico);host.runFrame();replay+=host.audio();}
        require(finish==host.captureMovieState()&&pcm==replay,"peripheral handshake state/PCM must replay exactly");
    }
    profile(0x80000000u);core.unload();
    QFile emptyFifo(temp.filePath("empty-fifo.pco"));require(emptyFifo.open(QIODevice::WriteOnly),"empty FIFO fixture");
    emptyFifo.write(picoEmptyFifoFixture());emptyFifo.close();
    require(host.load(emptyFifo.fileName(),error),error);
    bool audible=false;
    for(int i=0;i<8;++i){host.runFrame();for(char b:host.audio())audible|=b!=0;}
    require(host.cheatMemory(ram,base,big,error),error);
    require(qFromBigEndian<quint32>(ram.constData()+32)==1 && audible,"enabling empty FIFO starts IRQ-driven audio without an interrupt storm");
    host.reset();for(int i=0;i<8;++i)host.runFrame();
    require(host.cheatMemory(ram,base,big,error),error);
    require(qFromBigEndian<quint32>(ram.constData()+32)==1,"reset re-arms initial FIFO request");

    QFile heldReset(temp.filePath("held-reset.pco"));
    require(heldReset.open(QIODevice::WriteOnly),"held reset fixture");
    heldReset.write(picoHeldResetFixture());heldReset.close();
    require(host.load(heldReset.fileName(),error),error);
    host.setDebugMasks(0,15); // Isolate ADPCM from the PSG power-on output.
    MovieInput resetInput;resetInput.pico[0]=1;resetInput.pico[1]=255;
    host.setPicoInput(resetInput.pico);
    bool resetAudible=false;
    for(int i=0;i<8;++i){host.runFrame();for(char b:host.audio())resetAudible|=b!=0;}
    uint8_t fifoStatus[4];
    require(host.inspectionPeek(0,KR_DEBUG_M68K,0x800010,fifoStatus,sizeof(fifoStatus)),"held FIFO status");
    require(qFromBigEndian<quint16>(fifoStatus)==29,"RESET must preserve all 34 prefilled bytes");
    require(!(qFromBigEndian<quint16>(fifoStatus+2)&0x8000),"prefilled FIFO remains busy during RESET");
    require(!resetAudible,"RESET must not decode prefilled ADPCM");
    const auto heldState=host.captureMovieState();
    auto releaseReset=[&] {
        resetInput.pico[2]=8;host.setPicoInput(resetInput.pico);
        QByteArray pcm;
        for(int i=0;i<4;++i){host.runFrame();pcm+=host.audio();}
        return pcm;
    };
    const auto releasedPcm=releaseReset();
    const auto releasedState=host.captureMovieState();
    bool releasedAudible=false;for(char b:releasedPcm)releasedAudible|=b!=0;
    require(releasedAudible,"releasing RESET plays the queued stream");
    require(host.restoreMovieState(heldState,error),error);
    require(releaseReset()==releasedPcm && host.captureMovieState()==releasedState,"held reset save/load preserves FIFO, decoder and exact PCM");
    host.setDebugMasks(0,0);

    host.setExpansionDevices(ExpansionMode::Auto,ExpansionMode::Auto);
    auto md=picoFixture();md.replace(0x100,16,"SEGA MEGA DRIVE ");md.replace(0x200,2,QByteArray::fromHex("60fe"));
    QFile ordinary(temp.filePath("ordinary.md"));require(ordinary.open(QIODevice::WriteOnly),"MD fixture open");ordinary.write(md);ordinary.close();
    require(host.load(ordinary.fileName(),error),error);require(!host.isPico()&&host.picoRomHash().isEmpty(),"Pico unload does not leak hardware identity");
    require(host.inspectionCpuTargets(0).size()==2 && !(host.debugCapabilities().audio&(quint64(1)<<38)),"MD tools restored after Pico");
    for(int i=0;i<12;++i)host.runFrame();auto mdState=host.captureMovieState();
    require(host.load(ordinary.fileName(),error),error);for(int i=0;i<12;++i)host.runFrame();require(mdState==host.captureMovieState(),"MD execution unchanged after Pico teardown");

    std::printf("PASS Pico fixture: raw input, IRQ3, states, mute, movie and network encoding\n");
    if(argc>2){host.setExpansionDevices(ExpansionMode::Auto,ExpansionMode::Auto);require(host.load(QString::fromLocal8Bit(argv[2]),error),error);
        const int frames=argc>3?QString::fromLocal8Bit(argv[3]).toInt():900;require(frames>=900&&frames<=7200,"bounded real-ROM run");
        MovieInput game;game.pico[0]=1;game.pico[1]=255;QByteArray audio;
        for(int i=0;i<frames;++i){game.pico[1]=(i==360)?1:255;game.pico[2]=(i>=500&&i<520)?3:2;
            qToLittleEndian<quint16>(200,game.pico.data()+4);qToLittleEndian<quint16>(850,game.pico.data()+6);
            host.setPicoInput(game.pico);host.runFrame();audio+=host.audio();
            if(i==299||i==599||i==frames-1)host.frame().save(QStringLiteral("build/pico-integration/game-%1.png").arg(i));
        }
        auto state=host.captureMovieState();QByteArray pcm;
        for(int i=0;i<30;++i){host.runFrame();pcm+=host.audio();}auto end=host.captureMovieState();
        require(host.restoreMovieState(state,error),error);

        QByteArray replay;
        for(int i=0;i<30;++i){host.runFrame();replay+=host.audio();}
        require(pcm==replay,"real Pico audio exact replay");auto again=host.captureMovieState();if(end!=again){QFile a("build/pico-integration/real-before.state"),b("build/pico-integration/real-after.state");require(a.open(QIODevice::WriteOnly)&&b.open(QIODevice::WriteOnly),"diagnostic output");a.write(end);b.write(again);}
        require(end==again,"real Pico state exact replay");
        QFile out("build/pico-integration/game.pcm");require(out.open(QIODevice::WriteOnly),"audio output");out.write(audio);
        std::printf("Real Pico frames=%d fps=%.3f size=%dx%d audio=%lld profile=%08x page=%u exact replay PASS\n",frames,host.fps(),host.frame().width(),host.frame().height(),(long long)audio.size(),host.picoProfile(),host.picoPage());}
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
