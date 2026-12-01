#include "PicoFixture.h"
#include "ui/PicoWindows.h"
#include "pico/Book.h"
#include "core/EmulationSession.h"
#include "core/DataFolders.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QDialog>
#include <QComboBox>
#include <QCheckBox>
#include <QTimer>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QCryptographicHash>
#include <QSettings>
#include <cstdio>
#include <stdexcept>
static void require(bool ok,const char* s){if(!ok)throw std::runtime_error(s);}
static void write(const QString& path,const QByteArray& data){QFile f(path);require(f.open(QIODevice::WriteOnly),"open fixture");require(f.write(data)==data.size(),"write fixture");}
static void pump(){QApplication::processEvents(QEventLoop::AllEvents,20);}
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);try{
 require(argc>=2,"core required");QTemporaryDir dir;auto rom=picoFixture();auto hash=QCryptographicHash::hash(rom,QCryptographicHash::Sha256);
 QString zones=dir.path()+"/pico-zones",images=dir.path()+"/data/pico-pages";QDir().mkpath(zones);QDir().mkpath(images+"/"+hash.toHex());
 QJsonObject map=QJsonDocument::fromJson(R"({"version":1,"title":"Original Pico UI fixture","coordinate_space":"raw-pen-10bit","coverage":"partial","book":{"bounds":[60,760,413,1011],"last_page":2},"pages":[{"page":1,"hardware_page":2,"rectangles":[{"id":7,"bounds":[60,760,1024,1024]}]}]})").object();
 map["rom_sha256"]=QJsonArray{QString(hash.toHex())};
 write(zones+"/fixture.pico-zones.json",QJsonDocument(map).toJson());
 auto parsed=PicoBook::load(zones,images,hash);require(parsed.error.isEmpty()&&parsed.zones&&parsed.lastPage==2&&parsed.pages[1].hardware==2&&parsed.pages[1].zones.size()==1,"zone parser / page mapping");
 auto bad=map;auto book=bad["book"].toObject();book["last_page"]=9;bad["book"]=book;
 write(zones+"/fixture.pico-zones.json",QJsonDocument(bad).toJson());require(!PicoBook::load(zones,images,hash).error.isEmpty(),"reject bad last_page");
 write(zones+"/fixture.pico-zones.json",QJsonDocument(map).toJson());
 QImage image(353,251,QImage::Format_RGB32);image.fill(QColor(220,240,240));require(image.save(images+"/"+hash.toHex()+"/page.png"),"image fixture");
 write(images+"/"+hash.toHex()+"/pack.ini",QByteArray("[pack]\nversion=2\nrom_sha256=")+hash.toHex()+"\n[page.0]\nimage=page.png\n");
 parsed=PicoBook::load(zones,images,hash);require(parsed.images&&!parsed.pages[0].image.isEmpty(),"separate SPE image manifest");
 QString error;require(DataFolders::save(dir.path(),{{"pico-zones",zones},{"pico-pages",images}},error),qPrintable(error));
 write(dir.path()+"/fixture.pco",rom);EmulationSession session(argv[1],dir.path());QWidget main;main.show();PicoWindows windows(session,dir.path(),&main);
 windows.setGame(hash,0x80000100);windows.showDevices();QElapsedTimer clock;clock.start();QDialog* pageWindow=nullptr;QDialog* devices=nullptr;
 for(auto* w:main.findChildren<QDialog*>()){if(w->findChild<QComboBox*>())pageWindow=w;else if(!w->findChildren<QCheckBox*>().isEmpty())devices=w;}
 require(pageWindow&&devices,"book and device windows");auto* pages=pageWindow->findChild<QComboBox*>();
 while(clock.elapsed()<5000&&pages->count()!=3)pump();require(pages->count()==3,"asynchronous book finished");
 pageWindow->resize(760,500);pump();pageWindow->grab().save("build/pico-integration/book-ui.png");devices->grab().save("build/pico-integration/devices-ui.png");
 auto* physical=devices->findChild<QCheckBox*>();physical->setChecked(true);require(windows.keyboardInput(),"explicit physical keyboard");devices->close();pump();require(!windows.keyboardInput(),"closing devices releases physical keyboard");
 windows.setGame({},0);pump();require(!windows.active()&&!pageWindow->isVisible(),"unload releases/hides Pico UI");
 for(int i=0;i<5;++i){windows.setGame(hash,0x80000000);windows.setGame({},0);pump();} // discard asynchronous results after unload
 session.shutdown();std::puts("PASS Pico UI: independent packs, async loading, keyboard release and teardown");return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
