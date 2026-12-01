#include "PicoFixture.h"
#include "CoperaFixture.h"
#include "MdFmFixture.h"
#include "core/LibretroHost.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QLibrary>
#include <QFile>
#include <QCryptographicHash>
#include <cstdio>
#include <stdexcept>
static void require(bool b,const QString& m){if(!b)throw std::runtime_error(m.toStdString());}
int main(int argc,char** argv){QCoreApplication app(argc,argv);try{
 require(argc==3||argc==5,"core, mame/nuked, optional source/destination ROMs");QTemporaryDir tmp;QString e;
 auto file=[&](const char* n,const QByteArray& b){auto p=tmp.filePath(n);QFile f(p);require(f.open(QIODevice::WriteOnly)&&f.write(b)==b.size(),"fixture write");return p;};
 QString md=argc==5?QString::fromLocal8Bit(argv[3]):file("tone.md",mdFmRom(0));
 QString pico=file("plain.pco",picoFixture());
 QString copera=argc==5?QString::fromLocal8Bit(argv[4]):file("copera.pco",coperaFixture());
 LibretroHost h(argv[1],tmp.filePath("data"));h.setNukedYm2612(QString::fromLocal8Bit(argv[2])=="nuked");
 QLibrary lib(argv[1]);require(lib.load(),"core handle");
 auto profile=reinterpret_cast<void(*)(unsigned)>(lib.resolve("retro_kegarefusion_pico_profile"));require(profile,"profile API");
 // Force the generated cartridge profile through a power cycle; a soft reset
 // intentionally randomizes the CPU start phase and is not a cold-launch reference.
 auto load=[&](const QString& path){require(h.load(path,e),e);if(path==copera&&argc!=5){profile(0x80001000);require(h.hardReset(e,false),e);}};
 auto run=[&](int frames){QByteArray pcm;for(int i=0;i<frames;++i){h.runFrame();pcm+=h.audio();}return pcm;};
 load(pico);auto picoReference=run(600);load(copera);auto coperaReference=run(600);
 for(const auto& target:{copera,pico}){
  load(md);for(int i=0;i<1200;++i){h.setButtons(0,(i>=300&&i<304)?(1u<<RETRO_DEVICE_ID_JOYPAD_START):0);h.runFrame();}
  auto source=run(120);require(source.count(char(0))!=source.size(),"source must produce audio");
  load(target);auto result=run(600);const auto& reference=target==pico?picoReference:coperaReference;
  require(result==reference,QString("audio differs after MD -> %1 (%2)").arg(target==pico?"Pico":"Copera",argv[2]));
  printf("PASS %s -> %s (%s): all 600 frames PCM identical to direct launch, sha256=%s\n",qPrintable(md),qPrintable(target),argv[2],QCryptographicHash::hash(result,QCryptographicHash::Sha256).toHex().constData());
 }
 return 0;
 }catch(const std::exception& e){fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
