#include "ui/GameLibrary.h"
#include "ui/GamepadLibrary.h"
#include "ui/GamepadMenu.h"
#include "ui/GamepadForm.h"
#include "ui/AchievementsDialog.h"
#include <QTableWidget>
#include <QVBoxLayout>
#include <QApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QFormLayout>
#include <QCheckBox>
#include <QLineEdit>
#include <QSpinBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QMenu>
#include <QTimer>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QThread>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <cstdio>
#include <algorithm>
#include <stdexcept>
static void check(bool value,const char* text){if(!value)throw std::runtime_error(text);}
static void wait(const std::function<bool()>& done){QElapsedTimer t;t.start();while(!done()&&t.elapsed()<30000){QApplication::processEvents();QThread::msleep(1);}check(done(),"timeout");}
static void write(const QString& path,const QByteArray& data){QFile f(path);check(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size(),"write fixture");}
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);try{
    if(argc==4&&QByteArray(argv[1])=="--preview-library"){
        const QString root=QString::fromLocal8Bit(argv[2]),packs=QString::fromLocal8Bit(argv[3]);
        QSettings settings(QDir(root).filePath("preview.ini"),QSettings::IniFormat);settings.setValue("library/artworkPacks",QStringList{packs});
        QFile f(QDir(root).filePath("library.json"));check(f.open(QIODevice::ReadOnly),"preview catalog missing");QStringList recent;
        for(const auto& item:QJsonDocument::fromJson(f.readAll()).object()["games"].toArray())recent<<item.toObject()["path"].toString();settings.setValue("recent/files",recent);
        GamepadMenu menu;menu.configureLibrary(settings,root);menu.library()->setMediaRoot(root);menu.resize(1280,800);menu.setTheme(GamepadMenu::Theme::Dark);menu.show();menu.showLibrary();
        wait([&]{return menu.library()->catalog()->idle();});QEventLoop delay;QTimer::singleShot(350,&delay,&QEventLoop::quit);delay.exec();wait([&]{return menu.library()->catalog()->idle();});
        check(menu.grab().save(QDir(root).filePath("shelf.png")),"shelf capture");menu.library()->selectPage(GamepadLibrary::Page::All);wait([&]{return menu.library()->catalog()->idle();});
        check(menu.grab().save(QDir(root).filePath("details.png")),"details capture");QElapsedTimer timer;timer.start();for(int i=0;i<60;++i){menu.library()->navigate(MenuNavigation::Down);menu.grab();}std::printf("Media library navigation + paint: %.3f ms/step\n",timer.nsecsElapsed()/60000000.0);menu.hide();return 0;
    }
    {
        QTemporaryDir data;
        QSettings prefs(data.filePath("settings.ini"),QSettings::IniFormat);
        const auto rom=data.filePath("Preview (USA).md");
        write(rom,"preview fixture");
        prefs.setValue("recent/files",QStringList{rom});
        prefs.setValue("library/views/recent","list");
        GamepadMenu host;host.setTouchInterface();host.configureLibrary(prefs,data.path());
        host.resize(1600,720);host.show();host.showLibrary();
        auto* browser=host.library();browser->selectPage(GamepadLibrary::Page::Recent);
        auto* catalog=browser->catalog();
        wait([&]{return catalog->idle();});
        const auto marker=qRgb(241,9,147);
        for(const auto size:{QSize(320,240),QSize(320,224),QSize(160,144)}){
            QImage snap(size,QImage::Format_RGB32);snap.fill(marker);
            auto media=catalog->media(rom);
            media.snapshot=data.filePath(QString("preview-%1.png").arg(size.height()));
            media.description="A description with room for multiple lines of text below the screenshot.";
            check(snap.save(media.snapshot),"save preview fixture");
            catalog->setMedia(rom,media);
            wait([&]{return catalog->idle();});
            catalog->refreshImages();catalog->requestImages({rom},false);
            wait([&]{return catalog->idle();});
            const auto view=browser->grab().toImage().convertToFormat(QImage::Format_RGB32);
            const int mid=view.width()*4/5;
            int w=0,h=0;
            for(int y=0;y<view.height();++y){
                const auto* row=reinterpret_cast<const QRgb*>(view.constScanLine(y));
                if(row[mid]!=marker)continue;
                if(!h)w=std::count(row,row+view.width(),marker);
                ++h;
            }
            std::printf("Library preview %dx%d -> %dx%d\n",size.width(),size.height(),w,h);
            check(h>=280*view.devicePixelRatio(),"wide screen preview still too small");
            check(qAbs(w-h*double(size.width())/size.height())<=3*view.devicePixelRatio(),"preview aspect distorted");
        }
        host.hide();
    }
    {
        GamepadMenu ui;
        ui.setGameTitle("Desktop");ui.resize(1100,750);
        QAction resume("Resume",&ui),slot("Slot",&ui),console("Console",&ui),exit("Exit",&ui);
        console.setProperty("gamepadOpensPage",true);
        exit.setProperty("gamepadBottom",true);
        ui.addEntry(&resume);ui.addEntry(&slot,0,true);ui.addEntry(&console);
        for(int i=3;i<11;++i)ui.addEntry(new QAction(QString::number(i),&ui));
        ui.addEntry(&exit);
        int steps=0;
        QAction* activated=nullptr;
        QObject::connect(&ui,&GamepadMenu::adjusted,&ui,[&](QAction* a,int n){
            check(a==&slot,"adjusted wrong desktop row");steps+=n;
        });
        QObject::connect(&ui,&GamepadMenu::activated,&ui,[&](QAction* a){activated=a;});
        ui.show();ui.resetSelection();QApplication::processEvents();
        const auto frame=ui.grab().toImage();
        if(const auto path=qEnvironmentVariable("KEGA_DESKTOP_MENU_SCREENSHOT");!path.isEmpty())
            check(frame.save(path),"desktop screenshot failed");
        auto arrow=[&](int y){
            const auto dpr=frame.devicePixelRatio();
            return frame.copy(qRound(472*dpr),qRound(y*dpr),qRound(32*dpr),qRound(32*dpr));
        };
        if(qFuzzyCompare(frame.devicePixelRatio(),1.)){
            check(arrow(231)==arrow(283) && arrow(231)!=arrow(335),"desktop submenu and value arrows differ");
        }
        auto click=[&](int x,int y){ui.touchTap({x,y},{x,y});};
        click(441,247);check(steps==-1,"desktop previous arrow");
        click(489,247);check(!steps,"desktop next arrow");
        click(60,247);check(activated==&slot,"desktop caption did not confirm");
        // Seven full rows and 34 pixels of the eighth fit above the pinned Exit.
        const auto visible=ui.visiblePageActions(nullptr);
        check(visible.size()==9 && visible.at(7)->text()=="7","desktop partial row omitted");
        ui.touchTap({80,555},{80,576});
        check(activated==&slot,"release outside the viewport activated a clipped item");
        click(80,555);check(activated && activated->text()=="7","desktop partial row click");
        for(int i=0;i<3;++i)ui.navigate(MenuNavigation::Down);
        check(ui.selectedAction()->text()=="10","desktop page did not reach last item");
        check(ui.visiblePageActions(nullptr).first()->text()=="3","desktop last page gap");
        click(80,181);check(activated->text()=="3","desktop top partial row click");
        activated=nullptr;click(80,576);check(!activated,"row escaped scroll clip");
        click(80,607);check(activated==&exit,"pinned Exit was clipped");
        ui.hide();
    }
    {
        GamepadMenu ui;
        ui.setTouchInterface();ui.setGameTitle("Mobile");ui.resize(1100,720);
        QAction volume("Volume", &ui),slot("Slot",&ui);
        ui.addEntry(&volume,0,true);ui.addEntry(&slot,0,true);
        ui.setTouchRange(&volume,80,0,100,1);
        int level=80,activations=0,steps=0;
        QObject::connect(&ui,&GamepadMenu::touchValueChanged,&ui,[&](QAction* a,double v){
            check(a==&volume,"slider affected another action");level=qRound(v);
            ui.setTouchRange(a,v,0,100,1);
        });
        QObject::connect(&ui,&GamepadMenu::adjusted,&ui,[&](QAction*,int n){steps+=n;});
        QObject::connect(&ui,&GamepadMenu::activated,&ui,[&](QAction*){++activations;});
        ui.show();ui.resetSelection();QApplication::processEvents();ui.grab();
        check(!ui.showControlHints(),"mobile keyboard prompts");
        ui.setDeviceHints("Pad","A","B","LB / RB");ui.useGamepad();
        check(ui.showControlHints(),"missing gamepad hints");
        ui.usePointer();check(!ui.showControlHints(),"touch did not clear pad hints");
        ui.touchTap({270,192},{270,192});
        check(level==50 && !activations,"tap middle of slider");
        check(ui.touchAdjust({270,192},-10) && level==0,"drag to minimum");
        check(ui.touchAdjust({270,192},880) && level==100,"drag to maximum");
        check(!ui.touchAdjust({270,245},150),"selector interpreted as a slider");
        ui.touchTap({40,245},{40,245});check(!steps && activations==1,"left-aligned selector caption");
        ui.touchTap({435,245},{435,245});check(steps==-1,"previous control beside next");
        ui.touchTap({493,245},{493,245});check(steps==0,"large next control");
        ui.touchTap({270,245},{270,245});check(activations==2,"center action");
        volume.setEnabled(false);ui.touchTap({270,192},{270,192});
        check(level==100,"disabled slider changed");
    }
    {
        GamepadMenu touch;
        touch.setGameTitle("Touch fixture");
        touch.resize(960,400);
        for(int i=0;i<30;++i)touch.addEntry(new QAction(QString::number(i),&touch));
        touch.show();touch.resetSelection();QApplication::processEvents();
        auto* initial=touch.selectedAction();
        QAction* activated=nullptr;
        int resumes=0;
        QObject::connect(&touch,&GamepadMenu::activated,&touch,[&](QAction* a){activated=a;});
        QObject::connect(&touch,&GamepadMenu::backRequested,&touch,[&]{++resumes;});
        check(initial && touch.touchScroll({90,180},100),"touch scroll did not move");
        touch.grab();
        check(!activated && initial==touch.selectedAction(),"drag selected an item");
        touch.touchTap({90,166},{90,166});
        check(activated && activated!=initial,"tap on scrolled menu row");
        touch.touchTap({880,160},{880,160});
        check(resumes==1,"tap outside the menu");
        touch.setTouchInterface();touch.resetSelection();
        touch.grab();
        touch.touchTap({90,340},{90,340});
        check(activated && activated->text()=="4","partial row at rest not tappable");
        touch.resetSelection();
        check(touch.touchScroll({90,180},40),"fractional touch scroll did not move");
        touch.grab();
        touch.touchTap({90,340},{90,340});
        check(activated && activated->text()=="5","second partial row not tappable");
        check(touch.touchScroll({90,180},5000),"scroll to bottom failed");
        touch.touchTap({90,340},{90,340});
        check(activated && activated->text()=="29","last row not flush with viewport");
    }
    QTemporaryDir tmp;QDir dir(tmp.path());dir.mkpath("packs/Sega - Mega Drive - Genesis/Named_Boxarts");dir.mkpath("games");
    {
        QTemporaryDir root;
        QSettings prefs(root.filePath("touch.ini"),QSettings::IniFormat);
        QStringList files;
        for(int i=0;i<24;i++) {
            files<<root.filePath(QString("touch-%1.md").arg(i));
            write(files.last(),"fixture"+QByteArray::number(i));
        }
        prefs.setValue("recent/files",files);prefs.setValue("library/favorites",files);
        GamepadMenu shelf;
        shelf.configureLibrary(prefs,root.path());shelf.resize(1100,720);
        shelf.show();shelf.showLibrary();
        auto* browser=shelf.library();
        QString opened;
        QObject::connect(browser,&GamepadLibrary::openRequested,&shelf,[&](const QString& name){opened=name;});
        for(auto page:{GamepadLibrary::Page::Recent,GamepadLibrary::Page::Favorites}){
            browser->selectPage(page);shelf.grab();
            check(browser->touchShelf({70,255}) && !browser->touchShelf({70,60}),"cover gesture bounds");
            browser->beginTouch({70,255});
            check(browser->touchScroll(266),"touch cover drag");
            shelf.grab();browser->tapTouch({70,255});
            check(opened.isEmpty(),"cover drag launched a game");
            // The first swipe moves past Open on Recent and the first game on Favorites.
            const auto next=browser->rows().at(page==GamepadLibrary::Page::Recent?0:1).path;
            browser->beginTouch({70,255});browser->tapTouch({70,255});
            check(opened==next,"cover hit test after drag");
            opened.clear();
        }
        shelf.setTouchInterface();
        for(const auto size:{QSize(640,360),QSize(892,411),QSize(960,432)}){
            shelf.resize(size);
            for(auto page:{GamepadLibrary::Page::Recent,GamepadLibrary::Page::Favorites}){
                browser->selectPage(page);
                const auto screen=shelf.grab().toImage();
                check(browser->touchShelf({70,size.height()/2}),"phone shelf lost cover row");
                check(!browser->touchShelf({70,size.height()-20}),"phone filename overlaps cover row");
                const qreal scale=std::min({0.8,size.height()/510.0,size.width()/1020.0});
                // Toolbar widths vary with the platform font. Locate the right
                // border of the last rendered button and click just inside it.
                const int y=int(102*scale);
                const int line=qRound(y*screen.devicePixelRatio());
                int x=screen.width()-1;
                const auto background=screen.pixel(x,line);
                while(x>0 && screen.pixel(x,line)==background)--x;
                const QPoint folders(qRound(x/screen.devicePixelRatio())-12,y);
                check(folders.x()>size.width()/2,"phone toolbar missing");
                browser->beginTouch(folders);browser->tapTouch(folders);
                check(browser->page()==GamepadLibrary::Page::Folders,"last phone toolbar button is not Folders");
                browser->navigate(MenuNavigation::Back);
                check(browser->page()==page,"phone folder back lost tab");
            }
        }
        prefs.setValue("library/views/favorites","list");
        prefs.setValue("library/views/recent","list");
        prefs.setValue("recent/files",files.mid(0,4));
        GamepadMenu list;
        list.configureLibrary(prefs,root.path());list.resize(1100,720);
        list.show();list.showLibrary();browser=list.library();
        browser->selectPage(GamepadLibrary::Page::Favorites);
        QObject::connect(browser,&GamepadLibrary::openRequested,&list,[&](const QString& name){opened=name;});
        // At 1100x720 there are seven 54px rows, with hints centered over
        // the list column. Check the rendered hints, not just scroll offsets.
        auto hints=[&](bool up,bool down){
            const auto view=browser->grab().toImage();
            const auto ratio=view.devicePixelRatio();
            auto ink=[&](int y){
                for(int j=y-4;j<=y+4;j++)for(int x=345;x<=359;x++)
                    if(view.pixel(qRound(x*ratio),qRound(j*ratio))!=view.pixel(qRound(330*ratio),qRound(j*ratio)))return true;
                return false;
            };
            check(ink(218)==up && ink(609)==down,"wrong vertical scroll hints");
        };
        hints(false,true);
        for(int i=0;i<7;++i)browser->navigate(MenuNavigation::Down);
        hints(true,true);
        for(int i=0;i<7;++i)browser->navigate(MenuNavigation::Up);
        hints(false,true);
        browser->selectPage(GamepadLibrary::Page::Recent);
        check(browser->rows().size()==4,"short recent list fixture");
        hints(false,false);
        browser->selectPage(GamepadLibrary::Page::Favorites);
        check(!browser->touchShelf({70,255}) && browser->touchScroll(1),"favorites first pixel");
        hints(true,true);
        check(browser->touchScroll(100000),"scroll to last row");
        hints(true,false);
        list.setTheme(GamepadMenu::Theme::Light);
        check(browser->touchScroll(-100000),"scroll to first row");
        hints(false,true);
        check(browser->touchScroll(120),"favorites list drag");
        hints(true,true);
        const auto next=browser->rows().at(2).path;
        browser->beginTouch({70,240});browser->tapTouch({70,240});
        check(opened==next,"list hit test after fractional drag");
    }
    const auto rom=dir.filePath("games/Fixture (Europe).md");write(rom,"original fixture");
    QImage cover(160,220,QImage::Format_RGB32);cover.fill(Qt::red);cover.save(dir.filePath("packs/Sega - Mega Drive - Genesis/Named_Boxarts/Fixture (Europe).png"));
    QImage snap(320,224,QImage::Format_RGB32);snap.fill(Qt::blue);snap.save(dir.filePath("games/snap.png"));
    // Leftover legacy lists in a pack must not import path-based metadata.
    write(dir.filePath("packs/gamelist.xml"),"<gameList><game><path>../games/Fixture (Europe).md</path><name>Legacy title</name></game></gameList>");
    GameLibrary catalog(dir.filePath("library.json"));bool mediaError=false;
    QObject::connect(&catalog,&GameLibrary::scanFinished,[&](bool,const QString& error){mediaError|=!error.isEmpty();});
    catalog.configureMedia({dir.filePath("packs")});wait([&]{return catalog.idle();});
    check(catalog.media(rom).name.isEmpty()&&!mediaError,"legacy gamelist was imported");
    catalog.requestImages({rom},true);wait([&]{return catalog.idle();});check(catalog.image(rom)&&catalog.image(rom)->pixelColor(0,0)==Qt::red,"pack cover precedence");
    const auto other=dir.filePath("games/Fixture (USA).md");write(other,"other");catalog.requestImages({other},true);wait([&]{return catalog.idle();});check(catalog.image(other)->isNull(),"region incorrectly matched");
    auto metadata=catalog.media(rom);metadata.description="Manual description";metadata.cover=dir.filePath("games/snap.png");catalog.setMedia(rom,metadata);wait([&]{return catalog.idle();});
    GameLibrary again(dir.filePath("library.json"));again.configureMedia({dir.filePath("packs")});wait([&]{return again.idle();});again.requestImages({rom},true);wait([&]{return again.idle();});check(again.media(rom).description=="Manual description","override persistence");
    again.requestImages({rom},true);wait([&]{return again.idle();});check(again.image(rom)->pixelColor(0,0)==Qt::blue,"manual cover precedence");
    const auto state=dir.filePath("fixture.krs");write(state,"state bytes");QFileInfo info(state);catalog.savePreview(state,snap,4.0/3.0,info.lastModified().toMSecsSinceEpoch(),info.size());wait([&]{return catalog.idle();});
    catalog.requestImages({state});wait([&]{return catalog.idle();});check(catalog.image(state)&&!catalog.image(state)->isNull(),"state thumbnail unavailable");
    write(state,"replacement state bytes");again.requestImages({state});wait([&]{return again.idle();});check(again.image(state)&&again.image(state)->isNull(),"stale thumbnail shown");
    QSettings settings(dir.filePath("settings.ini"),QSettings::IniFormat);GamepadMenu menu;menu.configureLibrary(settings,tmp.path());menu.resize(1280,720);menu.show();
    menu.setDeviceHints("Xbox", "A", "B", "LB / RB");
    check(menu.confirmLabel()=="A"&&menu.sectionLabel()=="LB / RB","Xbox hints");
    QKeyEvent keyboardInput(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);
    menu.handleKey(&keyboardInput);
    check(menu.confirmLabel()=="Enter"&&menu.backLabel()=="Esc"&&menu.sectionLabel()=="Tab","keyboard hints after controller");
    menu.useGamepad();check(menu.confirmLabel()=="A","controller hints after keyboard");
    menu.setDeviceHints("PlayStation","Cross","Circle","L1 / R1");
    check(menu.sectionLabel()=="L1 / R1"&&menu.backLabel()=="Circle","PlayStation hints");
    menu.setDeviceHints("Switch","B","A","L / R");
    check(menu.sectionLabel()=="L / R"&&menu.confirmLabel()=="B","Switch hints");
    menu.setDeviceHints({}, {}, {});check(menu.sectionLabel()=="Tab","disconnect restores keyboard hints");
    QObject::connect(&menu,&GamepadMenu::activated,&menu,[](QAction* a){a->trigger();});
    // Real scoped picker uses the same keyboard, preserves cancellation vs empty input.
    QTimer::singleShot(50,&menu,[&]{QKeyEvent key(QEvent::KeyPress,Qt::Key_A,Qt::NoModifier,"a");menu.filePicker()->handleKey(&key);QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);menu.filePicker()->handleKey(&enter);});
    check(menu.inputDialog("Name","",3)=="a","text picker input");
    QTimer::singleShot(50,&menu,[&]{menu.navigate(MenuNavigation::Back);});check(menu.inputDialog("Cancel","initial",3).isNull(),"cancel changed text");
    QTimer::singleShot(100,&menu,[&]{menu.navigate(MenuNavigation::Up);menu.navigate(MenuNavigation::Right);menu.navigate(MenuNavigation::Confirm);});
    // The following tests trigger the picker signal, leaving traversal covered by game_library_tests.
    QTimer::singleShot(200,&menu,[&]{emit menu.filePicker()->fileSelected(dir.filePath("output.krm"));});
    check(menu.inputDialog("Save",dir.filePath("output.krm"),1,{"krm"})==dir.filePath("output.krm"),"output selection");
    for(int iteration=0;iteration<30;++iteration){
        QDialog dialog;dialog.setWindowTitle("Settings");QFormLayout form(&dialog);QCheckBox enabled("Enabled");enabled.setObjectName("enabled");QLineEdit text; text.setObjectName("name");QSpinBox number;number.setValue(5);QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        form.addRow(&enabled,new QSpinBox(&dialog));form.addRow("Name",&text);form.addRow("Number",&number);form.addRow(&buttons);
        QObject::connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);QObject::connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        QTimer::singleShot(0,&menu,[&]{auto* root=menu.activePage();check(root,"form root missing");root->findChild<QAction*>("enabled")->trigger();check(enabled.isChecked(),"backing checkbox not changed");buttons.button(QDialogButtonBox::Ok)->click();});
        check(GamepadForm::exec(menu,dialog)==QDialog::Accepted,"accept result lost on page close");check(!menu.activePage(),"form page retained");
    }
    {
        QDialog dialog;QVBoxLayout layout(&dialog);QTableWidget table(4096,3);table.setObjectName("cheatsTable");layout.addWidget(&table);
        auto* enabled=new QTableWidgetItem;enabled->setFlags(Qt::ItemIsEnabled|Qt::ItemIsUserCheckable);enabled->setCheckState(Qt::Unchecked);table.setItem(0,0,enabled);
        table.setItem(0,1,new QTableWidgetItem("FF0000:0009"));table.setItem(0,2,new QTableWidgetItem("Nine lives"));
        for(int i=1;i<4096;++i){auto* on=new QTableWidgetItem;on->setFlags(Qt::ItemIsEnabled|Qt::ItemIsUserCheckable);on->setCheckState(Qt::Unchecked);table.setItem(i,0,on);table.setItem(i,1,new QTableWidgetItem("FF0000:0009"));table.setItem(i,2,new QTableWidgetItem(QString("Cheat %1").arg(i)));}
        QElapsedTimer opened;opened.start();
        QTimer::singleShot(0,&menu,[&]{
            auto* root=menu.activePage();check(root&&root->property("gamepadRichList").toBool(),"cheats not a direct list");
            check(root->actions().size()==4096&&root->findChildren<QMenu*>().size()==1,"list allocated per-row editors or lost entries");
            std::printf("4096 cheat rows ready: %lld ms; shared editor count: %lld\n",opened.elapsed(),root->findChildren<QMenu*>().size());
            QElapsedTimer paint;paint.start();for(int i=0;i<30;++i){menu.navigate(MenuNavigation::Down);menu.grab();}std::printf("4096-row navigation + paint: %.3f ms/step\n",paint.nsecsElapsed()/30000000.0);for(int i=0;i<30;++i)menu.navigate(MenuNavigation::Up);
            auto* row=root->actions().first();check(row->text()=="Nine lives"&&!row->isChecked(),"cheat name/state missing");
            menu.navigate(MenuNavigation::Confirm);check(menu.activePage()==root&&enabled->checkState()==Qt::Checked,"confirm did not toggle directly");
            menu.navigate(MenuNavigation::Right);check(menu.activePage()!=root,"right did not open cheat editing");
            dialog.reject();
        });
        GamepadForm::exec(menu,dialog);
    }
    {
        QMenu live;auto* action=live.addAction("Open…");auto* sibling=live.addAction("Background status");int activations=0;
        QObject::connect(action,&QAction::triggered,&live,[&]{++activations;});
        menu.openPage(&live);menu.setConfirmPressed(true);sibling->setText("Background ready");menu.setConfirmPressed(false);
        check(activations==1,"background QAction update ate confirmation");
        menu.setConfirmPressed(true);action->setEnabled(false);menu.setConfirmPressed(false);
        check(activations==1,"disabled action activated after refresh");
        action->setEnabled(true);menu.setConfirmPressed(true);auto* replacement=new QAction("Replacement",&live);live.insertAction(action,replacement);menu.setConfirmPressed(false);
        check(activations==1,"list change activated a moved or replacement action");menu.dismissPage(&live);
    }
    {
        QMenu parent;auto* child=parent.addMenu("Nested...");
        check(GamepadMenu::hasSubmenu(child->menuAction())&&GamepadMenu::actionCaption(child->menuAction())=="Nested","submenu retained ellipsis");
        QAction callback("Player");callback.setProperty("gamepadOpensPage",true);
        check(GamepadMenu::hasSubmenu(&callback)&&GamepadMenu::actionCaption(&callback)=="Player","callback submenu lacks arrow or adds ellipsis");
        QAction dialogAction("Open");dialogAction.setProperty("gamepadOpensDialog",true);
        check(!GamepadMenu::hasSubmenu(&dialogAction)&&GamepadMenu::actionCaption(&dialogAction)==QStringLiteral("Open…"),"dialog marker missing");
        QAction ordinary("Resume");check(GamepadMenu::actionCaption(&ordinary)=="Resume"&&!GamepadMenu::hasSubmenu(&ordinary),"ordinary action marked as navigation");
    }
    {
        AchievementsDialog dialog;AchievementsState state;state.gameId=1;
        AchievementEntry entry;entry.id=7;entry.title="First steps";entry.description="Reach the first checkpoint";entry.points=5;entry.badgeUrl="fixture://badge";entry.softcoreUnlocked=true;for(int i=0;i<120;++i){auto e=entry;e.id+=i;e.title+=QString::number(i);e.points+=i;e.badgeUrl+=QString::number(i);state.entries.push_back(e);}dialog.setState(state);
        int requested=0;QObject::connect(&dialog,&AchievementsDialog::badgeRequested,&menu,[&](const QString& url){++requested;QTimer::singleShot(15,&dialog,[&,url]{dialog.setBadge(url,snap);});});
        QTimer::singleShot(220,&menu,[&]{
            auto* root=menu.activePage();auto* row=root->actions().value(1);
            check(row->text()==entry.title+"0"&&!row->icon().isNull(),"achievement title/badge missing");
            check(row->property("gamepadSubtitle").toString().contains("5"),"achievement status summary missing");
            check(row->menu(),"achievement detail page missing");
            menu.navigate(MenuNavigation::Down);menu.navigate(MenuNavigation::Confirm);
            auto* detail=menu.activePage();check(detail&&detail!=root,"achievement details did not open");
            for(auto* field:detail->actions())check(!field->menu()&&field->property("gamepadInformation").toBool(),"achievement information opens redundant nested page");
            menu.navigate(MenuNavigation::Right);menu.navigate(MenuNavigation::Confirm);
            check(menu.activePage()==detail,"information field opened another page");
            menu.navigate(MenuNavigation::Back);check(menu.activePage()==root,"details Back did not return to achievements");
            check(requested>0&&requested<12,"badge loading exceeded visible rows");
            int count=0;for(auto* a:root->actions()){if(a->property("gamepadModelIndex").isValid())++count;check(a->text()!=QStringLiteral("Следующие")&&a->text()!=QStringLiteral("Предыдущие"),"pagination still present");}check(count==120,"continuous list lost rows");
            if(const auto dir=qEnvironmentVariable("KEGA_WORKFLOW_SCREENSHOTS");!dir.isEmpty()){QDir().mkpath(dir);check(menu.grab().save(QDir(dir).filePath("achievements.png")),"achievement screenshot");}
            for(int i=0;i<24;++i)menu.navigate(MenuNavigation::Down);
            auto visibleBadgesReady=[&]{int rows=0;for(auto* a:menu.visiblePageActions(root))if(a->property("gamepadModelIndex").isValid()){++rows;if(a->icon().isNull())return false;}return rows>0;};
            wait(visibleBadgesReady);
            check(requested<24,"scrolling requested offscreen achievement badges");
            for(int i=0;i<12;++i){QWheelEvent wheel(QPointF(menu.width()/2,menu.height()/2),QPointF(),QPoint(),QPoint(0,-120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(&menu,&wheel);}
            wait(visibleBadgesReady);
            menu.resize(1280,1080);QApplication::processEvents();wait(visibleBadgesReady);menu.resize(1280,800);

            auto* sorting=root->actions().first()->menu();check(sorting,"achievement sorting unavailable");menu.openPage(sorting);
            for(auto* a:sorting->actions())if(a->property("gamepadSortColumn").toInt()==2&&a->property("gamepadSortOrder").toInt()==int(Qt::DescendingOrder)){a->trigger();break;}
            QTimer::singleShot(40,&menu,[&]{check(menu.activePage()->actions().value(1)->text()==entry.title+"119","achievement sort differs from desktop model");
                wait([&]{for(auto* a:menu.visiblePageActions(menu.activePage()))if(a->property("gamepadModelIndex").isValid()&&a->icon().isNull())return false;return true;});
                const int settled=requested;QEventLoop idle;QTimer::singleShot(80,&idle,&QEventLoop::quit);idle.exec();check(requested==settled,"idle list repeatedly requested badges");dialog.reject();});
        });
        GamepadForm::exec(menu,dialog);
    }
    menu.hide();wait([&]{return menu.filePicker()->catalog()->idle();});
    std::puts("Gamepad workflow checks passed: media, exact matching, overrides, preview freshness, file/text picker, shared settings, 30 teardown cycles.");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
