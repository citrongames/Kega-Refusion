#include "ui/LibraryMediaCatalog.h"
#include "ui/RegionFlags.h"
#include "ui/PacksSettingsPage.h"
#include "ui/PackSettings.h"
#include "i18n/Localization.h"
#include <QTreeWidget>
#include "ui/GamepadMenu.h"
#include <QMenu>
#include <QPushButton>
#include <QSettings>
#include <QApplication>
#include <QTemporaryDir>
#include <QFile>
#include <QDir>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QThread>
#include <QTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>
#include <stdexcept>
static void check(bool v,const char* s){if(!v)throw std::runtime_error(s);}
static void write(const QString& p,const QByteArray& b){QDir().mkpath(QFileInfo(p).absolutePath());QFile f(p);check(f.open(QIODevice::WriteOnly)&&f.write(b)==b.size(),"write");}
static void wait(GameLibrary& c){QElapsedTimer t;t.start();while(!c.idle()&&t.elapsed()<20000){QApplication::processEvents();QThread::msleep(1);}check(c.idle(),"timeout");}
static QByteArray zipFixture(){
    const QByteArray name="inside.md",data=QByteArray(512,'a');QByteArray b;
    auto u16=[&](quint16 v){b+=char(v);b+=char(v>>8);};auto u32=[&](quint32 v){for(int i=0;i<4;++i)b+=char(v>>(8*i));};
    u32(0x04034b50);u16(20);u16(0);u16(0);u16(0);u16(0);u32(0xf9517051);u32(data.size());u32(data.size());u16(name.size());u16(0);b+=name;b+=data;
    const auto offset=b.size();u32(0x02014b50);u16(20);u16(20);u16(0);u16(0);u16(0);u16(0);u32(0xf9517051);u32(data.size());u32(data.size());u16(name.size());u16(0);u16(0);u16(0);u16(0);u32(0);u32(0);b+=name;
    const auto length=b.size()-offset;u32(0x06054b50);u16(0);u16(0);u16(1);u16(1);u32(length);u32(offset);u16(0);return b;
}
int main(int argc,char** argv){QApplication app(argc,argv);try{
    std::atomic_bool cancel{false};QString error;
    if(argc==2&&QByteArray(argv[1])=="--bundled"){
        QTemporaryDir tmp;const auto empty=tmp.filePath("empty");
        QDir().mkpath(empty);
        const auto cache=tmp.filePath("hashes");
        auto db=LibraryMediaCatalog::load({empty},cache,"en",cancel,error);
        QSet<QString> systems;
        for(const auto& src:db->sources())if(src.kind==GameLibrary::MediaSource::Identification){
            check(src.enabled&&src.records>0&&src.error.isEmpty(),"unreadable bundled DAT");
            systems.insert(src.system);
        }
        check(systems==QSet<QString>{"32X","Game Gear","Master System","Mega Drive","Sega CD","Sega Pico","SG-1000"},"bundled system inventory");
        const LibraryMediaCatalog::Fingerprint md{"7e0de7011a60a1462dc48594f3caa956ff942281",{},524288,{}};
        const LibraryMediaCatalog::Fingerprint cd{"fecabc877f98ffa76ff88c322d1d8c18f86f19c9",{},78657936,{}};
        check(db->lookup(md,"Mega Drive").region=="Japan"&&db->lookup(cd,"Sega CD").region=="USA","default metadata");
        check(db->allowFilenameFallback(),"legacy local covers lost");
        const auto custom=tmp.filePath("custom");
        write(custom+"/local.dat","clrmamepro (\nname \"Sega - Mega Drive - Genesis\"\n)\ngame (\nname \"Local\"\nregion \"USA\"\nrom ( name \"cart\" size 524288 sha1 "+md.sha1.toLatin1()+" )\n)\n");
        db=LibraryMediaCatalog::load({custom},cache,"en",cancel,error);
        check(db->lookup(md,"Mega Drive").name=="Local"&&db->lookup(cd,"Sega CD").region=="USA","local override priority");
        QSettings prefs(tmp.filePath("settings.ini"),QSettings::IniFormat);
        GameLibrary library(tmp.filePath("library.json"));
        PacksSettingsPage page(library,prefs,empty,{},{});wait(library);
        auto* tree=page.findChild<QTreeWidget*>("installedPacks");
        auto* group=tree->topLevelItem(1);
        check(group&&group->childCount()==7,"missing bundled DAT group");
        GamepadMenu ui;ui.setSoundsEnabled(false);QMenu menu;page.bindGamepad(menu,ui);
        auto* builtins=menu.findChild<QMenu*>("extraPack");
        check(builtins,"bundled database submenu");ui.openPage(&menu);ui.openPage(builtins);
        check(builtins->actions().size()==8,"gamepad database controls");
        builtins->actions().first()->trigger();wait(library);prefs.sync();
        QSettings reopened(prefs.fileName(),QSettings::IniFormat);
        const auto disabled=PackSettings::disabled(reopened,custom);
        check(disabled.size()==7,"disabled DATs lost on restart or media root change");
        db=LibraryMediaCatalog::load({empty},cache,"en",cancel,error,disabled);
        check(db->lookup(md,"Mega Drive").name.isEmpty()&&db->lookup(cd,"Sega CD").name.isEmpty(),"disabled DAT resolved");
        tree->setCurrentItem(tree->topLevelItem(1)->child(0));
        page.findChild<QPushButton*>("disconnectPack")->click();wait(library);
        check(PackSettings::disabled(prefs,empty).size()==6,"single DAT enable failed");
        std::puts("Seven bundled DATs, overrides and toggles passed");
        return 0;
    }
    if(argc==5&&QByteArray(argv[1])=="--packs-page"){
        QTemporaryDir tmp;QSettings settings(tmp.filePath("settings.ini"),QSettings::IniFormat);settings.setValue("ui/language",qEnvironmentVariable("KEGA_PACKS_LANGUAGE","en"));settings.sync();
        Localization::initialize(QString::fromLocal8Bit(argv[4]),tmp.path());
        GameLibrary catalog(tmp.filePath("library.json"));const QString root=QString::fromLocal8Bit(argv[2]);
        PacksSettingsPage page(catalog,settings,root,QDir(root).filePath("../pico-pages"),QDir(root).filePath("../pico-zones"));page.resize(850,640);page.show();
        auto* refresh=page.findChild<QPushButton*>("checkPacks");QElapsedTimer timer;timer.start();
        while(!refresh->isEnabled()&&timer.elapsed()<120000){QApplication::processEvents();QThread::msleep(1);}check(refresh->isEnabled(),"real pack page timeout");
        auto* tree=page.findChild<QTreeWidget*>("installedPacks");check(tree->topLevelItem(0)->childCount()>0,"real pack inventory empty");
        page.grab().save(QString::fromLocal8Bit(argv[3]));
        for(const auto& source:catalog.mediaSources())std::printf("%d %s: %d entries, %d images; %s\n",int(source.kind),qPrintable(source.system),source.records,source.images,qPrintable(source.error));
        // Reopening the settings page must reuse the already loaded media database.
        PacksSettingsPage second(catalog,settings,root,QDir(root).filePath("../pico-pages"),QDir(root).filePath("../pico-zones"));check(!catalog.mediaLoading(),"opening settings reimported media");
        std::printf("Pack settings ready: %lld ms\n",timer.elapsed());return 0;
    }
    if(argc==4&&QByteArray(argv[1])=="--prepare"){
        QElapsedTimer timer;timer.start();auto db=LibraryMediaCatalog::load({QString::fromLocal8Bit(argv[2])},QString::fromLocal8Bit(argv[3]),"en",cancel,error);
        std::printf("First import: %lld ms; error: %s\n",timer.elapsed(),qPrintable(error));db.reset();timer.restart();
        db=LibraryMediaCatalog::load({QString::fromLocal8Bit(argv[2])},QString::fromLocal8Bit(argv[3]),"en",cancel,error);
        std::printf("Cached import: %lld ms; error: %s\n",timer.elapsed(),qPrintable(error));return error.isEmpty()?0:1;
    }
    if(argc>=4&&QByteArray(argv[1])=="--responsive"){
        QTemporaryDir tmp;GameLibrary catalog(tmp.filePath("library.json"));QElapsedTimer elapsed;elapsed.start();qint64 last=0,maxGap=0;int ticks=0;
        QTimer ticker;QObject::connect(&ticker,&QTimer::timeout,[&]{auto now=elapsed.elapsed();maxGap=qMax(maxGap,now-last);last=now;++ticks;});ticker.start(8);
        catalog.configureMedia({QString::fromLocal8Bit(argv[2])});wait(catalog);
        QStringList paths;for(int i=3;i<argc;++i)paths<<QString::fromLocal8Bit(argv[i]);catalog.requestImages(paths,true);wait(catalog);
        std::printf("Background import + hashing/images: %lld ms; GUI ticks: %d; maximum dispatch gap: %lld ms\n",elapsed.elapsed(),ticks,maxGap);return 0;
    }
    if(argc>=4&&QByteArray(argv[1])=="--real"){
        QTemporaryDir tmp;QElapsedTimer timer;timer.start();auto db=LibraryMediaCatalog::load({QString::fromLocal8Bit(argv[2])},tmp.filePath("hashes"),"en",cancel,error);
        std::printf("Import: %lld ms; error: %s\n",timer.elapsed(),qPrintable(error));
        for(int i=3;i<argc;++i){const auto path=QString::fromLocal8Bit(argv[i]);timer.restart();auto result=db->resolve(path,GameLibrary::systemFor(path),cancel);
            QJsonObject data{{"path",path},{"id",result.contentId},{"name",result.media.name},{"cover",result.media.cover},{"snapshot",result.media.snapshot},{"description",result.media.description.left(120)},{"milliseconds",double(timer.elapsed())}};
            std::puts(QJsonDocument(data).toJson(QJsonDocument::Compact).constData());timer.restart();db->resolve(path,GameLibrary::systemFor(path),cancel);std::printf("Cached: %lld us\n",timer.nsecsElapsed()/1000);
        }return 0;
    }
    QTemporaryDir tmp;const auto pack=tmp.filePath("pack"),art=pack+"/docs/Genesis/Artwork/",snap=pack+"/docs/Genesis/Screenshots/";
    const QByteArray rom="123456789";const auto sha=QCryptographicHash::hash(rom,QCryptographicHash::Sha1).toHex();
    const QByteArray info="#key\tname\tyear\tgenre\tdeveloper\tplayers\nCatalog Game (USA)\tCatalog Game\t1994\tAction\tStudio\t2\n";
    for(const auto& folder:{art,snap}){
        write(folder+"gameinfo.tsv",info);write(folder+"index.tsv","#name\tcrc\tsize\tkey\nCatalog Game (USA)\tcbf43926\t9\tCatalog Game (USA)\nArchive Game\tf9517051\t512\tCatalog Game (USA)\n");
        write(folder+"synopsis_en.tsv","Catalog Game (USA)\tGood &quot;local&quot; description\n");
    }
    QImage cover(720,1000,QImage::Format_RGB32);cover.fill(Qt::red);check(cover.save(art+"Catalog Game (USA).jpg"),"cover");
    QImage image(320,224,QImage::Format_RGB32);image.fill(Qt::blue);check(image.save(snap+"Catalog Game (USA).png"),"snap");
    const auto original=tmp.filePath("not the game name.md"),renamed=tmp.filePath("moved/anything.md");write(original,rom);write(renamed,rom);
    auto db=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error);check(error.isEmpty(),"import");
    auto a=db->resolve(original,"Mega Drive",cancel),b=db->resolve(renamed,"Mega Drive",cancel);
    check(a.contentId==b.contentId&&!a.contentId.isEmpty(),"content identity changes after move");
    check(a.media.name=="Catalog Game"&&b.media.cover==a.media.cover&&!a.media.cover.isEmpty()&&!a.media.snapshot.isEmpty(),"hash artwork");
    write(tmp.filePath("archive.zip"),zipFixture());
    check(db->resolve(tmp.filePath("archive.zip"),"ZIP / 7z",cancel).media.cover==a.media.cover,"archive content + member platform");
    check(db->resolve(tmp.filePath("archive.zip"),"ZIP / 7z",cancel).media.cover==a.media.cover,"cached archive platform");
    check(a.media.description=="Good \"local\" description","entities in description");
    check(db->resolve(original,"Game Gear",cancel).media.name.isEmpty(),"cross-system CRC match");
    write(renamed,"987654321");check(db->resolve(renamed,"Mega Drive",cancel).media.cover.isEmpty(),"stale cache / same-name different ROM");
    write(pack+"/signatures/Sega.dat","clrmamepro (\nname \"Sega - Mega Drive - Genesis\"\n)\ngame (\nname \"Catalog Game (USA)\"\nregion \"USA\"\nrom ( name \"irrelevant.md\" size 9 sha1 "+sha+" )\n)\n");
    write(pack+"/Metadata.xml","<LaunchBox><Game><Name>Catalog Game</Name><Platform>Sega Genesis</Platform><DatabaseID>1</DatabaseID><Overview>   </Overview></Game></LaunchBox>");
    db=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error);
    check(db->resolve(original,"Mega Drive",cancel).media.description=="Good \"local\" description","empty LaunchBox overview erased pack description");
    write(pack+"/Metadata.xml","<LaunchBox><Game><Name>Catalog Game</Name><Platform>Sega Genesis</Platform><DatabaseID>1</DatabaseID><Overview>More detailed LaunchBox description</Overview><Publisher>Publisher</Publisher></Game></LaunchBox>");
    db=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error);a=db->resolve(original,"Mega Drive",cancel);
    check(a.media.description=="More detailed LaunchBox description"&&a.media.publisher=="Publisher"&&!a.media.cover.isEmpty()&&!a.media.snapshot.isEmpty(),"LaunchBox description priority and artwork preservation");
    // CD identity uses actual data, not CUE text, file names, or directory layout.
    const auto cd=pack+"/docs/MegaCD/Artwork/";write(cd+"gameinfo.tsv",info);write(cd+"index.tsv","Catalog Game (USA)\t00000001\t1\tCatalog Game (USA)\n");cover.save(cd+"Catalog Game (USA).jpg");
    write(pack+"/signatures/CD.dat","clrmamepro (\nname \"Sega - Mega-CD - Sega CD\"\n)\ngame (\nname \"Catalog Game (USA)\"\nrom ( name \"track.bin\" size 10 sha1 "+QCryptographicHash::hash("disc bytes",QCryptographicHash::Sha1).toHex()+" )\n)\n");
    write(tmp.filePath("cd/a.bin"),"disc bytes");write(tmp.filePath("cd/disk.cue"),"FILE \"a.bin\" BINARY\n TRACK 01 MODE1/2352\n INDEX 01 00:00:00\n");
    write(tmp.filePath("cd2/b.bin"),"disc bytes");write(tmp.filePath("cd2/random.cue"),"REM different names\nFILE \"b.bin\" BINARY\n TRACK 01 MODE1/2352\n INDEX 01 00:00:00\n");
    db=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error);
    a=db->resolve(tmp.filePath("cd/disk.cue"),"Sega CD",cancel);b=db->resolve(tmp.filePath("cd2/random.cue"),"Sega CD",cancel);
    check(a.contentId==b.contentId&&!a.media.cover.isEmpty()&&a.media.cover==b.media.cover,"CD data-track identity");
    // Worker integration: stored overrides follow bytes even when path disappears.
    GameLibrary catalog(tmp.filePath("library.json"));catalog.configureMedia({pack});wait(catalog);catalog.requestImages({original},true);wait(catalog);
    check(catalog.media(original).publisher=="Publisher"&&catalog.image(original)&&!catalog.image(original)->isNull(),"catalog worker integration");
    GameLibrary::Media custom;custom.description="Personal note";catalog.setMedia(original,custom);wait(catalog);write(renamed,rom);
    GameLibrary again(tmp.filePath("library.json"));again.configureMedia({pack});wait(again);again.requestImages({renamed},true);wait(again);
    check(again.media(renamed).description=="Personal note","manual override lost after rename");
    check(again.media(renamed).publisher=="Publisher"&&!again.media(renamed).cover.isEmpty()&&again.image(renamed)&&!again.image(renamed)->isNull(),"partial override erased imported fields");
    check(again.media(renamed).region=="USA","renamed release lost its region");
    {
        GameLibrary cold(tmp.filePath("library.json"));cold.configureMedia({pack});wait(cold);
        check(cold.media(original).region=="USA"&&!cold.image(original),"unselected cached row missing region");
        cold.configureMedia({pack},true,{pack+"/signatures/Sega.dat"});wait(cold);
        check(cold.media(original).region.isEmpty(),"disabled DAT retained region");
        cold.configureMedia({pack},true);wait(cold);
        check(cold.media(original).region=="USA","reenabled DAT lost region");
        const auto conflict=tmp.filePath("conflict");
        write(conflict+"/signatures/alt.dat","clrmamepro (\nname \"Sega - Mega Drive - Genesis\"\n)\ngame (\nname \"Other\"\nregion \"Japan\"\nrom ( name \"other.md\" size 9 sha1 "+sha+" )\n)\n");
        cold.configureMedia({pack,conflict},true);wait(cold);
        check(cold.media(original).region.isEmpty(),"ambiguous cached release got a flag");
        cold.requestImages({original});wait(cold);
        check(cold.media(original).region.isEmpty(),"ambiguous release got a flag after resolving");
    }
    {
        using namespace RegionFlags;
        const auto two=parse(u"Japan / USA");
        check(two.first==Id::Japan&&two.second==Id::USA,"dual region order");
        check(parse(u"USA / Europe / Brazil").first==Id::World,"multi-region fallback");
        check(parse(u"France").first==Id::France && parse(u"Europe").first==Id::Europe &&
              parse(u"Brazil / Portugal").second==Id::Portugal,"national and European flags mixed up");
        check(parse(u"Japan / Japan").second==Id::None,"duplicate flag");
        check(parse(u"").first==Id::None && parse(u"Unknown / Japan").first==Id::None,"guessed unknown region");
        for(int i=1;i<int(Id::Count);++i)check(icon(Id(i)).pixelColor(60,40).alpha()>0,"empty flag");
    }
    // Disabled sources stay discoverable but contribute no data, including cached metadata.
    const auto alt=pack+"/Sega Genesis/Named_Boxarts";QDir().mkpath(alt);check(cover.save(alt+"/Catalog Game (USA).png"),"alternate cover");
    const auto off=QStringList{art.chopped(1),alt,pack+"/Metadata.xml",pack+"/signatures/CD.dat"};
    auto disabledDb=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error,off);
    auto noCover=disabledDb->resolve(original,"Mega Drive",cancel);
    check(noCover.media.cover.isEmpty()&&!noCover.media.snapshot.isEmpty()&&noCover.media.description=="Good \"local\" description","disabled source still supplies artwork / cached metadata");
    check(disabledDb->resolve(tmp.filePath("cd/disk.cue"),"Sega CD",cancel).media.cover.isEmpty(),"disabled DAT still identifies disc");
    int disabledSources=0;for(const auto& source:disabledDb->sources())disabledSources+=!source.enabled;check(disabledSources==4,"disabled sources vanished from inventory");
    auto enabledDb=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error);
    for(const auto& source:enabledDb->sources())check(source.enabled,"new / recognized pack is not enabled by default");
    check(enabledDb->resolve(original,"Mega Drive",cancel).media.cover==art+"Catalog Game (USA).jpg"&&enabledDb->resolve(original,"Mega Drive",cancel).media.description=="More detailed LaunchBox description","re-enable did not restore pack data");
    // The settings page uses the same worker/catalog as the game library.
    using Source=GameLibrary::MediaSource;
    int covers=0,metadata=0,identification=0;
    for(const auto& source:again.mediaSources()){
        if(source.kind==Source::MisterCovers){++covers;check(source.records==1&&source.images==1,"pack inventory count");}
        if(source.kind==Source::Metadata){++metadata;check(source.records==1,"cached metadata inventory count");}
        if(source.kind==Source::Identification){++identification;check(source.records==1,"DAT inventory count");}
    }
    check(covers==2&&metadata==1&&identification==2,"worker inventory missing sources");
    const auto empty=tmp.filePath("empty"),pages=tmp.filePath("pico-pages"),zones=tmp.filePath("pico-zones");
    QDir().mkpath(empty);write(pages+"/game/pack.ini","[pages]\n");write(zones+"/game.pico-zones.json","{}");
    QSettings settings(tmp.filePath("settings.ini"),QSettings::IniFormat);settings.setValue("library/artworkPacks",QStringList{pack,tmp.filePath("missing-pack")});
    {
        PacksSettingsPage page(again,settings,empty,pages,zones);page.resize(780,620);page.show();
        auto* tree=page.findChild<QTreeWidget*>("installedPacks");auto* refresh=page.findChild<QPushButton*>("checkPacks");
        const auto settled=[&]{wait(again);QElapsedTimer timer;timer.start();while(!refresh->isEnabled()&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}check(refresh->isEnabled(),"pack page completion");};
        settled();check(tree&&tree->topLevelItemCount()==5,"pack page roots / Pico materials");
        check(tree->topLevelItem(1)->childCount()==7,"pack page catalog children");
        bool missing=false;for(const auto& source:again.mediaSources())if(source.kind==Source::Root&&source.path.endsWith("missing-pack"))missing=!source.error.isEmpty();check(missing,"missing root reported as available");
        check(tree->topLevelItem(3)->text(2).endsWith('1')&&tree->topLevelItem(4)->text(2).endsWith('1'),"Pico inventory count");
        GamepadMenu ui;QMenu menu;ui.setSoundsEnabled(false);page.bindGamepad(menu,ui);
        ui.openPage(&menu);
        auto* extra=menu.findChild<QMenu*>("extraPack");
        check(extra&&extra->menuAction()->data()==pack,"gamepad lost extra pack root");
        ui.openPage(extra);
        check(extra->actions().size()==8,"gamepad lost catalog children");
        auto* source=extra->actions().last();auto sourcePath=source->data().toString();
        source->trigger();settled();
        check(PackSettings::disabled(settings,empty).contains(PackSettings::pathKey(sourcePath)),"gamepad source toggle failed");
        for(auto* a:extra->actions())if(a->data()==sourcePath)a->trigger();
        settled();
        check(PackSettings::disabled(settings,empty).isEmpty(),"gamepad source enable failed");
        ui.dismissPage(extra);
        page.setFolder("pico-pages",empty);page.setFolder("pico-pages",pages);settled();
        check(menu.findChild<QMenu*>("pico-pages")->menuAction()->property("gamepadSubtitle").toString().endsWith('1'),"stale page inventory");
        tree->setCurrentItem(tree->topLevelItem(0));check(!page.findChild<QPushButton*>("disconnectPack")->isEnabled(),"main folder can be disconnected");
        QFile::remove(art+"Catalog Game (USA).jpg");refresh->click();settled();
        bool refreshed=false;for(const auto& source:again.mediaSources())if(source.kind==Source::MisterCovers&&source.system=="Mega Drive")refreshed=source.images==0;check(refreshed,"explicit recheck reused stale inventory");
        tree->setCurrentItem(tree->topLevelItem(1));page.findChild<QPushButton*>("disconnectPack")->click();settled();
        check(settings.value("library/artworkPacks").toStringList().contains(pack)&&QFileInfo::exists(pack+"/Metadata.xml"),"toggle removed registration or files");
        check(tree->topLevelItemCount()==5&&tree->topLevelItem(1)->childCount()==7,"disabled packs vanished from page");
        for(const auto& source:again.mediaSources())if(source.kind!=Source::Root)check(!source.enabled,"group toggle missed a pack");
        check(page.findChild<QPushButton*>("disconnectPack")->isEnabled(),"disabled group cannot be enabled again");
        page.findChild<QPushButton*>("disconnectPack")->click();settled();
        for(const auto& source:again.mediaSources())check(source.enabled,"group enable missed a pack");
        // A pack in the default folder is toggled by its own path, not its registration.
        QSettings portable(tmp.filePath("portable.ini"),QSettings::IniFormat);
        PackSettings::setEnabled(portable,pack,{art.chopped(1)},false);portable.sync();
        QSettings reopened(tmp.filePath("portable.ini"),QSettings::IniFormat);
        check(PackSettings::disabled(reopened,pack).contains(PackSettings::pathKey(art.chopped(1))),"disabled choice lost after reopening settings");
        check(PackSettings::disabled(reopened,tmp.filePath("moved-packs")).contains(PackSettings::pathKey(tmp.filePath("moved-packs/docs/Genesis/Artwork"))),"default pack toggle is not portable");
        PacksSettingsPage mainPage(again,portable,pack,pages,zones);wait(again);QApplication::processEvents();
        auto* mainTree=mainPage.findChild<QTreeWidget*>("installedPacks");QTreeWidgetItem* disabledItem=nullptr;
        for(int i=0;i<mainTree->topLevelItem(0)->childCount();++i){auto* row=mainTree->topLevelItem(0)->child(i);if(row->data(0,Qt::UserRole).toString()==art.chopped(1))disabledItem=row;}
        check(disabledItem,"disabled default pack missing");mainTree->setCurrentItem(disabledItem);auto* toggle=mainPage.findChild<QPushButton*>("disconnectPack");check(toggle->isEnabled(),"default pack toggle disabled");toggle->click();wait(again);QApplication::processEvents();
        check(PackSettings::disabled(portable,pack).isEmpty(),"default pack re-enable failed");
        int picoChanges=0;QObject::connect(&mainPage,&PacksSettingsPage::picoPacksChanged,[&]{++picoChanges;});
        for(int i=1;i<=2;++i){mainTree->setCurrentItem(mainTree->topLevelItem(i));toggle->click();check(!portable.value(PackSettings::picoKey(i==2),true).toBool(),"Pico toggle not stored");toggle->click();check(portable.value(PackSettings::picoKey(i==2),false).toBool(),"Pico re-enable failed");}
        check(picoChanges==4,"Pico reload not requested");
        page.refresh(true); // Closing during background discovery must not touch dead widgets.
    }
    wait(again);
    const auto fresh=pack+"/GameGear/Named_Boxarts";QDir().mkpath(fresh);check(cover.save(fresh+"/New Game.png"),"new pack image");
    auto withNew=LibraryMediaCatalog::load({pack},tmp.filePath("hashes"),"en",cancel,error,off);bool newEnabled=false;
    for(const auto& source:withNew->sources())if(source.path==fresh)newEnabled=source.enabled;
    check(newEnabled,"newly recognized pack inherited another pack's disabled state");
    // Do not accept XML entity expansion or select a retail image by an unrelated filename.
    write(pack+"/Metadata.xml","<!DOCTYPE LaunchBox [<!ENTITY x 'expanded'>]><LaunchBox><Game><Name>&x;</Name></Game></LaunchBox>");
    QString malformed;auto rejected=LibraryMediaCatalog::load({pack},tmp.filePath("hashes-other"),"en",cancel,malformed);check(!malformed.isEmpty(),"DTD accepted");
    // Copier headers and interleaving represent the same cartridge data.
    QByteArray linear(16384,Qt::Uninitialized);for(int i=0;i<linear.size();++i)linear[i]=char(i*31+(i>>8));QByteArray interleaved(512+16384,'h');
    for(int i=0;i<8192;++i){interleaved[512+i]=linear[2*i+1];interleaved[512+i+8192]=linear[2*i];}
    write(tmp.filePath("linear.md"),linear);write(tmp.filePath("copier.smd"),interleaved);write(tmp.filePath("plain.gg"),linear);write(tmp.filePath("copier.gg"),QByteArray(512,'h')+linear);
    check(db->resolve(tmp.filePath("linear.md"),"Mega Drive",cancel).contentId==db->resolve(tmp.filePath("copier.smd"),"Mega Drive",cancel).contentId,"SMD normalization");
    check(db->resolve(tmp.filePath("plain.gg"),"Game Gear",cancel).contentId==db->resolve(tmp.filePath("copier.gg"),"Game Gear",cancel).contentId,"GG copier header");
    db->flush();cancel=true;check(db->resolve(original,"Mega Drive",cancel).contentId.isEmpty(),"cancelled hash");
    std::puts("library_media_tests: PASS");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}
