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
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QComboBox>
#include <QTimer>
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
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);try{
 require(argc>=2,"core required");QTemporaryDir dir;auto rom=picoFixture();auto hash=QCryptographicHash::hash(rom,QCryptographicHash::Sha256);
 QString zones=dir.path()+"/pico-zones",images=dir.path()+"/data/pico-pages";QDir().mkpath(zones);QDir().mkpath(images+"/"+hash.toHex());
 QJsonObject map=QJsonDocument::fromJson(R"({"version":1,"title":"Original Pico UI fixture","coordinate_space":"raw-pen-10bit","coverage":"partial","book":{"bounds":[60,760,413,1011],"last_page":2},"pages":[{"page":0,"rectangles":[{"id":1,"bounds":[85,785,200,880]},{"id":2,"bounds":[230,900,390,985]}]},{"page":1,"hardware_page":2,"rectangles":[{"id":7,"bounds":[60,760,1024,1024]}]}]})").object();
 map["rom_sha256"]=QJsonArray{QString(hash.toHex())};
 write(zones+"/fixture.pico-zones.json",QJsonDocument(map).toJson());
 auto parsed=PicoBook::load(zones,images,hash);require(parsed.error.isEmpty()&&parsed.zones&&parsed.lastPage==2&&parsed.pages[1].hardware==2&&parsed.pages[1].zones.size()==1,"zone parser / page mapping");
 auto bad=map;auto book=bad["book"].toObject();book["last_page"]=9;bad["book"]=book;
 write(zones+"/fixture.pico-zones.json",QJsonDocument(bad).toJson());require(!PicoBook::load(zones,images,hash).error.isEmpty(),"reject bad last_page");
 write(zones+"/fixture.pico-zones.json",QJsonDocument(map).toJson());
 QImage image(353,251,QImage::Format_RGB32);image.fill(QColor(220,240,240));{QPainter painter(&image);painter.fillRect(176,0,177,251,QColor(35,45,65));}require(image.save(images+"/"+hash.toHex()+"/page.png"),"image fixture");
 write(images+"/"+hash.toHex()+"/pack.ini",QByteArray("[pack]\nversion=2\nrom_sha256=")+hash.toHex()+"\n[page.0]\nimage=page.png\n");
 parsed=PicoBook::load(zones,images,hash);require(parsed.images&&!parsed.pages[0].image.isEmpty(),"separate SPE image manifest");
 QString error;require(DataFolders::save(dir.path(),{{"pico-zones",zones},{"pico-pages",images}},error),qPrintable(error));
 write(dir.path()+"/fixture.pco",rom);EmulationSession session(argv[1],dir.path());QWidget main;main.show();PicoWindows windows(session,dir.path(),&main);
 windows.setGame(hash,0x80000100);windows.showDevices();QElapsedTimer clock;clock.start();QDialog* pageWindow=nullptr;QDialog* devices=nullptr;QDialog* tablet=nullptr;
 for(auto* w:main.findChildren<QDialog*>()){if(w->findChild<QLabel*>(QStringLiteral("picoPageLabel")))pageWindow=w;else if(!w->findChildren<QCheckBox*>().isEmpty())devices=w;else tablet=w;}
 require(pageWindow&&devices&&tablet&&pageWindow->isVisible()&&tablet->isVisible(),"book and tablet open automatically");auto* next=pageWindow->findChild<QPushButton*>(QStringLiteral("picoNextPage"));auto* previous=pageWindow->findChild<QPushButton*>(QStringLiteral("picoPreviousPage"));auto* pageLabel=pageWindow->findChild<QLabel*>(QStringLiteral("picoPageLabel"));
 while(clock.elapsed()<5000&&!next->isEnabled())pump();require(next->isEnabled()&&!previous->isEnabled(),"asynchronous book and cover boundary");
 next->click();next->click();require(!next->isEnabled()&&previous->isEnabled()&&pageLabel->text()==QStringLiteral("2 / 2"),"next stops at cartridge last_page");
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
 auto* physical=devices->findChild<QCheckBox*>();physical->setChecked(true);require(windows.keyboardInput(),"explicit physical keyboard");toggleDevices->click();pump();require(!devices->isVisible()&&!windows.keyboardInput(),"closing devices with book toggle releases physical keyboard");
 windows.setGame({},0);pump();require(!windows.active()&&!pageWindow->isVisible(),"unload releases/hides Pico UI");
 for(int i=0;i<5;++i){windows.setGame(hash,0x80000000);windows.setGame({},0);pump();} // discard asynchronous results after unload
 windows.setGame(hash,0x80000000);windows.showDevices();pump();devices->grab().save("build/pico-ui-revision/buttons-ui.png");windows.setGame({},0);session.shutdown();std::puts("PASS Pico UI: independent packs, async loading, keyboard release and teardown");return 0;
 }catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
