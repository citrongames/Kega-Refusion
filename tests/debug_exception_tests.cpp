#include "core/LibretroHost.h"
#include "core/EmulationSession.h"
#include <QElapsedTimer>
#include <QThread>
#include <atomic>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QtEndian>
#include <cstdio>
#include <stdexcept>

static void check(bool ok,const char* what) {
    if (!ok) throw std::runtime_error(what);
}
static QByteArray fixture(unsigned vector) {
    QByteArray rom(0x20000,char(0));
    auto w=[&](unsigned at,quint16 v){qToBigEndian(v,rom.data()+at);};
    auto l=[&](unsigned at,quint32 v){qToBigEndian(v,rom.data()+at);};
    l(0,0xfffff0);l(4,0x200);l(3*4,0x4572);l(4*4,0x4572);l(11*4,0x4572);
    l(30*4,0x600);l(32*4,0x620);
    rom.replace(0x100,16,"SEGA GENESIS    ");rom[0x1f0]='U';l(0x1a4,rom.size()-1);
    unsigned pc=0x200;
    auto word=[&](quint16 v){w(pc,v);pc+=2;};
    word(0x46fc);word(0x2700);
    word(0x33fc);word(0x8004);word(0x00c0);word(0x0004);
    word(0x33fc);word(0x8164);word(0x00c0);word(0x0004);
    word(0x46fc);word(0x2000);
    word(0x4e40); // Ordinary TRAP #0 must not stop the debugger.
    if (!vector) {
        word(0x4e72);word(0x2000);word(0x60fa); // Wake on VBlank, repeat.
    } else {
        word(0x4e72);word(0x2000); // VBlank first, exception afterwards.
        for (unsigned i=0;i<180;++i) word(0x4e71);
        word(0x4ef9);word(0x0001);word(0x3eba);
        w(0x13eba,0x4eb8);w(0x13ebc,0x331e); // JSR $331E.W
        if (vector==3) {w(0x331e,0x3039);l(0x3320,0xff0001);} // Odd word read.
        else w(0x331e,vector==11?0xfd84:0x4afc);
    }
    for (unsigned at : {0x600u,0x620u,0x4572u}) {
        w(at,0x52b9);l(at+2,at==0x600?0xff0040:at==0x620?0xff0044:0xff0048);
        w(at+6,at==0x4572?0x60fe:0x4e73); // Count handler execution; RTE / loop.
    }
    return rom;
}
static QString save(const QString& path,const QByteArray& data) {
    QFile f(path);check(f.open(QIODevice::WriteOnly),"open fixture");
    check(f.write(data)==data.size(),"write fixture");return path;
}
static DebugTraceCommand arm(bool enabled) {
    DebugTraceCommand c;c.kind=DebugTraceCommand::Exceptions;c.exceptionsEnabled=enabled;return c;
}
// Exercise the worker/mailbox and normal pause path, without a GUI or polling
// for trace snapshots after the exception. The first frame arms from a pause.
static void sessionException(const QString& core,const QString& rom,const QString& data) {
    EmulationSession session(core,data);
    std::atomic_bool first{true};
    bool loaded=false,paused=false;
    QString failure;
    DebugTraceSnapshot trace;
    QObject::connect(&session,&EmulationSession::videoFrame,&session,[&](const QImage&,double) {
        if (first.exchange(false)) session.setPaused(true);
    },Qt::DirectConnection);
    QObject::connect(&session,&EmulationSession::gameLoaded,&session,[&]{loaded=true;});
    QObject::connect(&session,&EmulationSession::pausedChanged,&session,[&](bool value){paused=value;});
    QObject::connect(&session,&EmulationSession::errorOccurred,&session,[&](const QString& e){failure=e;});
    QObject::connect(&session,&EmulationSession::traceReady,&session,[&]{
        session.takeTraceSnapshot(trace);
    });
    auto wait=[&](auto condition) {
        QElapsedTimer timer;timer.start();
        while (!condition() && timer.elapsed()<5000) {
            QCoreApplication::processEvents();QThread::msleep(1);
            check(failure.isEmpty(),qPrintable(failure));
        }
        check(condition(),"session exception notification/pause timeout");
    };
    session.setRewindEnabled(false);
    session.loadGame(rom);
    wait([&]{return loaded&&paused;});
    session.traceCommand(arm(true));
    wait([&]{return trace.exceptionsEnabled;});
    // Reset restarts this original fixture, preserving the armed debug option.
    session.resetGame();
    session.setPaused(false);
    wait([&]{return paused&&trace.exceptionId;});
    check(trace.exceptionVector==11 && trace.faultAddress==0x331e &&
          trace.handlerAddress==0x4572 && trace.rows.last().record.native.address==0x331e,
          "session trace metadata");
    session.traceCommand(arm(false));
    wait([&]{return !trace.exceptionsEnabled;});
    const auto frozen=trace.exceptionId;
    session.setPaused(false);
    wait([&]{return !paused;});
    check(trace.exceptionId==frozen,"session lost frozen incident");
    session.shutdown();
    std::puts("session exception pause and unsolicited trace notification: PASS");
}
int main(int argc,char**argv) {
    QCoreApplication app(argc,argv);if(argc!=2)return 2;
    try {
        QTemporaryDir tmp;QString error;
        for(unsigned vector:{11u,4u,3u,0u}) {
            const auto path=save(tmp.path()+QString("/case%1.md").arg(vector),fixture(vector));
            QByteArray expected;QByteArray audio;QImage image;
            {
                LibretroHost h(argv[1],tmp.path()+"/off");
                check(h.load(path,error),qPrintable(error));
                check(!h.traceExceptionsEnabled(),"default enabled");
                for(int i=0;i<3;++i) h.runFrame();
                check(!h.debuggerStopped() && h.traceSnapshot().rows.isEmpty(),"off collects or stops");
                expected=h.serialize();audio=h.audio();image=h.frame();
            }
            {
                LibretroHost h(argv[1],tmp.path()+"/on");
                check(h.load(path,error),qPrintable(error));
                check(h.traceCommand(arm(true),error),qPrintable(error));
                if (vector==11) {
                    check(h.hardReset(error),qPrintable(error));
                    check(h.traceExceptionsEnabled(),"power cycle disarmed history");
                }
                int completed=0;bool stopped=false;
                while(completed<3) {
                    if(h.runDebugFrame()) {++completed;continue;}
                    check(vector!=0,"VBlank/TRAP paused");
                    check(!stopped,"unexpected repeat");stopped=true;
                    const auto cpu=h.debuggerSnapshot();
                    const auto trace=h.traceSnapshot();
                    check(cpu.stopped && cpu.partialFrame && cpu.event==KR_DEBUG_EXCEPTION,"debug stop");
                    check(trace.exceptionVector==vector && trace.faultAddress==0x331e &&
                          trace.handlerAddress==0x4572,"exception addresses");
                    check(!cpu.cpus.isEmpty() && cpu.cpus[0].pc==0x4572,"handler has already executed");
                    check(trace.rows.size()==128,"128-instruction bounded ring");
                    check(trace.rows.last().record.native.address==0x331e &&
                          trace.rows.last().record.sequence==trace.faultSequence,"fault row");
                    bool caller=false;
                    for(const auto& row:trace.rows)
                        if(row.record.native.address==0x13eba) {
                            check(row.instruction.contains("jsr",Qt::CaseInsensitive),"caller decode");
                            caller=true;
                        }
                    check(caller,"missing caller");
                    check(h.takeExceptionNotification() && !h.takeExceptionNotification(),"one stop notification");
                    check(h.traceCommand(arm(false),error),qPrintable(error));
                    h.finishDebugFrame();++completed;
                    check(h.traceSnapshot().exceptionId==trace.exceptionId &&
                          h.traceSnapshot().rows.size()==128,"frozen trace lost on disable/resume");
                }
                check(stopped==(vector!=0),"missing exception");
                check(h.serialize()==expected && h.audio()==audio && h.frame()==image,
                      "exception observer/resume changed machine state, audio or video");
                h.unload();
                if(stopped)check(h.traceSnapshot().rows.size()==128,"unload lost captured trace");
            }
            std::printf("vector %u: PASS\n",vector);
        }
        sessionException(argv[1],tmp.path()+"/case11.md",tmp.path()+"/session");
        std::puts("debug_exception_tests: PASS");return 0;
    } catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
}
