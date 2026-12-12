#include "PicoFixture.h"
#include "ui/PicoWindows.h"
#include "pico/Book.h"
#include "pico/accessory_port.h"
#include "core/EmulationSession.h"
#include "core/DataFolders.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QTimer>
#include <QFutureWatcher>
#include <QThread>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <QMouseEvent>
#include "ui/ControllerDiagram.h"
#include "ui/InputDisplayPainter.h"
#include <QPainter>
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
static void settle(int milliseconds=60) {
 QElapsedTimer clock;clock.start();while(clock.elapsed()<milliseconds){pump();QThread::msleep(1);}
}
static void finishJobs(PicoWindows& windows) {
 QElapsedTimer clock;clock.start();
 while(clock.elapsed()<5000) {
  pump();bool busy=false;
  for(auto* job:windows.findChildren<QFutureWatcherBase*>())busy|=job->isRunning();
  if(!busy){settle();return;}
  QThread::msleep(1);
 }
 throw std::runtime_error("Pico background work did not settle");
}
static qint64 liveHeap() {
#ifdef __GLIBC__
 const auto info=mallinfo2();return qint64(info.uordblks)+qint64(info.hblkhd);
#else
 return 0;
#endif
}
class PaintCounter:public QObject {
public:int paints=0;
 bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::Paint)++paints;return false;}
};
static void resources(PicoWindows& windows,QWidget& main,QDialog* book,QDialog* tablet,QDialog* devices,const QByteArray& hash) {
 windows.setGame(hash,0x80000100);windows.showDevices();finishJobs(windows);
 auto* timer=windows.findChild<QTimer*>("picoPageTimer");require(timer&&timer->isActive(),"visible book must follow restored page");
 PaintCounter counter;book->installEventFilter(&counter);tablet->installEventFilter(&counter);devices->installEventFilter(&counter);
 settle();counter.paints=0;settle(350);require(counter.paints==0,"idle Pico windows repaint without changes");
 book->showMinimized();settle();require(!timer->isActive(),"minimized book keeps polling");
 book->showNormal();finishJobs(windows);require(timer->isActive(),"restored book lost page polling");
 book->hide();tablet->hide();devices->hide();finishJobs(windows);
 require(!timer->isActive(),"hidden book keeps polling");
 const auto closedHeap=liveHeap();
 const int widgets=main.findChildren<QWidget*>().size();
 qint64 warmHeap=0,finalHeap=0,openHeap=0;
 for(int cycle=0;cycle<30;++cycle) {
  windows.setGame(hash,0x80000100);windows.showDevices();finishJobs(windows);
  if(cycle==9)openHeap=liveHeap();
  book->close();tablet->close();devices->close();finishJobs(windows);
  require(!timer->isActive(),"closed book keeps polling");
  if(cycle==9)warmHeap=liveHeap();
  windows.setGame({},0);finishJobs(windows);
  require(main.findChildren<QWidget*>().size()==widgets,"Pico windows/widgets accumulate");
 }
 finalHeap=liveHeap();
 require(finalHeap-warmHeap<1024*1024,"live allocations grew across repeated Pico loads");
 std::printf("Pico resource audit: idle paints=0; hidden/minimized timer=off; widgets=%d unchanged; live heap open=%lld closed=%lld warm=%lld final=%lld bytes\n",widgets,(long long)openHeap,(long long)closedHeap,(long long)warmHeap,(long long)finalHeap);
 // Cancel an in-flight load, then immediately reopen the same game.
 for(int i=0;i<20;++i){windows.setGame(hash,0x80000100);windows.setGame({},0);}
 finishJobs(windows);windows.setGame(hash,0x80000100);finishJobs(windows);
 require(book->findChild<QPushButton*>("picoNextPage")->isEnabled(),"cancellation lost latest book result");
 windows.setGame({},0);finishJobs(windows);
 book->removeEventFilter(&counter);tablet->removeEventFilter(&counter);devices->removeEventFilter(&counter);
}
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);try{
 if(app.arguments().value(1)=="--lookup") {
  require(argc==5,"--lookup ZONES IMAGES SHA256");
  for(int pass=0;pass<2;++pass) {
   QElapsedTimer clock;clock.start();auto book=PicoBook::load(argv[2],argv[3],QByteArray::fromHex(argv[4]));
   require(book.error.isEmpty()&&book.zones,"real zone lookup failed");
   std::printf("Book lookup %d %.3f ms images=%d\n",pass,clock.nsecsElapsed()/1e6,book.images);
  }
  return 0;
 }
 require(argc>=2,"core required");QTemporaryDir dir;auto rom=picoFixture();auto hash=QCryptographicHash::hash(rom,QCryptographicHash::Sha256);
 QString zones=dir.path()+"/pico-zones",images=dir.path()+"/data/pico-pages";QDir().mkpath(zones);QDir().mkpath(images+"/"+hash.toHex());
 QJsonObject map=QJsonDocument::fromJson(R"({"version":1,"title":"Original Pico UI fixture","coordinate_space":"raw-pen-10bit","coverage":"partial","book":{"bounds":[60,760,413,1011],"last_page":2},"pages":[{"page":0,"rectangles":[{"id":1,"bounds":[85,785,200,880]},{"id":2,"bounds":[230,900,390,985]}]},{"page":1,"hardware_page":2,"rectangles":[{"id":7,"bounds":[60,760,1024,1024]}]}]})").object();
 write(zones+"/"+hash.toHex()+".pico-zones.json",QJsonDocument(map).toJson());
 auto parsed=PicoBook::load(zones,images,hash);require(parsed.error.isEmpty()&&parsed.zones&&parsed.lastPage==2&&parsed.pages[1].hardware==2&&parsed.pages[1].zones.size()==1,"zone parser / page mapping");
 // Arbitrary files are ignored, even if they mention the same ROM.
 write(zones+"/legacy-name.pico-zones.json",QJsonDocument(map).toJson());
 require(PicoBook::load(zones,images,hash).error.isEmpty(),"lookup enumerated unrelated files");
 require(QFile::remove(zones+"/"+hash.toHex()+".pico-zones.json"),"remove canonical zone fixture");
 require(!PicoBook::load(zones,images,hash).zones,"missing hash file fell back to folder scan");
 write(zones+"/"+hash.toHex()+".pico-zones.json",QByteArray("{broken"));
 auto invalid=PicoBook::load(zones,images,hash);require(!invalid.zones&&!invalid.error.isEmpty(),"invalid JSON accepted");
 auto bad=map;auto book=bad["book"].toObject();book["last_page"]=9;bad["book"]=book;
 write(zones+"/"+hash.toHex()+".pico-zones.json",QJsonDocument(bad).toJson());require(!PicoBook::load(zones,images,hash).error.isEmpty(),"reject bad last_page");
 write(zones+"/"+hash.toHex()+".pico-zones.json",QJsonDocument(map).toJson());
 QImage image(app.arguments().contains("--resources")?QSize(2048,1456):QSize(353,251),QImage::Format_RGB32);image.fill(QColor(220,240,240));{QPainter painter(&image);painter.fillRect(176,0,177,251,QColor(35,45,65));}require(image.save(images+"/"+hash.toHex()+"/page.png"),"image fixture");
 write(images+"/"+hash.toHex()+"/pack.ini",QByteArray("[pack]\nversion=2\nrom_sha256=")+hash.toHex()+"\n[page.0]\nimage=page.png\n");
 parsed=PicoBook::load(zones,images,hash);require(parsed.images&&!parsed.pages[0].image.isEmpty(),"separate SPE image manifest");
 parsed=PicoBook::load(zones,images,hash,{},false,false);require(!parsed.images&&!parsed.zones&&parsed.pages[0].image.isEmpty(),"disabled Pico packs still used");
 parsed=PicoBook::load(zones,images,hash,{},false,true);require(parsed.images&&!parsed.zones,"Pico images independently enabled");
 parsed=PicoBook::load(zones,images,hash,{},true,false);require(parsed.zones&&!parsed.images,"Pico zones independently enabled");
 QString error;require(DataFolders::save(dir.path(),{{"pico-zones",zones},{"pico-pages",images}},error),qPrintable(error));
 write(dir.path()+"/fixture.pco",rom);EmulationSession session(argv[1],dir.path());QWidget main;main.show();PicoWindows windows(session,dir.path(),&main);
 windows.setGame(hash,0x80000100);windows.showDevices();QElapsedTimer clock;clock.start();QDialog* pageWindow=nullptr;QDialog* devices=nullptr;QDialog* tablet=nullptr;
 for(auto* w:main.findChildren<QDialog*>()){if(w->findChild<QLabel*>(QStringLiteral("picoPageLabel")))pageWindow=w;else if(!w->findChildren<QCheckBox*>().isEmpty())devices=w;else tablet=w;}
 require(pageWindow&&devices&&tablet&&pageWindow->isVisible()&&tablet->isVisible(),"book and tablet open automatically");auto* next=pageWindow->findChild<QPushButton*>(QStringLiteral("picoNextPage"));auto* previous=pageWindow->findChild<QPushButton*>(QStringLiteral("picoPreviousPage"));auto* pageLabel=pageWindow->findChild<QLabel*>(QStringLiteral("picoPageLabel"));
 while(clock.elapsed()<5000&&!next->isEnabled())pump();require(next->isEnabled()&&!previous->isEnabled(),"asynchronous book and cover boundary");
 next->click();next->click();require(!next->isEnabled()&&previous->isEnabled()&&pageLabel->text()==QStringLiteral("2 / 2"),"next stops at cartridge last_page");
 QSettings packSettings(dir.path()+"/settings.ini",QSettings::IniFormat);packSettings.setValue("packs/picoZonesEnabled",false);packSettings.setValue("packs/picoPagesEnabled",false);windows.reloadPacks();clock.restart();
 while(clock.elapsed()<5000&&!next->isEnabled())pump();next->click();next->click();require(pageLabel->text()==QStringLiteral("2 / 6"),"Pico runtime pack disable not applied");
 packSettings.setValue("packs/picoZonesEnabled",true);packSettings.setValue("packs/picoPagesEnabled",true);windows.reloadPacks();clock.restart();
 while(clock.elapsed()<5000&&!next->isEnabled())pump();next->click();next->click();require(pageLabel->text()==QStringLiteral("2 / 2"),"Pico runtime pack re-enable not applied");
 pump();QDir().mkpath("build/pico-ui-bios");pageWindow->grab().save("build/pico-ui-bios/missing-page.png");
 auto* legends=devices->findChild<QComboBox*>("picoKeyboardLegends");
 auto* keyQ=devices->findChild<QPushButton*>("picoKey15");
 auto* keyA=devices->findChild<QPushButton*>("picoKey1c");
 auto* space=devices->findChild<QPushButton*>("picoKey29");
 require(legends&&keyQ&&keyA&&space,"keyboard layout controls");
 require(keyQ->text()==QString::fromUtf8("Q\nた"),"default Latin/kana legend");
 legends->setCurrentIndex(1);require(keyQ->text()=="Q","Latin legend");
 legends->setCurrentIndex(2);require(keyQ->text()==QString::fromUtf8("た"),"kana legend");
 legends->setCurrentIndex(0);pump();
 require(keyQ->y()<keyA->y() && keyQ->x()<keyA->x() && space->width()>2*keyQ->width(),"staggered keyboard rows and wide space");
 devices->grab().save("build/pico-ui-bios/keyboard.png");
 previous->click();previous->click();require(!previous->isEnabled()&&next->isEnabled(),"previous stops at cover");
 auto* toggleTablet=pageWindow->findChild<QPushButton*>(QStringLiteral("picoToggleTablet"));
 auto* toggleDevices=pageWindow->findChild<QPushButton*>(QStringLiteral("picoToggleDevices"));
 require(toggleTablet&&toggleDevices,"book window toggles available");
 toggleTablet->click();require(!tablet->isVisible(),"tablet toggle closes");
 toggleTablet->click();require(tablet->isVisible(),"tablet toggle reopens");
 toggleDevices->click();require(!devices->isVisible(),"devices toggle closes");
 toggleDevices->click();require(devices->isVisible(),"devices toggle reopens");
 pageWindow->resize(760,500);pump();pageWindow->grab().save("build/pico-integration/book-ui.png");devices->grab().save("build/pico-integration/devices-ui.png");
 tablet->grab().save("build/pico-ui-revision/tablet-ui.png");
 ControllerDiagram diagram;diagram.setProfile(ConsoleProfile::Pico);diagram.setTargets({4,5,6,7,0,8});diagram.resize(600,400);diagram.setSelectedTarget(8,false);diagram.show();pump();diagram.grab().save("build/pico-ui-revision/settings-art.png");
 QImage osd(580,120,QImage::Format_ARGB32_Premultiplied);osd.fill(QColor(48,48,48));{QPainter painter(&osd);painter.scale(4,4);InputDisplaySlot slot;slot.device=InputDisplayDevice::Pico;InputDisplayPainter::detail::pico(painter,slot);painter.translate(72,0);slot.buttons=(1u<<4)|(1u<<0)|(1u<<8);InputDisplayPainter::detail::pico(painter,slot);}osd.save("build/pico-ui-revision/osd-pico.png");
 windows.setGame(hash,0x80000000u|SPE_ACCESSORY_PHONE_KEYPAD13);
 for(unsigned i=0;i<13;++i) {
  auto* button=devices->findChild<QPushButton*>(QStringLiteral("picoAccessory%1").arg(i));
  QString label=i<10?QString::number(i):i==10?QStringLiteral("*"):i==11?QStringLiteral("#"):QString::fromUtf8("Звонить");
  require(button&&button->text()==label,"telephone key legend does not match protocol code");
 }
 windows.setGame(hash,0x80000000u|SPE_ACCESSORY_DIRECT8);
 require(devices->findChild<QPushButton*>("picoAccessory0")->text()==QString::fromUtf8("Кнопка 1"),"telephone labels leaked into another accessory");
 windows.setGame(hash,0x80000100);windows.showDevices();finishJobs(windows);
 auto* physical=devices->findChild<QCheckBox*>();physical->setChecked(true);require(windows.keyboardInput(),"explicit physical keyboard");toggleDevices->click();pump();require(!devices->isVisible()&&!windows.keyboardInput(),"closing devices with book toggle releases physical keyboard");
 windows.setGame({},0);pump();require(!windows.active()&&!pageWindow->isVisible(),"unload releases/hides Pico UI");
 for(int i=0;i<5;++i){windows.setGame(hash,0x80000000);windows.setGame({},0);pump();} // discard asynchronous results after unload
 windows.setGame(hash,0x80000000);windows.showDevices();pump();devices->grab().save("build/pico-ui-revision/buttons-ui.png");windows.setGame({},0);if(app.arguments().contains("--resources"))resources(windows,main,pageWindow,tablet,devices,hash);session.shutdown();std::puts("PASS Pico UI: independent packs, async loading, keyboard release and teardown");return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
