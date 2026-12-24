#include "ui/GameLibrary.h"
#include "ui/GamepadLibrary.h"
#include "ui/GamepadKeyboardLayouts.h"
#include "ui/GamepadMenu.h"
#include <QCryptographicHash>
#include "i18n/Localization.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QElapsedTimer>
#include <QThread>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
#include <QtEndian>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonDocument>
#include <cstdio>
#include <stdexcept>
static void require(bool v,const char* s){if(!v)throw std::runtime_error(s);}
static void waitUntil(const std::function<bool()>& done,int limit=10000){QElapsedTimer clock;clock.start();while(!done()&&clock.elapsed()<limit){QApplication::processEvents();QThread::msleep(1);}require(done(),"asynchronous operation timed out");}
static void settle(int ms=100){QElapsedTimer t;t.start();while(t.elapsed()<ms){QApplication::processEvents();QThread::msleep(1);}}
static void write(const QString& path,const QByteArray& data="SEGA test") {QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size(),"fixture write failed");}

static QByteArray zipFixture(){
    QByteArray data,central;
    auto u16=[](QByteArray& b,quint16 v){char p[2];qToLittleEndian(v,p);b.append(p,2);};
    auto u32=[](QByteArray& b,quint32 v){char p[4];qToLittleEndian(v,p);b.append(p,4);};
    for(const QByteArray name:{QByteArray("Alpha.md"),QByteArray("Beta.gg")}){
        const QByteArray rom(1024,'x');quint32 crc=~quint32(0);for(const unsigned char c:rom){crc^=c;for(int i=0;i<8;++i)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));}crc=~crc;
        const auto offset=data.size();u32(data,0x04034b50);u16(data,20);u16(data,0);u16(data,0);u16(data,0);u16(data,0);u32(data,crc);u32(data,rom.size());u32(data,rom.size());u16(data,name.size());u16(data,0);data+=name;data+=rom;
        u32(central,0x02014b50);u16(central,20);u16(central,20);u16(central,0);u16(central,0);u16(central,0);u16(central,0);u32(central,crc);u32(central,rom.size());u32(central,rom.size());u16(central,name.size());u16(central,0);u16(central,0);u16(central,0);u16(central,0);u32(central,0);u32(central,offset);central+=name;
    }
    const auto offset=data.size();data+=central;u32(data,0x06054b50);u16(data,0);u16(data,0);u16(data,2);u16(data,2);u32(data,central.size());u32(data,offset);u16(data,0);return data;
}

int main(int argc,char** argv){
    const bool layoutsOnly=argc==2&&QByteArray(argv[1])=="--keyboard-layouts-only";
    std::unique_ptr<QCoreApplication> application;
    if(layoutsOnly)application=std::make_unique<QCoreApplication>(argc,argv);
    else{auto* gui=new QApplication(argc,argv);gui->setQuitOnLastWindowClosed(false);application.reset(gui);}
    auto& app=*application;try{
    require(GameLibrary::supported("proto.SMP") && GameLibrary::systemFor("proto.smp")=="Mega Drive",
            "MDP cartridges should be listed under Mega Drive");
    auto verifyLayouts=[](){
        GamepadKeyboardLayouts layouts;bool ready=false;
        QObject::connect(&layouts,&GamepadKeyboardLayouts::changed,[&]{ready=true;});
        auto read=[&]{ready=false;layouts.refresh();waitUntil([&]{return ready;});};
#ifndef Q_OS_WIN
        qputenv("XKB_DEFAULT_LAYOUT","us,de,fr");qputenv("XKB_DEFAULT_VARIANT","");read();
        require(layouts.layouts().size()==3,"configured XKB layouts not discovered");
        require(layouts.layouts()[0].normal[13]=="q"&&layouts.layouts()[1].normal[18]=="z"&&layouts.layouts()[2].normal[13]=="a","QWERTY/QWERTZ/AZERTY maps wrong");
        qputenv("XKB_DEFAULT_LAYOUT","us");read();require(layouts.layouts().size()==1,"unconfigured language was added");
#else
        read();
#endif
        for(const auto& l:layouts.layouts()){
            require(l.normal.size()==48&&l.shift.size()==48,"OS layout row sizes wrong");
            std::printf("Keyboard layout: %s (%s %s %s %s)\n",qPrintable(l.name),qPrintable(l.normal[13]),qPrintable(l.normal[14]),qPrintable(l.normal[15]),qPrintable(l.normal[16]));
        }
        require(GamepadKeyboardLayouts::fallback().normal.size()==48,"fallback keyboard malformed");
    };
    verifyLayouts();if(app.arguments().contains("--keyboard-layouts-only"))return 0;
    QTemporaryDir temp;require(temp.isValid(),"temp dir");QDir root(temp.path());root.mkpath("games/日本");root.mkpath("data");
    const auto games=root.filePath("games"),data=root.filePath("data"),a=root.filePath("games/Alpha (USA).md"),b=root.filePath("games/日本/Beta (Europe).gg");
    write(a);write(b);write(root.filePath("games/Track 01.bin"));write(root.filePath("games/Disc.cue"),"FILE \"Track 01.bin\" BINARY\n TRACK 01 MODE1/2352\n INDEX 01 00:00:00\n");
    write(root.filePath("games/readme.txt"));QFile::link(games,root.filePath("games/loop"));
    GameLibrary catalog(root.filePath("data/library.json"));bool finished=false,rescanned=false;QString error;
    QObject::connect(&catalog,&GameLibrary::scanFinished,[&](bool,const QString& e,bool scanned){finished=true;error=e;rescanned=scanned;});
    QElapsedTimer clock;clock.start();catalog.scan({games,games+"/日本"});waitUntil([&]{return finished;});
    require(rescanned&&error.isEmpty()&&catalog.entries().size()==3,"catalog duplicate/CUE-track/extension/symlink filtering failed");
    std::printf("Scan 3 entries: %lld ms; index bytes: %lld\n",clock.elapsed(),QFileInfo(root.filePath("data/library.json")).size());
    {
        root.mkpath("copies/a");root.mkpath("copies/b");root.mkpath("copies/c");
        write(root.filePath("copies/a/Same.md"),"same ROM bytes");
        write(root.filePath("copies/b/Renamed.md"),"same ROM bytes");
        write(root.filePath("copies/c/Same.md"),"diff ROM bytes");
        GameLibrary copies(root.filePath("copies.json"));copies.scan({root.filePath("copies"),root.filePath("copies/a")});
        waitUntil([&]{return copies.idle();});require(copies.entries().size()==2,"copies not hidden or different content wrongly merged");
    }
    GameLibrary restored(root.filePath("data/library.json"));bool cacheNotified=false;
    QObject::connect(&restored,&GameLibrary::scanFinished,[&](bool,const QString&,bool scanned){cacheNotified=true;require(!scanned,"cache load reported a rescan");});restored.load();waitUntil([&]{return !restored.busy();});require(cacheNotified&&restored.entries().size()==3,"catalog cache restore failed");
    {
        const auto path=root.filePath("restart.json");
        root.mkpath("restart/a");root.mkpath("restart/b/nested");
        const auto first=root.filePath("restart/a"),second=root.filePath("restart/b");
        write(first+"/old.md");write(second+"/nested/new.sms");
        auto checkCatalog=[&](QStringList expected,QStringList roots={},bool update=false) {
            GameLibrary lib(path);bool notified=false,rebuilt=false;
            QObject::connect(&lib,&GameLibrary::scanFinished,[&](bool cancelled,const QString& error,bool scan){
                require(!cancelled&&error.isEmpty(),"catalog job failed");
                notified=true;rebuilt=scan;
            });
            if(update)lib.scan(roots);else lib.load();
            lib.stopTransient(); // Closing the menu must not cancel an index update.
            waitUntil([&]{return lib.idle();});
            QStringList found;for(const auto& item:lib.entries())found<<QFileInfo(item.path).fileName();
            found.sort();expected.sort();
            require(notified&&found==expected&&rebuilt==update,"unexpected catalog after restart");
        };
        checkCatalog({});
        checkCatalog({"old.md"},{first},true);
        checkCatalog({"old.md"});
        checkCatalog({"old.md","new.sms"},{first,second},true);
        require(QFile::remove(first+"/old.md"),"remove fixture");
        write(first+"/other.gg");
        checkCatalog({"old.md","new.sms"}); // No startup scan, even with changes on disk.
        checkCatalog({"other.gg","new.sms"},{first,second},true);
        checkCatalog({"other.gg","new.sms"});
        checkCatalog({"new.sms"},{second},true);
        checkCatalog({"new.sms"});
        checkCatalog({},{},true);
        checkCatalog({});
        write(path,"corrupt");
        checkCatalog({});
        checkCatalog({"new.sms"},{second},true);
        checkCatalog({"new.sms"});
    }
    QStringList missing;bool validated=false;QObject::connect(&catalog,&GameLibrary::validated,[&](const QStringList& paths){missing=paths;validated=true;});
    catalog.validate({a,root.filePath("gone.md")});waitUntil([&]{return validated;});require(missing==QStringList{root.filePath("gone.md")},"missing-path validation wrong");
    QVector<GameLibrary::Entry> browsed;QObject::connect(&catalog,&GameLibrary::browserReady,[&](const QString&,const auto& rows,const QString&){browsed+=rows;});
    catalog.browse(games);waitUntil([&]{return !catalog.browsing();});require(!browsed.isEmpty(),"browser empty");
    browsed.clear();catalog.browse({}, {}, {games,games+"/.",QDir::homePath()});
    waitUntil([&]{return !catalog.browsing();});
    require(!browsed.isEmpty()&&browsed.first().path==QDir::cleanPath(QDir::homePath()),"places did not put Home first");
    QSet<QString> locations;for(const auto& e:browsed){require(e.directory,"places contained a file");const auto id=GameLibrary::identity(e.path);require(!locations.contains(id),"duplicate place");locations.insert(id);}
    require(locations.contains(GameLibrary::identity(games))&&locations.contains(GameLibrary::identity(QDir::rootPath())),"places omitted library shortcut or system root");
    // Rapid cancellation/replacement must return immediately; stale directory
    // batches must not arrive under the replacement's identity.
    clock.restart();for(int i=0;i<100;++i)catalog.browse(i%2?games:root.filePath("games/日本"));
    require(clock.elapsed()<250,"browser cancellation blocked GUI");waitUntil([&]{return !catalog.browsing();});
    QSettings settings(root.filePath("data/settings.ini"),QSettings::IniFormat);settings.setValue("files/lastDirectory",games);settings.setValue("ui/language",qEnvironmentVariable("KEGA_TEST_LANGUAGE","en"));settings.setValue("recent/files",QStringList{root.filePath("gone.md"),a,b});settings.sync();
    Localization::initialize(argc>1?QString::fromLocal8Bit(argv[1]):QString(),data);
    GamepadMenu menu;menu.resize(1280,720);menu.setTheme(GamepadMenu::Theme::Dark);menu.configureLibrary(settings,data);menu.show();menu.showLibrary();
    auto* library=menu.library();require(library&&library->isVisible(),"library open failed");
    QVector<MenuSound> cues;QObject::connect(&menu,&GamepadMenu::soundRequested,[&](MenuSound sound){cues.push_back(sound);});
    menu.playSound(MenuSound::Move);menu.playSound(MenuSound::Confirm);menu.playSound(MenuSound::Confirm);
    require(cues==QVector<MenuSound>{MenuSound::Move,MenuSound::Confirm},"navigation suppressed confirmation or duplicated it");
    menu.setSoundsEnabled(false);menu.playSound(MenuSound::Back);require(cues.size()==2,"disabled sound emitted a cue");
    menu.setSoundsEnabled(true);settle(80);cues.clear();

    waitUntil([&]{return library->rows().size()==2;});
    require(settings.value("recent/files").toStringList()==QStringList{a,b},"deleted recent was not pruned from shared settings");
    library->navigate(MenuNavigation::Up);require(cues==QVector<MenuSound>{MenuSound::Move},"library focus change had no cue");
    library->confirm(true);require(cues.size()==1,"confirm played before release");library->confirm(false);
    require(cues.last()==MenuSound::Confirm,"search confirmation had no cue");
    settle(40);library->navigate(MenuNavigation::Back);require(cues.last()==MenuSound::Back,"search Back had no cue");
    library->selectPage(GamepadLibrary::Page::Recent);

    library->navigate(MenuNavigation::Down);require(menu.cursor().shape()==Qt::BlankCursor,"library pad did not hide cursor");
    QMouseEvent move(QEvent::MouseMove,QPointF(800,620),QPointF(800,620),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(library,&move);require(menu.cursor().shape()==Qt::ArrowCursor,"library pointer did not restore cursor");
    int opened=0;QObject::connect(library,&GamepadLibrary::openRequested,[&](const QString&,int,const QString&,qint64){++opened;});
    library->activateSelected();require(opened==1,"existing recent not selected");
    // Reach top tabs with the same directional navigation as the toolbar/list.
    library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Up);
    library->navigate(MenuNavigation::Right);require(library->page()==GamepadLibrary::Page::All,"top tabs unreachable with arrows");
    library->navigate(MenuNavigation::Right);require(library->page()==GamepadLibrary::Page::Favorites,"tab focus lost after switching page");
    library->navigate(MenuNavigation::Left);library->navigate(MenuNavigation::Left);
    require(library->page()==GamepadLibrary::Page::Recent,"left arrow did not return to Recent");
    library->navigate(MenuNavigation::Down);library->navigate(MenuNavigation::Down);
    // Keyboard and pad operate the same favorite and on-screen search controls.
    QKeyEvent favorite(QEvent::KeyPress,Qt::Key_F,Qt::NoModifier);library->handleKey(&favorite);
    require(settings.value("library/favorites").toStringList().contains(a),"favorite did not persist");
    library->navigate(MenuNavigation::Up);library->confirm(true);library->confirm(false);
    // The initial letter is Q in the familiar QWERTY row, not A in an alphabet grid.
    library->confirm(true);library->confirm(false);require(library->rows().isEmpty(),"QWERTY key did not update search immediately");
    library->navigate(MenuNavigation::Back);library->navigate(MenuNavigation::Down);library->confirm(true);library->confirm(false);
    require(library->rows().size()==2,"Down from toolbar did not reach query Clear action");
    library->confirm(true);library->confirm(false);
    QKeyEvent query(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,"Alpha");library->handleKey(&query);
    require(library->rows().size()==1&&library->rows().first().path==a,"live search waited for Enter");
    if(const auto out=qEnvironmentVariable("KEGA_KEYBOARD_SCREENSHOT");!out.isEmpty())require(menu.grab().save(out),"docked keyboard screenshot failed");
    // Deletion also updates the visible matches before the keyboard is closed.
    QKeyEvent liveDelete(QEvent::KeyPress,Qt::Key_Backspace,Qt::NoModifier);for(int i=0;i<5;++i)library->handleKey(&liveDelete);
    require(library->rows().size()==2,"live backspace did not restore matches");library->handleKey(&query);
    QKeyEvent accept(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);library->handleKey(&accept);
    require(library->rows().size()==1&&library->rows().first().path==a,"on-screen search did not filter");
    library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Up);library->confirm(true);library->confirm(false);
    for(int i=0;i<5;++i){QKeyEvent backspace(QEvent::KeyPress,Qt::Key_Backspace,Qt::NoModifier);library->handleKey(&backspace);}library->handleKey(&accept);
    require(library->rows().size()==2,"search clear failed");
    // It existed when listed, then disappeared before confirmation.
    waitUntil([&]{return library->catalog()->idle();});
    require(QFile::remove(a),"remove selected game fixture");library->activateSelected();require(opened==1,"deleted selection was launched");require(library->rows().size()==1&&library->rows().first().path==b,"deleted row not removed");
    library->selectPage(GamepadLibrary::Page::All);settle();
    for(const QSize size:{QSize(640,480),QSize(1280,720),QSize(1280,800),QSize(1920,1080),QSize(3840,2160)}){menu.resize(size);settle(10);require(library->size()==menu.size(),"library bounds after resize");require(!library->grab().isNull(),"library rendering empty");}
    menu.resize(1280,720);library->selectPage(GamepadLibrary::Page::Recent);settle();
    if(const auto out=qEnvironmentVariable("KEGA_LIBRARY_SCREENSHOT");!out.isEmpty())require(menu.grab().save(out),"screenshot failed");
    // A multi-ROM archive uses the same loader member identity, without unpacking.
    const auto zip=root.filePath("games/Bundle.zip");write(zip,zipFixture());library->setRecent({zip});library->selectPage(GamepadLibrary::Page::Recent);library->activateSelected();
    waitUntil([&]{return !library->catalog()->browsing();});require(library->page()==GamepadLibrary::Page::Archive&&library->rows().size()==2,"archive member picker failed");
    library->navigate(MenuNavigation::Down);library->navigate(MenuNavigation::Down);
    QString chosen;int chosenIndex=-1;QObject::connect(library,&GamepadLibrary::openRequested,[&](const QString&,int member,const QString& name,qint64){chosen=name;chosenIndex=member;});
    library->confirm(true);library->confirm(false);require(chosen=="Beta.gg"&&chosenIndex==1,"archive selection lost member identity");
    // Back restores the caller, including archives opened from Recent.
    library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Confirm);require(library->page()==GamepadLibrary::Page::Recent,"archive header Back lost its Recent origin");
    auto click=[&](GamepadLibrary* browser,QPoint point){
        browser->grab();
        QMouseEvent down(QEvent::MouseButtonPress,point,point,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,point,point,Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(browser,&down);QApplication::sendEvent(browser,&up);
    };
    auto focusToolbar=[&](GamepadLibrary* browser){
        browser->grab();
        for(int x:{49,50}){QMouseEvent move(QEvent::MouseMove,QPointF(x,145),QPointF(x,145),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(browser,&move);}
    };
    auto toolbar=[&](GamepadLibrary* browser,int index,int count){
        if(index==count-1){click(browser,QPoint(50,80));return;}
        focusToolbar(browser);
        if(index==0){browser->navigate(MenuNavigation::Confirm);return;}
        browser->navigate(MenuNavigation::Right);
        if(count==6&&index>1){browser->navigate(MenuNavigation::Right);browser->navigate(MenuNavigation::Right);}
        browser->navigate(MenuNavigation::Confirm);
        if(count==6&&index>1){for(int i=2;i<index;++i)browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Confirm);}
        else if(count==4){for(int i=1;i<index;++i)browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Confirm);}
    };
    library->selectPage(GamepadLibrary::Page::All);
    if(const auto out=qEnvironmentVariable("KEGA_ALL_GAMES_SCREENSHOT");!out.isEmpty())require(menu.grab().save(out),"all-games screenshot failed");
    focusToolbar(library);library->navigate(MenuNavigation::Right);library->navigate(MenuNavigation::Confirm);
    library->navigate(MenuNavigation::Down);library->navigate(MenuNavigation::Confirm);
    require(!library->rows().isEmpty(),"system chooser produced empty known system");
    const auto selectedSystem=library->rows().first().system;for(const auto& row:library->rows())require(row.system==selectedSystem,"system chooser did not filter");
    focusToolbar(library);library->navigate(MenuNavigation::Right);library->navigate(MenuNavigation::Confirm);
    library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Confirm);
    require(library->rows().size()>1,"All systems did not reset filter");library->selectPage(GamepadLibrary::Page::Recent);
    {
        const auto dir=root.filePath("folder-ui");QDir().mkpath(dir);
        QSettings prefs(dir+"/settings.ini",QSettings::IniFormat);
        prefs.setValue("library/folders",QStringList{QDir::rootPath(),dir+"/"+QString(140,'W')});
        GamepadMenu host;host.configureLibrary(prefs,dir);host.resize(1100,720);host.show();host.showLibrary();
        auto* browser=host.library();
        for(auto page:{GamepadLibrary::Page::Recent,GamepadLibrary::Page::All,GamepadLibrary::Page::Favorites}){
            browser->selectPage(page);focusToolbar(browser);
            browser->navigate(MenuNavigation::Left);
            browser->navigate(MenuNavigation::Confirm);
            require(browser->page()==GamepadLibrary::Page::Folders,"dedicated folders button missing");
            browser->navigate(MenuNavigation::Back);
            require(browser->page()==page,"folders Back lost original tab");
        }
        browser->selectPage(GamepadLibrary::Page::Folders);browser->grab();
        const QPoint second(80,300);
        browser->beginTouch(second);settle(620);browser->tapTouch(second);browser->grab();
        require(browser->page()==GamepadLibrary::Page::Folders,"holding a folder opened it");
        auto* scroll=browser->findChild<QVariantAnimation*>("gamepadTextScroll");
        require(scroll&&scroll->state()==QAbstractAnimation::Running,"long folder did not scroll");
        browser->navigate(MenuNavigation::Up);browser->grab();
        require(scroll->state()==QAbstractAnimation::Stopped,"short folder kept scrolling");
        host.hide();
    }
    {
        using Page=GamepadLibrary::Page;
        const auto dir=root.filePath("empty-library");QDir().mkpath(dir);
        QSettings prefs(dir+"/settings.ini",QSettings::IniFormat);
        prefs.setValue("files/lastDirectory",games);
        GamepadMenu host;host.resize(1100,720);host.setTheme(GamepadMenu::Theme::Dark);
        host.configureLibrary(prefs,dir);host.show();host.showLibrary();
        auto* browser=host.library();waitUntil([&]{return browser->catalog()->idle();});
        int launches=0;
        QObject::connect(browser,&GamepadLibrary::openRequested,&host,[&]{++launches;});
        const auto checkPicker=[&](Page origin,bool expectFolder){
            require(browser->page()==Page::Files && !launches,"empty shortcut did not open the picker");
            waitUntil([&]{return !browser->catalog()->browsing();});
            bool hasFiles=false;
            for(const auto& row:browser->rows())if(!row.directory)hasFiles=true;
            require(hasFiles!=expectFolder,"wrong picker mode for library shortcut or Open file action");
            browser->navigate(MenuNavigation::Back);
            require(browser->page()==origin && browser->rows().isEmpty(),"empty shortcut lost its origin or added a fake game");
        };
        for(auto page:{Page::Recent,Page::All}){
            browser->selectPage(page);browser->grab();
            if(const auto out=qEnvironmentVariable("KEGA_EMPTY_SCREENSHOTS");!out.isEmpty())
                require(host.grab().save(out+(page==Page::Recent?"/recent.png":"/all.png")),"empty screenshot failed");
            browser->confirm(true);browser->confirm(false);checkPicker(page,page==Page::All);
            browser->navigate(MenuNavigation::Up);browser->navigate(MenuNavigation::Down);
            browser->navigate(MenuNavigation::Confirm);checkPicker(page,page==Page::All);
            click(browser,QPoint(95,249));checkPicker(page,page==Page::All);
            browser->grab();browser->beginTouch({95,249});browser->tapTouch({95,249});checkPicker(page,page==Page::All);
            // The only remaining action wraps to itself, never a game-specific action.
            browser->navigate(MenuNavigation::Up);
            for(int i=0;i<3;++i)browser->navigate(MenuNavigation::Right);
            browser->navigate(MenuNavigation::Confirm);
            browser->navigate(MenuNavigation::Up);
            browser->navigate(MenuNavigation::Confirm);checkPicker(page,false);
        }
        browser->selectPage(Page::Favorites);click(browser,QPoint(95,249));
        require(browser->page()==Page::Favorites,"empty favorites got an open shortcut");
        browser->selectPage(Page::Folders);
        browser->navigate(MenuNavigation::Right);browser->navigate(MenuNavigation::Confirm);
        checkPicker(Page::Folders,true);
        require(prefs.value("library/folders").toStringList().isEmpty(),"cancel added a folder");
        browser->selectPage(Page::All);browser->activateSelected();
        waitUntil([&]{return !browser->catalog()->browsing();});
        toolbar(browser,1,3);
        require(browser->page()==Page::All && prefs.value("library/folders").toStringList()==QStringList{games},
                "All Games shortcut did not add folder and return directly");
        waitUntil([&]{return browser->catalog()->idle()&&!browser->rows().isEmpty();});
        browser->selectPage(Page::Recent);browser->setRecent({b});browser->activateSelected();
        require(launches==1&&browser->rows().size()==1,"first game did not take focus when the library populated");
        browser->setRecent({});browser->activateSelected();
        require(launches==1&&browser->page()==Page::Files,"last removal did not restore shortcut");
        host.hide();
    }
    {
        // Neither the ROM filename nor its system icon determines the region.
        const auto dir=root.filePath("flag-library");
        QDir().mkpath(dir+"/signatures");
        const auto first=dir+"/A Very Long Keyboard Adventure - Special Edition With A Long Title For The Scrolling Test (France).sc",second=dir+"/Console.sg",third=dir+"/Third.md";
        const QStringList paths{first,second,third};
        QByteArray dat="clrmamepro (\nname \"Sega - SG-1000\"\n)\n";
        const QList<QByteArray> regions{"Japan / USA","Europe","World"};
        for(int i=0;i<paths.size();++i){
            const auto payload=QByteArray(8192,char(i+1));
            write(paths[i],payload);
            dat+="game (\nname \"Entry "+QByteArray::number(i)+"\"\nregion \""+regions[i]+"\"\nrom ( name \"cart\" size 8192 sha1 "+
                QCryptographicHash::hash(payload,QCryptographicHash::Sha1).toHex()+" )\n)\n";
        }
        write(dir+"/signatures/flags.dat",dat);
        QSettings prefs(dir+"/settings.ini",QSettings::IniFormat);
        prefs.setValue("recent/files",paths);prefs.setValue("library/favorites",QStringList{first});
        for(bool list:{false,true}){
            prefs.setValue("library/views/recent",list?"list":"covers");
            GamepadMenu host;host.resize(1100,720);host.setTheme(GamepadMenu::Theme::Dark);
            host.configureLibrary(prefs,dir);auto* browser=host.library();browser->setMediaRoot(dir);
            host.show();host.showLibrary();browser->selectPage(GamepadLibrary::Page::Recent);
            auto* db=browser->catalog();waitUntil([&]{return db->idle();});settle(250);
            waitUntil([&]{return db->idle();});
            require(browser->rows().size()==3&&browser->rows()[0].system=="SC-3000"&&browser->rows()[1].system=="SG-1000","SC-3000 library system");
            require(db->media(first).region=="Japan / USA"&&db->media(second).region=="Europe","missing visible region");
            const auto shot=host.grab().toImage();
            const auto out=qEnvironmentVariable("KEGA_EMPTY_SCREENSHOTS");
            if(!out.isEmpty())shot.save(out+(list?"/flags-list.png":"/flags-covers.png"));
            const auto colored=[&](QRect rect,auto predicate){
                for(int y=rect.top();y<=rect.bottom();++y)for(int x=rect.left();x<=rect.right();++x)
                    if(predicate(shot.pixelColor(qRound(x*shot.devicePixelRatio()),qRound(y*shot.devicePixelRatio()))))return true;
                return false;
            };
            const int start=list?569:305,y=list?303:250;
            require(colored({start,y-9,28,18},[](QColor c){return c.red()>150&&c.green()<65;}),"Japan flag missing");
            require(colored({start+34,y-9,28,18},[](QColor c){return c.red()>160&&c.green()<100;}),"USA flag missing");
            require(colored({list?645:502,y-9,20,18},[](QColor c){return c.green()>180&&c.blue()>180&&c.red()<150;}),"favorite star obscured");
            auto checkScroll=[&](QRect title,QRect badges){
                auto* scroll=browser->findChild<QVariantAnimation*>("gamepadTextScroll");
                const auto initial=host.grab().toImage();
                require(scroll&&scroll->state()==QAbstractAnimation::Running,"long game name did not scroll");
                const auto pixels=[&](QRect area){
                    return QRectF(area.x()*initial.devicePixelRatio(),area.y()*initial.devicePixelRatio(),
                                  area.width()*initial.devicePixelRatio(),area.height()*initial.devicePixelRatio()).toRect();
                };
                for(int phase:{1,2,3}){
                    scroll->setCurrentTime(phase*scroll->duration()/4);
                    const auto moved=host.grab().toImage();
                    require(moved.copy(pixels(title))!=initial.copy(pixels(title)),"title remained stationary");
                    require(moved.copy(pixels(badges))==initial.copy(pixels(badges)),"title scrolled over flags or favorite");
                }
            };
            if(list)checkScroll({90,281,460,43},{562,281,108,43});
            else checkScroll({310,480,206,75},{304,233,218,37});
            host.setTouchInterface();host.resize(640,360);
            if(!out.isEmpty())host.grab().save(out+(list?"/flags-touch-list.png":"/flags-touch-covers.png"));
            if(list)checkScroll({58,154,250,24},{319,154,68,24});
            else checkScroll({232,280,166,43},{231,120,168,22});
            host.hide();
        }
    }
    // Actions is a transient popup: Back closes it without leaving the library,
    // and dismissing it over a game must not activate that underlying game.
    int backRequests=0;QObject::connect(library,&GamepadLibrary::backRequested,[&]{++backRequests;});
    focusToolbar(library);for(int i=0;i<3;++i)library->navigate(MenuNavigation::Right);library->navigate(MenuNavigation::Confirm);
    if(const auto out=qEnvironmentVariable("KEGA_ACTIONS_SCREENSHOT");!out.isEmpty())require(menu.grab().save(out),"actions screenshot failed");
    library->navigate(MenuNavigation::Back);require(backRequests==0&&library->page()==GamepadLibrary::Page::Recent,"popup Back escaped library");
    library->navigate(MenuNavigation::Confirm);const int beforeDismiss=opened;click(library,QPoint(80,260));
    require(opened==beforeDismiss&&library->page()==GamepadLibrary::Page::Recent,"popup dismissal launched underlying game");
    // The compact header Back remains reachable with directional input.
    focusToolbar(library);library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Left);
    library->navigate(MenuNavigation::Confirm);require(backRequests==1,"header Back unreachable");menu.showLibrary();

    toolbar(library,2,6);waitUntil([&]{return !library->catalog()->browsing();});
    require(library->page()==GamepadLibrary::Page::Files,"Open file did not enter browser");
    toolbar(library,1,3);require(library->page()==GamepadLibrary::Page::Folders,"folders page missing");
    library->navigate(MenuNavigation::Back);waitUntil([&]{return !library->catalog()->browsing();});
    require(library->page()==GamepadLibrary::Page::Files,"Folders Back jumped to All instead of Files");
    library->navigate(MenuNavigation::Up);library->navigate(MenuNavigation::Right);library->navigate(MenuNavigation::Confirm);require(library->page()==GamepadLibrary::Page::Folders,"Back did not focus the first file row");
    toolbar(library,0,4);waitUntil([&]{return !library->catalog()->browsing();});
    require(library->page()==GamepadLibrary::Page::Files,"Add folder browser missing");
    library->navigate(MenuNavigation::Back);require(library->page()==GamepadLibrary::Page::Folders,"Add folder cancel lost origin");
    toolbar(library,0,4);waitUntil([&]{return !library->catalog()->browsing();});
    toolbar(library,1,3);require(library->page()==GamepadLibrary::Page::Folders,"Add folder completion lost origin");
    require(settings.value("library/folders").toStringList().contains(games),"folder was not added");
    // Scanner publications must not eat a press between down and up.
    // Exercise the same queued rebuild used for scan batches, independent of IO speed.
    settle();focusToolbar(library);library->confirm(true,true);library->catalog()->changed();settle(250);library->catalog()->scanFinished(false,{});library->confirm(false,true);
    require(library->page()==GamepadLibrary::Page::Files,"catalog refresh ate Add folder keyboard press");
    waitUntil([&]{return !library->catalog()->browsing();});library->navigate(MenuNavigation::Back);
    focusToolbar(library);library->navigate(MenuNavigation::Right);library->confirm(true);library->catalog()->changed();settle(250);library->confirm(false);
    library->navigate(MenuNavigation::Back);require(library->page()==GamepadLibrary::Page::Folders,"catalog refresh ate Actions gamepad press");
    library->grab();
    QMouseEvent heldDown(QEvent::MouseButtonPress,QPointF(260,145),QPointF(260,145),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QMouseEvent heldUp(QEvent::MouseButtonRelease,QPointF(260,145),QPointF(260,145),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(library,&heldDown);library->catalog()->changed();settle(250);QApplication::sendEvent(library,&heldUp);
    library->navigate(MenuNavigation::Back);require(library->page()==GamepadLibrary::Page::Folders,"catalog refresh ate Actions mouse press");

    click(library,QPoint(50,249));waitUntil([&]{return !library->catalog()->browsing();});
    require(library->page()==GamepadLibrary::Page::Files,"saved root folder did not open");
    library->navigate(MenuNavigation::Back);require(library->page()==GamepadLibrary::Page::Folders,"saved root Back lost folder list");
    library->navigate(MenuNavigation::Back);waitUntil([&]{return !library->catalog()->browsing();});
    require(library->page()==GamepadLibrary::Page::Files,"nested folder operations lost file-browser origin");
    // Places opens first; manual path entry remains a secondary action.
    toolbar(library,0,3);waitUntil([&]{return !library->catalog()->browsing();});
    require(!library->rows().isEmpty()&&!library->rows().first().parent,"Places did not open locations");
    toolbar(library,0,2);
    QKeyEvent wipe(QEvent::KeyPress,Qt::Key_Backspace,Qt::NoModifier);for(int i=0;i<games.size();++i)library->handleKey(&wipe);
    QKeyEvent pathText(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,games+"/日本");library->handleKey(&pathText);library->handleKey(&accept);
    waitUntil([&]{return !library->catalog()->browsing();});require(library->rows().size()==2&&library->rows().first().parent&&library->rows().last().path==b,"gamepad path browser did not enter Unicode directory");
    library->navigate(MenuNavigation::Back);waitUntil([&]{return !library->catalog()->browsing();});
    require(!library->rows().isEmpty()&&!library->rows().first().parent,"typed path Back did not return to Places");
    library->navigate(MenuNavigation::Back);waitUntil([&]{return !library->catalog()->browsing();});
    require(library->rows().first().parent,"Places Back did not restore previous directory");
    library->navigate(MenuNavigation::Back);require(library->page()==GamepadLibrary::Page::Recent,"Files Back lost root tab");
    // Each root tab and an archive entered through Files retain their own origin.
    for(auto page:{GamepadLibrary::Page::All,GamepadLibrary::Page::Favorites}){
        library->selectPage(page);toolbar(library,2,6);waitUntil([&]{return !library->catalog()->browsing();});
        int row=-1;for(int i=0;i<library->rows().size();++i)if(library->rows()[i].path==zip)row=i;
        require(row>=0,"archive fixture absent from file browser");click(library,QPoint(50,249+row*54));
        waitUntil([&]{return !library->catalog()->browsing();});require(library->page()==GamepadLibrary::Page::Archive,"file archive did not open");
        library->navigate(MenuNavigation::Back);waitUntil([&]{return !library->catalog()->browsing();});
        require(library->page()==GamepadLibrary::Page::Files,"archive Back lost Files origin");
        library->navigate(MenuNavigation::Back);require(library->page()==page,"Files Back lost root tab");
    }
    // Repeated tab/back/open does not create windows, pollers or retained jobs.
    for(int i=0;i<30;++i){library->selectPage(GamepadLibrary::Page::All);library->navigate(MenuNavigation::Back);menu.showLibrary();}
    menu.hide();waitUntil([&]{return library->catalog()->idle();});settle(100);require(menu.findChildren<GamepadLibrary*>().size()==1,"library widgets accumulated");require(menu.cursor().shape()!=Qt::BlankCursor,"hidden menu retained cursor override");
    // The same browser/keyboard serves typed file selection without loading a
    // second game catalog, image jobs, favorites or ROM/archive behavior.
    root.mkpath("presets/sub");const auto presets=root.filePath("presets");
    const auto preset=root.filePath("presets/Filter.GLSLP"),source=root.filePath("presets/Filter.glsl");
    write(preset);write(source);write(root.filePath("presets/save.krs"));write(root.filePath("presets/movie.krm"));write(root.filePath("presets/game.md"));
    menu.show();int picked=0;QString pickedPath;
    auto choose=[&](QStringList suffixes){menu.chooseFile("Choose shader",presets,suffixes,[&](const QString& path){++picked;pickedPath=path;return true;});};
    const auto recentBefore=settings.value("recent/files"),favoriteBefore=settings.value("library/favorites");
    choose({"glslp","glsl"});auto* picker=menu.filePicker();require(picker&&picker->isVisible(),"typed picker did not open");
    waitUntil([&]{return !picker->catalog()->browsing();});
    require(picker->rows().size()==4&&picker->rows().first().parent&&picker->catalog()->entries().isEmpty(),"typed picker scanned ROMs or loaded game index");
    for(const auto& e:picker->rows())if(!e.directory)require(e.system=="GLSL"||e.system=="GLSLP","file picker labeled files as consoles");
    toolbar(picker,0,3);waitUntil([&]{return !picker->catalog()->browsing();});
    require(!picker->rows().first().parent,"typed picker Places did not open");
    int shortcut=-1;for(int i=0;i<picker->rows().size();++i)if(picker->rows()[i].path==games)shortcut=i;
    require(shortcut>=0,"typed picker omitted updated library folders");
    if(const auto out=qEnvironmentVariable("KEGA_PLACES_SCREENSHOT");!out.isEmpty())require(menu.grab().save(out),"Places screenshot failed");
    click(picker,QPoint(50,249+shortcut*54));waitUntil([&]{return !picker->catalog()->browsing();});
    require(picker->rows().first().parent,"library shortcut failed to open folder");
    menu.navigate(MenuNavigation::Back);waitUntil([&]{return !picker->catalog()->browsing();});
    require(!picker->rows().first().parent,"shortcut Back lost Places");
    menu.navigate(MenuNavigation::Back);waitUntil([&]{return !picker->catalog()->browsing();});
    require(picker->rows().size()==4&&picker->rows().first().parent,"Places Back lost picker directory");
    menu.navigate(MenuNavigation::Next);require(picker->page()==GamepadLibrary::Page::Files,"bumper escaped file picker into library");
    menu.navigate(MenuNavigation::Right);menu.setConfirmPressed(true);menu.setConfirmPressed(false);
    QKeyEvent fileQuery(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,"GLSLP");menu.handleKey(&fileQuery);
    require(picker->rows().size()==3&&picker->rows()[0].parent&&picker->rows()[1].directory&&picker->rows().last().path==preset,"file picker search hid directories or failed to filter files");
    menu.navigate(MenuNavigation::Back);picker->handleKey(&favorite);require(settings.value("library/favorites")==favoriteBefore,"picker changed favorites");
    if(const auto out=qEnvironmentVariable("KEGA_FILE_PICKER_SCREENSHOT");!out.isEmpty())require(menu.grab().save(out),"file picker screenshot failed");
    menu.navigate(MenuNavigation::Down);menu.navigate(MenuNavigation::Down);menu.setConfirmPressed(true);menu.setConfirmPressed(false);
    require(picked==1&&pickedPath==preset&&!picker->isVisible(),"file selection did not close and return result");
    choose({"glslp"});waitUntil([&]{return !picker->catalog()->browsing();});
    menu.navigate(MenuNavigation::Down);menu.setConfirmPressed(true);menu.setConfirmPressed(false);
    waitUntil([&]{return !picker->catalog()->browsing();});require(picker->rows().size()==1&&picker->rows().first().parent,"initial file focus was not the first row");
    menu.navigate(MenuNavigation::Back);waitUntil([&]{return !picker->catalog()->browsing();});
    require(picker->isVisible()&&picker->rows().size()==3,"Back closed picker instead of returning from child folder");
    menu.navigate(MenuNavigation::Down);menu.navigate(MenuNavigation::Confirm);waitUntil([&]{return !picker->catalog()->browsing();});
    require(picker->rows().size()==1,"Back did not focus the first file row");
    picker->activateSelected();waitUntil([&]{return !picker->catalog()->browsing();});
    require(picker->rows().size()==3&&picker->rows().last().path==preset,"parent entry did not return to containing folder");
    menu.navigate(MenuNavigation::Back);
    require(!picker->isVisible(),"Back re-entered the child after navigating up");
    menu.chooseFile("Root",QDir::rootPath(),{"glslp"},[&](const QString&){++picked;return true;});
    waitUntil([&]{return !picker->catalog()->browsing();});require(picker->rows().first().parent,"root lacks Computer parent");
    picker->activateSelected();waitUntil([&]{return !picker->catalog()->browsing();});
    require(!picker->rows().isEmpty()&&!picker->rows().first().parent&&picker->rows().first().directory,"root parent did not open locations");menu.navigate(MenuNavigation::Back);
    // History stays bounded, and rapid Back works before asynchronous reloads finish.
    choose({"glslp"});waitUntil([&]{return !picker->catalog()->browsing();});
    for(int i=0;i<35;++i){
        click(picker,QPoint(50,303));waitUntil([&]{return !picker->catalog()->browsing();});
        require(picker->rows().size()==1,"deep navigation did not enter child");
        picker->activateSelected();waitUntil([&]{return !picker->catalog()->browsing();});
    }
    menu.navigate(MenuNavigation::Back);require(!picker->isVisible(),"repeated child/parent navigation accumulated return history");
    QString deep=presets;for(int i=0;i<40;++i){deep+="/deep";require(QDir().mkpath(deep),"deep directory fixture failed");}
    choose({"glslp"});waitUntil([&]{return !picker->catalog()->browsing();});
    for(int i=0;i<40;++i){click(picker,QPoint(50,303));waitUntil([&]{return !picker->catalog()->browsing();});}
    for(int i=0;i<32;++i){require(picker->isVisible(),"bounded history lost initial picker screen");menu.navigate(MenuNavigation::Back);}
    require(picker->isVisible(),"history did not retain entry location");menu.navigate(MenuNavigation::Back);
    require(!picker->isVisible(),"navigation history grew beyond its bound");
    require(QDir(presets+"/deep").removeRecursively(),"deep fixture cleanup failed");
    waitUntil([&]{return picker->catalog()->idle();});
    // Rejecting a malformed file keeps the picker open for another choice.
    menu.chooseFile("Choose shader",presets,{"glslp"},[&](const QString&){++picked;picker->setMessage("Invalid preset");return false;});
    waitUntil([&]{return !picker->catalog()->browsing();});picker->navigate(MenuNavigation::Down);picker->navigate(MenuNavigation::Down);picker->navigate(MenuNavigation::Down);picker->activateSelected();
    require(picker->isVisible()&&picked==2,"failed load closed the picker");menu.navigate(MenuNavigation::Back);
    require(!picker->isVisible()&&picked==2,"picker cancel invoked selection");
    for(int i=0;i<30;++i){choose({i%2?"krs":"krm"});menu.navigate(MenuNavigation::Back);}
    choose({"glslp"});waitUntil([&]{return !picker->catalog()->browsing();});
    picker->navigate(MenuNavigation::Down);picker->navigate(MenuNavigation::Down);picker->navigate(MenuNavigation::Down);QFile::remove(preset);picker->activateSelected();
    require(picked==2&&picker->isVisible()&&settings.value("recent/files")==recentBefore,"missing selected file invoked callback or changed recents");
    menu.hide();waitUntil([&]{return picker->catalog()->idle();});
    require(picker->rows().isEmpty()&&menu.findChildren<GamepadLibrary*>().size()==2,"picker retained rows or accumulated widgets");
    require(!picker->catalog()->image(source),"file picker requested game pictures");
    // A held confirm belongs to the selected game, not to the popup it opens.
    // Use real down/up events for all three input sources and async row refresh.
    {
        const auto dir=root.filePath("context");QDir().mkpath(dir);
        const auto first=dir+"/First.md",second=dir+"/Second.gg";
        write(first,"context first");write(second,"context second");
        for(const auto& ext:QStringList{"sms","sg","32x","cue","mmi","pco","atf"})
            write(dir+"/Console."+ext,QByteArray("context ")+ext.toUtf8());
        QSettings prefs(dir+"/settings.ini",QSettings::IniFormat);
        prefs.setValue("recent/files",QStringList{first,second});prefs.setValue("library/folders",QStringList{dir});prefs.setValue("files/lastDirectory",dir);
        {
            GameLibrary initial(dir+"/library.json");
            initial.scan({dir});waitUntil([&]{return initial.idle();});
            write(dir+"/AddedLater.sms","unindexed file");
        }
        GamepadMenu host;host.setTheme(GamepadMenu::Theme::Dark);host.configureLibrary(prefs,dir);host.resize(1280,720);host.show();host.showLibrary();
        auto* browser=host.library();waitUntil([&]{return browser->catalog()->idle();});settle(250);browser->selectPage(GamepadLibrary::Page::Recent);
        int launches=0,removed=0;QString removedPath;
        QObject::connect(browser,&GamepadLibrary::openRequested,[&](const QString&,int,const QString&,qint64){++launches;});
        QObject::connect(browser,&GamepadLibrary::recentRemoved,[&](const QString& path){++removed;removedPath=path;});
        browser->confirm(true);settle(600);
        require(launches==0,"held gamepad confirm launched game");
        browser->setRecent({second,first});settle(50);
        require(browser->rows().first().path==first,"async update moved context target");
        browser->confirm(false);
        browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Down);browser->confirm(true);browser->confirm(false);
        require(launches==0&&prefs.value("library/favorites").toStringList()==QStringList{first},"hold release activated popup or changed wrong favorite");
        QKeyEvent keyDown(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier),keyUp(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);
        browser->handleKey(&keyDown);settle(600);browser->handleKey(&keyUp);
        if(const auto out=qEnvironmentVariable("KEGA_CONTEXT_SCREENSHOT");!out.isEmpty())require(host.grab().save(out),"context screenshot failed");
        browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Down);browser->confirm(true);browser->confirm(false);
        require(removed==1&&removedPath==first&&prefs.value("recent/files").toStringList()==QStringList{second},"context remove did not update only recents");
        require(QFileInfo::exists(first)&&prefs.value("library/favorites").toStringList().contains(first),"remove recent touched ROM or favorite");
        require(browser->catalog()->entries().size()==9,"remove recent removed catalog entry");
        // The same removal is available in the existing Recent > Actions list.
        focusToolbar(browser);for(int i=0;i<3;++i)browser->navigate(MenuNavigation::Right);browser->navigate(MenuNavigation::Confirm);
        browser->navigate(MenuNavigation::Up);browser->navigate(MenuNavigation::Confirm);
        require(removed==2&&removedPath==second&&browser->rows().isEmpty()&&QFileInfo::exists(second),"Actions did not remove the last recent safely");
        browser->selectPage(GamepadLibrary::Page::Favorites);browser->grab();
        QMouseEvent down(QEvent::MouseButtonPress,QPointF(90,249),QPointF(90,249),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,QPointF(90,249),QPointF(90,249),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(browser,&down);settle(600);QApplication::sendEvent(browser,&up);
        browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Confirm);
        require(launches==0&&prefs.value("library/favorites").toStringList().isEmpty()&&browser->rows().isEmpty(),"held mouse click launched game or failed to remove favorite");
        browser->selectPage(GamepadLibrary::Page::All);browser->confirm(true);settle(50);browser->cancelPress();settle(750);browser->confirm(false);
        require(launches==0,"cancelled hold launched game");
        browser->confirm(true);browser->confirm(false);require(launches==1,"short click stopped launching games");
        browser->confirm(true);settle(600);browser->confirm(false);require(launches==1,"hold release selected Launch");
        browser->confirm(true);browser->confirm(false);require(launches==2,"context Launch did not open selected game");
        browser->confirm(true);host.hide();settle(750);browser->confirm(false);require(launches==2,"hidden browser retained held press");host.show();host.showLibrary();browser->selectPage(GamepadLibrary::Page::All);
        if(const auto out=qEnvironmentVariable("KEGA_SYSTEM_ICONS_SCREENSHOT");!out.isEmpty())require(host.grab().save(out),"system icons screenshot failed");
        focusToolbar(browser);browser->navigate(MenuNavigation::Right);browser->navigate(MenuNavigation::Confirm);
        if(const auto out=qEnvironmentVariable("KEGA_SYSTEM_FILTER_SCREENSHOT");!out.isEmpty())require(host.grab().save(out),"system filter screenshot failed");
        host.setTheme(GamepadMenu::Theme::Light);
        if(const auto out=qEnvironmentVariable("KEGA_SYSTEM_FILTER_LIGHT_SCREENSHOT");!out.isEmpty())require(host.grab().save(out),"light system filter screenshot failed");
        browser->navigate(MenuNavigation::Back);
        if(const auto out=qEnvironmentVariable("KEGA_SHELF_SCREENSHOTS");!out.isEmpty()){
            QDir().mkpath(out);QStringList paths;for(const auto& e:browser->catalog()->entries())paths.push_back(e.path);
            host.setTheme(GamepadMenu::Theme::Dark);browser->setRecent(paths);browser->selectPage(GamepadLibrary::Page::Recent);
            host.grab().save(out+"/start.png");
            for(int i=0;i<4;++i)browser->navigate(MenuNavigation::Right);
            host.grab().save(out+"/middle.png");
            for(int i=0;i<10;++i)browser->navigate(MenuNavigation::Right);
            host.grab().save(out+"/end.png");
        }
        host.hide();waitUntil([&]{return browser->catalog()->idle();});
    }
    // Each root tab owns its view. Popup navigation reuses the toolbar and
    // preserves the selected game; file pickers always remain lists.
    {
        using Page=GamepadLibrary::Page;using View=GamepadLibrary::View;
        const auto dir=root.filePath("views");QDir().mkpath(dir);
        const auto first=dir+"/First.md",second=dir+"/Second.gg";
        write(first,"view first");write(second,"view second");
        QSettings prefs(dir+"/settings.ini",QSettings::IniFormat);
        prefs.setValue("recent/files",QStringList{first,second});prefs.setValue("library/folders",QStringList{dir});prefs.setValue("files/lastDirectory",dir);
        {
            GameLibrary initial(dir+"/library.json");
            initial.scan({dir});waitUntil([&]{return initial.idle();});
            write(dir+"/AddedLater.sms","unindexed file");
        }
        {
            GamepadMenu host;host.setTheme(GamepadMenu::Theme::Dark);host.configureLibrary(prefs,dir);
            host.resize(1280,720);host.show();host.showLibrary();auto* browser=host.library();
            waitUntil([&]{return browser->catalog()->idle();});settle(250);browser->selectPage(Page::Recent);
            require(browser->view(Page::Recent)==View::Covers&&browser->view(Page::All)==View::List&&browser->view(Page::Favorites)==View::Covers,"wrong default library views");
            QString launched;QObject::connect(browser,&GamepadLibrary::openRequested,[&](const QString& path,int,const QString&,qint64){launched=path;});
            auto choose=[&](View view){
                focusToolbar(browser);browser->navigate(MenuNavigation::Right);browser->navigate(MenuNavigation::Right);
                browser->navigate(MenuNavigation::Confirm);
                if(browser->view(browser->page())!=view)browser->navigate(MenuNavigation::Down);
                browser->navigate(MenuNavigation::Confirm);
                require(browser->view(browser->page())==view,"view popup did not apply choice");
            };
            for(auto page:{Page::Recent,Page::All}){
                browser->selectPage(page);
                const auto before=browser->rows().size();
                require(before==2,"open shortcut affected game count");
                if(const auto out=qEnvironmentVariable("KEGA_EMPTY_SCREENSHOTS");!out.isEmpty())
                    require(host.grab().save(out+(page==Page::Recent?"/filled-recent.png":"/filled-all.png")),"populated screenshot failed");
                const bool covers=browser->view(page)==View::Covers;
                browser->navigate(covers?MenuNavigation::Left:MenuNavigation::Up);
                QKeyEvent star(QEvent::KeyPress,Qt::Key_F,Qt::NoModifier);browser->handleKey(&star);
                require(prefs.value("library/favorites").toStringList().isEmpty(),"shortcut favorited a game");
                browser->navigate(MenuNavigation::Confirm);
                for(int pass=0;pass<2;++pass){
                    require(browser->page()==Page::Files && launched.isEmpty(),"open shortcut launched a game");
                    waitUntil([&]{return !browser->catalog()->browsing();});
                    bool hasFiles=false;
                    for(const auto& row:browser->rows())if(!row.directory)hasFiles=true;
                    require(hasFiles==(page==Page::Recent),"wrong picker from populated library");
                    browser->navigate(MenuNavigation::Back);
                    require(browser->page()==page && browser->rows().size()==before,"picker lost populated library");
                    if(pass==0)browser->navigate(MenuNavigation::Confirm);
                }
                browser->navigate(covers?MenuNavigation::Right:MenuNavigation::Down);
                browser->navigate(MenuNavigation::Confirm);
                require(launched==first,"first game unreachable after shortcut");
                launched.clear();
            }
            browser->selectPage(Page::Recent);
            browser->navigate(MenuNavigation::Right);choose(View::List);browser->activateSelected();
            require(launched==second,"view change lost selected game");
            require(browser->view(Page::All)==View::List&&browser->view(Page::Favorites)==View::Covers,"view choice changed another tab");
            browser->selectPage(Page::All);choose(View::Covers);
            browser->selectPage(Page::Favorites);choose(View::List);
            browser->selectPage(Page::Recent);require(browser->view(Page::Recent)==View::List,"return to tab lost view");
            choose(View::Covers);
            // A favorite badge changes only the card's upper-right area.
            browser->selectPage(Page::Recent);const auto before=browser->grab().toImage();
            QKeyEvent favorite(QEvent::KeyPress,Qt::Key_F,Qt::NoModifier);browser->handleKey(&favorite);
            const auto after=browser->grab().toImage();
            // Open occupies the first visible slot in both layouts.
            const int selected=browser->rows().first().path==second?1:2;
            const qreal scale=std::clamp(std::min(browser->width()/1100.0,browser->height()/720.0),0.62,2.5);
            const int margin=int(28*scale),count=std::max(1,int((browser->width()-56*scale)/(245*scale)));
            const int width=(browser->width()-2*margin)/count;
            const QRect badge(margin+(selected+1)*width-int(55*scale),int(232*scale),int(35*scale),int(35*scale));
            require(before.copy(badge)!=after.copy(badge),"cover favorite badge absent from upper-right");
            choose(View::List);browser->navigate(MenuNavigation::Down);
            const auto listFavorite=browser->grab().toImage();browser->handleKey(&favorite);
            const auto listPlain=browser->grab().toImage();
            const int listWidth=int((browser->width()-3*margin)*.64);
            const QRect star(margin+listWidth-int(41*scale),int((225+selected*54+7)*scale),int(32*scale),int(35*scale));
            require(listFavorite.copy(star)!=listPlain.copy(star),"list favorite star absent from right edge");
            // Closing the chooser with Back returns to View, not Actions.
            focusToolbar(browser);browser->navigate(MenuNavigation::Right);browser->navigate(MenuNavigation::Right);
            browser->navigate(MenuNavigation::Confirm);browser->navigate(MenuNavigation::Back);
            browser->navigate(MenuNavigation::Confirm);browser->navigate(MenuNavigation::Down);browser->navigate(MenuNavigation::Confirm);
            require(browser->view(Page::Recent)==View::Covers,"view popup Back lost toolbar focus");
            choose(View::List);
            require(browser->view(Page::Files)==View::List&&browser->view(Page::Archive)==View::List,"library view leaked into file browser");
            if(const auto out=qEnvironmentVariable("KEGA_VIEWS_SCREENSHOTS");!out.isEmpty()){
                QDir().mkpath(out);browser->handleKey(&favorite);browser->grab().save(out+"/list.png");
                choose(View::Covers);browser->grab().save(out+"/covers.png");
                host.setTheme(GamepadMenu::Theme::Light);browser->grab().save(out+"/covers-light.png");
                browser->navigate(MenuNavigation::Confirm);browser->grab().save(out+"/view-menu.png");browser->navigate(MenuNavigation::Back);choose(View::List);
            }
            host.hide();waitUntil([&]{return browser->catalog()->idle();});
        }
        prefs.sync();QSettings reopened(dir+"/settings.ini",QSettings::IniFormat);
        GamepadMenu restored;restored.configureLibrary(reopened,dir);auto* browser=restored.library();
        require(browser->view(Page::Recent)==View::List&&browser->view(Page::All)==View::Covers&&browser->view(Page::Favorites)==View::List,"independent views not restored after restart");
    }
    // Larger inventory: event-loop heartbeats continue and rows are bounded.
    root.mkpath("many");for(int i=0;i<1200;++i)write(root.filePath(QString("many/Game %1.sms").arg(i)),QByteArray("original fixture ")+QByteArray::number(i));
    int heartbeats=0;QTimer pulse;QObject::connect(&pulse,&QTimer::timeout,[&]{++heartbeats;});pulse.start(1);finished=false;clock.restart();catalog.scan({root.filePath("many")});waitUntil([&]{return finished;});
    require(catalog.entries().size()==1200&&heartbeats>10,"scanner starved GUI event loop");std::printf("Scan 1200 entries: %lld ms, GUI heartbeats: %d\n",clock.elapsed(),heartbeats);pulse.stop();
    finished=false;catalog.scan({root.filePath("many")});catalog.cancelScan();waitUntil([&]{return finished;});require(catalog.entries().size()==1200,"cancel erased prior catalog");
    // Render a 50000-row cached library without constructing per-row widgets.
    QJsonArray rows;for(int i=0;i<50000;++i)rows.push_back(QJsonObject{{"path",QString("/catalog/Game %1 (Japan).md").arg(i,5,10,QLatin1Char('0'))},{"system","Mega Drive"},{"size",32768}});
    const auto big=root.filePath("large");QDir().mkpath(big);write(QDir(big).filePath("library.json"),QJsonDocument(QJsonObject{{"version",1},{"games",rows}}).toJson(QJsonDocument::Compact));
    QSettings bigSettings(QDir(big).filePath("settings.ini"),QSettings::IniFormat);GamepadMenu bigMenu;bigMenu.configureLibrary(bigSettings,big);bigMenu.resize(1280,720);bigMenu.show();bigMenu.showLibrary();bigMenu.library()->selectPage(GamepadLibrary::Page::All);
    clock.restart();waitUntil([&]{return !bigMenu.library()->catalog()->busy();},30000);settle(250);require(bigMenu.library()->rows().size()==50000,"large catalog lost rows");
    std::printf("50000-entry cache ready: %lld ms; child widgets: %lld\n",clock.elapsed(),bigMenu.findChildren<QWidget*>().size());
    QElapsedTimer paint;paint.start();for(int i=0;i<30;++i){bigMenu.library()->navigate(MenuNavigation::Down);bigMenu.grab();}std::printf("Large-list navigation + paint: %.3f ms/step\n",paint.nsecsElapsed()/30000000.0);
    require(bigMenu.findChildren<QWidget*>().size()==1,"large library allocated per-row widgets");
    bigMenu.hide();waitUntil([&]{return bigMenu.library()->catalog()->idle();});
    std::puts("Game library checks passed");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
