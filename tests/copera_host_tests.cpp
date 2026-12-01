#include "CoperaFixture.h"
#include "core/LibretroHost.h"
#include "core/MovieSession.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QLibrary>
#include <QElapsedTimer>
#include <QDir>
#include <QCryptographicHash>
#include <cstdio>
#include <stdexcept>
static void require(bool b,const QString& s){if(!b)throw std::runtime_error(s.toStdString());}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
 require(argc>=2,"core required");QTemporaryDir tmp;QString error;LibretroHost h(argv[1],tmp.path());
 bool real=argc>2;QString path=real?QString::fromLocal8Bit(argv[2]):tmp.filePath("fixture.pco");
 if(!real){QFile f(path);require(f.open(QIODevice::WriteOnly),"fixture open");f.write(coperaFixture());}
 require(h.load(path,error),error);QLibrary lib(argv[1]);require(lib.load(),"core handle");
 auto profile=reinterpret_cast<void(*)(unsigned)>(lib.resolve("retro_kegarefusion_pico_profile"));require(profile,"profile API");
 if(!real){profile(0x80001000);h.reset();}
 require(h.isPico(),"shared Pico tools");if(real)require(h.picoProfile()&4096,"Copera content identity");
 require(h.debugCapabilities().audio&(quint64(1)<<39),"OPL3 audio controls");
 const int frames=real?6000:60;MovieInput in;in.pico[0]=1;in.pico[1]=255;
 QByteArray pcm;QElapsedTimer clock;clock.start();
 QString prefix=QStringLiteral("build/copera/")+(real?QFileInfo(path).completeBaseName():QStringLiteral("fixture"));
 for(int i=0;i<frames;++i){
  in.pico[1]=real&&i==2400?1:255;in.pico[2]=(i>=3000&&i<3020)?3:2;
  qToLittleEndian<quint16>(200,in.pico.data()+4);qToLittleEndian<quint16>(850,in.pico.data()+6);
  h.setPicoInput(in.pico);h.runFrame();if(i>=frames-120)pcm+=h.audio();
  if(real && (i==2399||i==frames-1))h.frame().save(prefix+QString("-%1.png").arg(i));
 }
 auto elapsed=clock.elapsed();
 require(pcm.count(char(0))!=pcm.size(),"non-silent PCM/FM");
 if(!real){QByteArray ram;quint32 base;bool big;require(h.cheatMemory(ram,base,big,error),error);
  require(quint8(ram[0])==0,"Copera ID register");require(qFromBigEndian<quint32>(ram.constData()+32)>0,"YMZ timer IRQ2");}
 const auto saved=h.captureMovieState();require(!saved.isEmpty(),"capture");uint8_t peek[64];
 require(h.inspectionPeek(0,KR_DEBUG_M68K,0xbff800,peek,64),"safe audio register inspection");require(saved==h.captureMovieState(),"debug reads do not acknowledge IRQ or advance chips");
 QByteArray expectedPcm;for(int i=0;i<40;++i){h.runFrame();expectedPcm+=h.audio();}auto end=h.captureMovieState();
 require(h.restoreMovieState(saved,error),error);QByteArray replay;for(int i=0;i<40;++i){h.runFrame();replay+=h.audio();}
 require(expectedPcm==replay,"PCM replay exact");require(end==h.captureMovieState(),"state replay exact");
 require(h.restoreMovieState(saved,error),error);for(int i=0;i<40;++i)h.runFrame(i==39,false);
 auto muted=h.captureMovieState();if(end!=muted){QFile a(prefix+"-expected.state"),b(prefix+"-muted.state");a.open(QIODevice::WriteOnly);b.open(QIODevice::WriteOnly);a.write(end);b.write(muted);}
 require(end==muted,"muted/skipped frames retain hardware timing");
 if(real){MovieSession m(h,tmp.path());auto movie=tmp.filePath("copera.krm");require(m.startRecording(movie,error),error);QByteArray checkpoint;
  for(int i=0;i<120;++i){in.pico[1]=i==30?2:255;in.pico[2]=i%20<10?3:2;require(m.beforeFrame(in,error),error);h.runFrame();m.afterFrame();if(i==59)checkpoint=m.captureRewind();}
  require(m.restoreRewind(checkpoint,error),error);for(int i=60;i<120;++i){in.pico[1]=i==70?3:255;in.pico[2]=2;require(m.beforeFrame(in,error),error);h.runFrame();m.afterFrame();}
  auto movieState=h.captureMovieState();auto moviePcm=h.audio();require(m.finish(false,error),error);require(m.play(movie,false,error),error);
  for(int i=0;i<120;++i){require(m.beforeFrame({},error),error);h.runFrame();m.afterFrame();}
  require(movieState==h.captureMovieState()&&moviePcm==h.audio(),"movie with page edits and rewind exact");require(m.finish(false,error),error);
 }
 QFile a(prefix+".pcm");if(a.open(QIODevice::WriteOnly))a.write(pcm);
 printf("PASS %s frames=%d wall_ms=%lld fps=%.3f profile=%08x state=%lld audio_sha=%s\n",qPrintable(path),frames,(long long)elapsed,h.fps(),h.picoProfile(),(long long)saved.size(),QCryptographicHash::hash(pcm,QCryptographicHash::Sha256).toHex().constData());
 if(!real){
  QFile resetRom(tmp.filePath("reset.pco"));require(resetRom.open(QIODevice::WriteOnly),"reset fixture");resetRom.write(coperaResetFixture());resetRom.close();
  require(h.load(resetRom.fileName(),error),error);profile(0x80001000);h.reset();h.runFrame();
  QByteArray ram;quint32 base;bool big;require(h.cheatMemory(ram,base,big,error),error);
  require(quint8(ram[0x30])==0 && quint8(ram[0x31])==0xab && quint8(ram[0x32])==0 && qFromBigEndian<quint16>(ram.constData()+0x34)==0x600d,"CPU sees immediate YMZ reset with independent FIFOs");
 }
 h.unload();profile(0);return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
