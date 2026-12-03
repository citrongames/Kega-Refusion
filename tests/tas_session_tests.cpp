#include "core/EmulationSession.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <QtEndian>
#include <cstdio>
#include <functional>
#include <stdexcept>
void require(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
void waitFor(const std::function<bool()>& predicate,const char* description){
    QElapsedTimer clock;clock.start();bool ready=false;while(!(ready=predicate()) && clock.elapsed()<10000){QCoreApplication::processEvents();QThread::msleep(2);}require(ready,description);
}
QByteArray frameBackRom(){
 QByteArray rom(64*1024,char(0xff));
 const auto put=[&](int at,quint32 value){qToBigEndian(value,rom.data()+at);};
 put(0,0x00ff0000);put(4,0x200);
 rom.replace(0x100,16,"SEGA GENESIS    ");rom.replace(0x120,16,"FRAME BACK TEST ");
 rom.replace(0x150,16,"FRAME BACK TEST ");rom.replace(0x180,2,"GM");
 put(0x1a0,0);put(0x1a4,quint32(rom.size()-1));put(0x1a8,0x00ff0000);put(0x1ac,0x00ffffff);
 rom.replace(0x1f0,1,"U");rom.replace(0x1b0,2,"RA");rom[0x1b2]=char(0xf8);rom[0x1b3]=char(0x20);
 put(0x1b4,0x00200000);put(0x1b8,0x0020ffff);
 int pc=0x200;
 const auto word=[&](quint16 value){rom[pc++]=char(value>>8);rom[pc++]=char(value);};
 word(0x33fc);word(0x8004);word(0x00c0);word(0x0004);
 word(0x33fc);word(0x8144);word(0x00c0);word(0x0004);
 word(0x33fc);word(0x8700);word(0x00c0);word(0x0004);
 word(0x13fc);word(0x0040);word(0x00a1);word(0x0009);
 word(0x13fc);word(0x0040);word(0x00a1);word(0x0003);
 word(0x7000);word(0x7400);
 const int waitOn=pc;
 word(0x3239);word(0x00c0);word(0x0004);word(0x0241);word(0x0008);
 const int branchOn=pc;word(0x6700);
 const int waitOff=pc;
 word(0x3239);word(0x00c0);word(0x0004);word(0x0241);word(0x0008);
 const int branchOff=pc;word(0x6600);
 // Sample and change CRAM at the start of active display, so actual input
 // changes this frame's pixels as well as native state and cartridge SRAM.
 word(0x1039);word(0x00a1);word(0x0003);
 word(0x33c0);word(0x00ff);word(0x0000);
 word(0x13c0);word(0x0020);word(0x0000);
 word(0xd040); // ADD.W D0,D0: pad bits reach visible CRAM colour bits.
 word(0x5442); // ADDQ.W #2,D2: pictures also change with neutral input.
 word(0xb142); // EOR.W D0,D2.
 word(0x23fc);word(0xc000);word(0x0000);word(0x00c0);word(0x0004);
 word(0x33c2);word(0x00c0);word(0x0000);
 const int branchAgain=pc;word(0x6000);
 const int branches[][2]={{branchOn,waitOn},{branchOff,waitOff},{branchAgain,waitOn}};
 for(const auto& branch:branches){
  const int displacement=branch[1]-(branch[0]+2);
  require(displacement>=-128 && displacement<=127 && displacement!=0,"frame-back fixture branch");
  rom[branch[0]+1]=char(displacement&0xff);
 }
 return rom;
}

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    try {
        require(argc==2,"core argument required");QTemporaryDir temp;
        QFile rom(temp.filePath("tas.md"));require(rom.open(QIODevice::WriteOnly),"fixture open");rom.write(frameBackRom());rom.close();
        EmulationSession session(QString::fromLocal8Bit(argv[1]),temp.filePath("data"));
        TasSnapshot state;QString failure;int notices=0;bool paused=false;
        QObject::connect(&session,&EmulationSession::tasReady,&app,[&]{session.takeTasSnapshot(state);++notices;});
        QObject::connect(&session,&EmulationSession::errorOccurred,&app,[&](const QString& e){failure=e;});
        QObject::connect(&session,&EmulationSession::pausedChanged,&app,[&](bool p){paused=p;});
        session.loadGame(rom.fileName());waitFor([&]{return session.hasGame();},"game load");
        session.setPaused(true);waitFor([&]{return paused;},"initial pause");
        auto send=[&](TasCommand::Kind kind,quint64 first=0,quint64 count=1,qint64 value=0,const QString& path=QString()) {
            TasCommand c;c.kind=kind;c.first=first;c.count=count;c.value=value;c.path=path;require(session.tasCommand(c),"enqueue");
        };
        send(TasCommand::New);waitFor([&]{return state.active;},"new TAS");require(state.error.isEmpty(),qPrintable(state.error));
        require(paused && state.frames==300,"new session boundary");
        {const int before=notices;QElapsedTimer idle;idle.start();while(idle.elapsed()<250){QCoreApplication::processEvents();QThread::msleep(2);}require(notices==before,"paused editor kept publishing unchanged rows");}
        QVector<ScriptUpdate> updates;ScriptOverlayPtr overlay;
        QObject::connect(&session,&EmulationSession::scriptsReady,&app,[&]{updates+=session.takeScriptUpdates();});
        QObject::connect(&session,&EmulationSession::videoFrameReady,&app,[&]{QImage image;double aspect;session.takeVideoFrame(image,aspect,nullptr,nullptr,&overlay);});
        {QImage image;double aspect;session.takeVideoFrame(image,aspect,nullptr,nullptr,&overlay);}
        ScriptCommand script;script.id=1;script.path="tas-observer.lua";
        script.source=R"(
assert(timeline.define('tas-observer',1,{frames=0}))
assert(not memory.write(2,0x20,0x6b))
assert(not input.set(1,{a=true}))
assert(not emu.pause(false))
local function drawCount() draw.text(0,0,tostring(timeline.get().frames)..'/'..timeline.status()) end
emu.on('frame',function() local data=timeline.get();data.frames=data.frames+1;assert(timeline.set(data));print('live-frame');drawCount() end)
emu.on('draw',drawCount)
emu.on('loadstate',function() print('seek-complete');drawCount() end)
)";
        require(session.scriptCommand(script),"start TAS observer");
        waitFor([&]{return overlay && !overlay->commands.empty();},"TAS observer draw");
        send(TasCommand::Seek,240);waitFor([&]{return state.position==240 && !state.seeking;},"seek 240");
        waitFor([&]{return overlay && overlay->frame==240;},"observer seek frame");
        require(overlay->commands[0].text.startsWith("0/"),"seek reused stale script timeline");
        for(const auto& update:updates)require(!update.text.contains("live-frame"),"internal replay fired Lua frame callbacks");
        send(TasCommand::AddMarker,120,1,0,"jump");waitFor([&]{return state.markers.size()==1;},"marker");
        send(TasCommand::SaveBranch,0,1,0,"before");waitFor([&]{return state.branches.size()==1;},"branch");
        const auto project=temp.filePath("test.krtas");send(TasCommand::SaveProject,0,1,0,project);
        waitFor([&]{return !state.busy && !state.dirty;},"project save");require(QFile::exists(project),"project absent");
        // Clearing already-neutral input must not dirty a saved project or seek.
        const auto cleanRevision=state.revision;
        for(auto kind:{TasCommand::Clear,TasCommand::Buttons,TasCommand::Shift,
                       TasCommand::RemoveMarker,TasCommand::Paste}) {
            const auto cleanNotices=notices;
            TasCommand noOp;noOp.kind=kind;noOp.first=0;noOp.count=10;noOp.mask=0x40;
            noOp.value=kind==TasCommand::Shift?1:0;
            require(session.tasCommand(noOp),"enqueue no-op");
            waitFor([&]{return notices>cleanNotices;},"no-op response");
            require(state.error.isEmpty(),qPrintable(state.error));
            require(!state.dirty && !state.seeking && state.position==240 && state.revision==cleanRevision,
                    "no-op edit dirtied project or replayed input");
        }
        send(TasCommand::Insert,100,10);waitFor([&]{return state.frames==310 && !state.seeking;},"insert");
        send(TasCommand::LoadBranch,state.branches[0].id);waitFor([&]{return state.frames==300 && state.position==240 && !state.seeking;},"restore branch");
        send(TasCommand::Close);waitFor([&]{return !state.active;},"close editor");
        send(TasCommand::LoadProject,0,1,0,project);waitFor([&]{return state.active && state.position==240 && !state.seeking;},"reopen project");
        send(TasCommand::Play,0,1,1);waitFor([&]{return state.position==300;},"TAS playback");
        send(TasCommand::Play,0,1,0);waitFor([&]{return paused && !state.playing;},"pause TAS");
        waitFor([&]{return overlay && !overlay->commands.empty() && overlay->commands[0].text.startsWith("60/");},"live timeline checkpoint");
        send(TasCommand::Seek,240);waitFor([&]{return state.position==240 && !state.seeking;},"seek with missing declared data");
        send(TasCommand::Seek,300);waitFor([&]{return state.position==300 && !state.seeking;},"seek with declared checkpoint");
        waitFor([&]{return overlay && overlay->commands[0].text.startsWith("60/");},"declared checkpoint restore");
        session.backFrame();waitFor([&]{return state.position==299;},"frame back TAS");
        session.advanceFrame();const auto previous=state.position;waitFor([&]{return state.position>previous;},"frame key TAS");
        send(TasCommand::Seek,1);waitFor([&]{return state.position==1 && !state.seeking;},"seek first frame");
        waitFor([&]{return overlay && overlay->frame==1;},"first frame overlay");
        session.backFrame();waitFor([&]{return state.position==0 && !state.seeking;},"immediate power-on seek");
        waitFor([&]{return overlay && overlay->frame==0 && overlay->commands[0].text.startsWith("0/");},"immediate seek left stale image or Lua state");
        DebuggerSnapshot debug;DebuggerCommand debugCommand;debugCommand.kind=DebuggerCommand::StepInto;
        session.debuggerCommand(debugCommand);
        waitFor([&]{return session.takeDebuggerSnapshot(debug) && debug.attached && debug.stopped && debug.partialFrame;},"TAS debugger instruction step from pause");
        waitFor([&]{return !state.playing;},"debugger stop left TAS playing");
        const auto stoppedFrame=debug.frame;
        TasCommand rows;rows.kind=TasCommand::Rows;rows.count=128;rows.request=77;require(session.tasCommand(rows),"partial row request enqueue");
        waitFor([&]{return state.viewRequest==77;},"partial debugger table request");
        debugCommand.kind=DebuggerCommand::Refresh;session.debuggerCommand(debugCommand);
        waitFor([&]{return session.takeDebuggerSnapshot(debug);},"debug refresh");
        require(debug.partialFrame && debug.stopped && debug.frame==stoppedFrame,"table update resumed stopped instruction");
        DebugInspectionRequest inspect;inspect.serial=1;inspect.parts=1;inspect.domain=KR_MEM_RAM;inspect.length=16;
        session.requestInspection(inspect);DebugInspectionSnapshot memory;
        waitFor([&]{return session.takeInspection(memory);},"TAS memory inspector");
        require(memory.available() && !memory.canEdit && memory.memory.size()==16,"TAS memory inspector invalid or writable");
        debugCommand.kind=DebuggerCommand::Continue;session.debuggerCommand(debugCommand);
        waitFor([&]{return state.position>0;},"TAS debugger continue");
        debugCommand.kind=DebuggerCommand::Detach;session.debuggerCommand(debugCommand);
        waitFor([&]{return session.takeDebuggerSnapshot(debug) && !debug.attached;},"TAS debugger detach");
        send(TasCommand::Play,0,1,0);waitFor([&]{return !state.playing;},"pause after debugger");
        send(TasCommand::Close);waitFor([&]{return !session.tasActive() && !state.active;},"exit TAS");
        const auto noticesAfter=notices;QElapsedTimer idle;idle.start();while(idle.elapsed()<250){QCoreApplication::processEvents();QThread::msleep(2);}
        require(notices==noticesAfter,"inactive editor kept publishing");
        require(failure.isEmpty(),qPrintable(failure));session.shutdown();
        std::puts("TAS queued session/project/playback lifecycle passed");return 0;
    } catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
}
