#include "PicoFixture.h"
#include "core/EmulationSession.h"
#include "net/NetplayController.h"
#include "net/NetplayTimeline.h"
#include "ui/NetplayLobby.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QSettings>
#include <QProcess>
#include <QTimer>
#include <QFile>
#include <QDir>
#include <cstdio>
class NetplayScenario {
public:
 static void create(NetplayController& c){c.startHost(0,"127.0.0.1",{});}
 static void join(NetplayController& c,const QString& s){c.startJoin(s,{});}
 static QString invite(NetplayController& c){return c.invite_;}
 static quint64 ready(NetplayController& c){return c.readyPeers_.isEmpty()?0:*c.readyPeers_.begin();}
 static void transfer(NetplayController& c,quint64 id){c.lobby_->roleRequested("0","spectator");c.lobby_->roleRequested(QString::number(id),"player1");}
 static bool spectator(NetplayController& c,quint64 id){return c.participants_.value(id).value("role").toString()=="spectator";}
};
static void write(const QString& path,const QByteArray& b){QFile f(path);if(!f.open(QIODevice::WriteOnly)||f.write(b)!=b.size())std::abort();}
static QByteArray read(const QString& path){QFile f(path);if(!f.open(QIODevice::ReadOnly))return {};return f.readAll();}
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);auto args=app.arguments();
 if(args.size()==2){QTemporaryDir dir;write(dir.filePath("fixture.pco"),picoFixture());QProcess host,client;
  host.start(args[0],{"--host",args[1],dir.path()});if(!host.waitForStarted(5000))return 1;
  QByteArray output;for(int i=0;i<20&&!output.contains("READY");++i){host.waitForReadyRead(250);output+=host.readAllStandardOutput();}
  if(!output.contains("READY")){std::fprintf(stderr,"host startup: %s\n",host.readAllStandardError().constData());host.kill();host.waitForFinished();return 1;}
  client.start(args[0],{"--client",args[1],dir.path()});bool h=host.waitForFinished(18000),c=client.waitForFinished(3000);
  if(!h)host.kill();if(!c)client.kill();
  std::fprintf(stderr,"HOST: %s\nCLIENT: %s\n",host.readAllStandardError().constData(),client.readAllStandardError().constData());
  if(!h||!c||host.exitCode()!=0||client.exitCode()!=0)return 1;
  std::puts("PASS Pico lobby: two processes, spectator join, pen/page owner transfer, save/load, rewind and resume");return 0;
 }
 if(args.size()!=4)return 2;bool hosting=args[1]=="--host";QString root=args[3],data=root+(hosting?"/host":"/client");QDir().mkpath(data);
 QSettings settings(data+"/settings.ini",QSettings::IniFormat);EmulationSession session(args[2],data);NetplayController controller(session,data,settings,nullptr);
 QObject::connect(&session,&EmulationSession::controllerTopologyChanged,&controller,&NetplayController::setControllerTopology);
 int frames=0,matching=0,applied=0,phase=0;bool rewind=false,rewindStopped=false,saved=false,restored=false;
 QObject::connect(&session,&EmulationSession::videoFrameReady,&app,[&]{QImage image;double aspect;session.takeVideoFrame(image,aspect);++frames;});
 QObject::connect(&session,&EmulationSession::errorOccurred,&app,[&](const QString& e){std::fprintf(stderr,"CORE: %s\n",qPrintable(e));app.exit(1);});
 QObject::connect(&controller,&NetplayController::openRomRequested,&session,[&](const QString& p,bool allow){session.loadGame(p,-1,allow);});
 QObject::connect(&session,&EmulationSession::networkSnapshotApplied,&app,[&](bool ok,const QString& e){if(ok)++applied;else{std::fprintf(stderr,"snapshot: %s\n",qPrintable(e));app.exit(1);}});
 QObject::connect(&session,&EmulationSession::networkFrameReady,&app,[&](const QByteArray& bytes){MovieInput in;
  if(NetplayTimeline::parseInput(bytes.mid(16),in)&&in.pico[0]==1&&qFromLittleEndian<quint16>(in.pico.data()+4)==234&&in.pico[2]==3)++matching;
 });
 QObject::connect(&session,&EmulationSession::actionCompleted,&app,[&](const QString& text){if(hosting){if(phase==2)saved=true;if(phase==3)restored=true;}});
 QObject::connect(&session,&EmulationSession::rewindingChanged,&app,[&](bool on){if(on)rewind=true;else if(rewind)rewindStopped=true;});
 QObject::connect(&session,&EmulationSession::gameLoaded,&app,[&](const QString&,double,const QString&){
  if(hosting){NetplayScenario::create(controller);write(root+"/invite",NetplayScenario::invite(controller).toUtf8());std::puts("READY");std::fflush(stdout);}
 });
 QTimer poll;poll.setInterval(50);QObject::connect(&poll,&QTimer::timeout,&app,[&]{
  if(!hosting){QByteArray in(32,0);in[0]=1;in[1]=4;in[2]=3;qToLittleEndian<quint16>(234,in.data()+4);qToLittleEndian<quint16>(900,in.data()+6);session.setPicoInput(in);
   if(QFile::exists(root+"/done")){if(matching<20||applied<1||!rewindStopped){std::fprintf(stderr,"client evidence frames=%d matching=%d snapshots=%d rewind=%d\n",frames,matching,applied,rewindStopped);app.exit(1);}else app.exit(0);}return;}
  auto peer=NetplayScenario::ready(controller);
  if(phase==0&&peer){if(!NetplayScenario::spectator(controller,peer)){app.exit(1);return;}NetplayScenario::transfer(controller,peer);phase=1;}
  else if(phase==1&&matching>20){phase=2;session.saveState(0);}
  else if(phase==2&&saved){phase=3;session.loadState(0);}
  else if(phase==3&&restored&&matching>50){phase=4;session.setRewind(true);QTimer::singleShot(300,&session,[&]{session.setRewind(false);});}
  else if(phase==4&&rewindStopped&&matching>80){write(root+"/done","ok");phase=5;QTimer::singleShot(500,&app,[&]{app.exit(0);});}
 });poll.start();QTimer::singleShot(14000,&app,[&]{std::fprintf(stderr,"timeout phase=%d frames=%d matching=%d applied=%d saved=%d restored=%d rewind=%d\n",phase,frames,matching,applied,saved,restored,rewindStopped);app.exit(1);});
 session.setRewindEnabled(true);session.setRewindMemoryMiB(32);
 if(!hosting)NetplayScenario::join(controller,QString::fromUtf8(read(root+"/invite")));
 session.loadGame(qEnvironmentVariable("KEGA_PICO_TEST_ROM",root+"/fixture.pco"));int result=app.exec();controller.leaveSession();session.shutdown();return result;
}
