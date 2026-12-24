#include "PacksSettingsPage.h"
#include "GameLibrary.h"
#include "PackSettings.h"
#include "GamepadDialogs.h"
#include "GamepadMenu.h"
#ifdef Q_OS_ANDROID
#include "android/AndroidPad.h"
#endif
#include <QMenu>
#include "i18n/Localization.h"
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHeaderView>
#include <QLabel>
#include <QPromise>
#include <QPushButton>
#include <QSettings>
#include <QThreadPool>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <array>
#include <algorithm>
namespace {
QString text(const char* s){return Localization::text(QString::fromUtf8(s));}
QString clean(const QString& path){return QDir::cleanPath(QFileInfo(path).absoluteFilePath());}
QString displayPath(const QString& path){
    if(PackSettings::bundled(path))return path==PackSettings::bundledRoot()?text("Встроенные базы DAT"):QFileInfo(path).fileName();
#ifdef Q_OS_ANDROID
    // Document grants include an internal identifier which is not a user path.
    if(path.startsWith("/KegaDocuments/"))return path.section('/',3);
#endif
    return QDir::toNativeSeparators(path);
}
QString chooseFolder(QWidget* parent,const QString& start){
#ifdef Q_OS_ANDROID
    Q_UNUSED(parent);
    Q_UNUSED(start);
    return AndroidPad::importDirectory();
#else
    return GamepadDialogs::getExistingDirectory(parent,text("Папка с локальным паком"),start);
#endif
}
QString type(GameLibrary::MediaSource::Kind kind){
    using S=GameLibrary::MediaSource;
    switch(kind){
    case S::MisterCovers:return text("Обложки MiSTer");
    case S::MisterSnapshots:return text("Скриншоты MiSTer");
    case S::Covers:return text("Обложки LaunchBox / Libretro");
    case S::Snapshots:return text("Скриншоты LaunchBox / Libretro");
    case S::Metadata:return text("Описания LaunchBox");
    case S::Identification:return text("База распознавания DAT");
    default:return {};
    }
}
}
PacksSettingsPage::PacksSettingsPage(GameLibrary& catalog,QSettings& settings,QString mediaRoot,QString pagesRoot,QString zonesRoot,QWidget* parent)
    :QWidget(parent),catalog_(catalog),settings_(settings),mediaRoot_(clean(mediaRoot)),pagesRoot_(clean(pagesRoot)),zonesRoot_(clean(zonesRoot)){
    setObjectName("packsSettingsPage");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(14,8,14,8);layout->setSpacing(14);
    auto* heading=new QLabel(text("Паки"),this);auto font=heading->font();font.setPointSize(font.pointSize()+3);font.setBold(true);heading->setFont(font);layout->addWidget(heading);
    auto* help=new QLabel(text("Локальные обложки, скриншоты, описания и материалы Pico. Проверка не загружает изображения и не обращается к сети."),this);help->setWordWrap(true);layout->addWidget(help);
    list_=new QTreeWidget(this);list_->setObjectName("installedPacks");list_->setHeaderLabels({text("Пак"),text("Система"),text("Содержимое / состояние")});
    list_->setRootIsDecorated(true);list_->setUniformRowHeights(true);list_->setSelectionMode(QAbstractItemView::SingleSelection);
    list_->header()->setSectionResizeMode(0,QHeaderView::Interactive);list_->setColumnWidth(0,270);list_->setColumnWidth(1,110);list_->header()->setStretchLastSection(true);layout->addWidget(list_,1);
    path_=new QLabel(this);path_->setObjectName("packPath");path_->setTextFormat(Qt::PlainText);path_->setWordWrap(true);path_->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(path_);
    auto* actions=new QHBoxLayout;
    add_=new QPushButton(text("Добавить локальный пак…"),this);add_->setObjectName("addLocalPack");actions->addWidget(add_);
    remove_=new QPushButton(text("Отключить пак"),this);remove_->setObjectName("disconnectPack");actions->addWidget(remove_);
    open_=new QPushButton(text("Открыть папку"),this);open_->setObjectName("openPackFolder");actions->addWidget(open_);
    check_=new QPushButton(text("Проверить"),this);check_->setObjectName("checkPacks");actions->addWidget(check_);layout->addLayout(actions);
    auto* note=new QLabel(text("Новые паки включены по умолчанию. Переключение применяется сразу; файлы не удаляются. Основные папки меняются в разделе «Папки»."),this);note->setWordWrap(true);layout->addWidget(note);
    connect(list_,&QTreeWidget::itemSelectionChanged,this,[this]{selectionChanged();});
    connect(check_,&QPushButton::clicked,this,[this]{refresh(true);});
    connect(open_,&QPushButton::clicked,this,[this]{if(auto* item=list_->currentItem()){
        const QFileInfo f(item->data(0,Qt::UserRole).toString());
        QDesktopServices::openUrl(QUrl::fromLocalFile(f.isDir()?f.absoluteFilePath():f.absolutePath()));
    }});
    connect(remove_,&QPushButton::clicked,this,[this]{if(auto* item=list_->currentItem()){
        const bool enabled=!item->data(0,Qt::UserRole+2).toBool();
        const auto picoKey=item->data(0,Qt::UserRole+3).toString();
        if(!picoKey.isEmpty()){settings_.setValue(picoKey,enabled);emit picoPacksChanged();rebuild();return;}
        const auto paths=item->data(0,Qt::UserRole+1).toStringList();if(paths.isEmpty())return;
        PackSettings::setEnabled(settings_,mediaRoot_,paths,enabled);refresh();
    }});
    connect(add_,&QPushButton::clicked,this,[this]{
        auto packs=settings_.value("library/artworkPacks").toStringList();
        if(packs.size()>=30){GamepadDialogs::warning(this,text("Паки"),text("Можно подключить не более 30 дополнительных папок."));return;}
        const auto chosen=chooseFolder(this,mediaRoot_);if(chosen.isEmpty())return;
        const auto root=clean(chosen);bool exists=root==mediaRoot_;
        for(const auto& pack:packs)exists|=clean(pack)==root;
        if(!exists){packs<<root;settings_.setValue("library/artworkPacks",packs);}refresh(true);
    });
    connect(&catalog_,&GameLibrary::mediaSourcesChanged,this,[this]{rebuild();});
    refresh();
}
PacksSettingsPage::~PacksSettingsPage(){if(cancel_)cancel_->store(true);}
void PacksSettingsPage::refresh(bool force){
    auto roots=settings_.value("library/artworkPacks").toStringList();roots.prepend(QDir(mediaRoot_).filePath("thumbnails"));roots.prepend(mediaRoot_);catalog_.configureMedia(roots,force,PackSettings::disabled(settings_,mediaRoot_));
    if(picoLoading_){
        if(!force)return;
        cancel_->store(true);
    }
    picoLoading_=true;cancel_=std::make_shared<std::atomic_bool>(false);const auto cancel=cancel_;
    const auto paths=QStringList{pagesRoot_,zonesRoot_};
    auto promise=std::make_shared<QPromise<std::array<int,2>>>();promise->start();
    auto* watcher=new QFutureWatcher<std::array<int,2>>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher,cancel]{watcher->deleteLater();if(cancel->load())return;const auto counts=watcher->result();pageCount_=counts[0];zoneCount_=counts[1];picoLoading_=false;rebuild();});
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise,cancel,paths]{
        std::array<int,2> counts{{-1,-1}};
        for(int i=0;i<2&&!cancel->load();++i){QFileInfo root(paths[i]);if(!root.isDir()||!root.isReadable())continue;counts[i]=0;
            // Page packs have one pack.ini per game; zone files live directly in their configured folder.
            if(i==0){QDirIterator dirs(paths[i],QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks);int visited=0;
                while(dirs.hasNext()&&!cancel->load()&&visited++<10000){const auto dir=dirs.next();if(QFileInfo::exists(QDir(dir).filePath("pack.ini")))++counts[i];}}
            else {
                QDirIterator files(paths[i],{"*.pico-zones.json"},QDir::Files|QDir::NoSymLinks);
                while(files.hasNext()&&!cancel->load()&&counts[i]<50000){files.next();++counts[i];}
            }
        }
        promise->addResult(counts);promise->finish();
    });
    rebuild();
}
void PacksSettingsPage::rebuild(){
    const auto selected=list_->currentItem()?list_->currentItem()->data(0,Qt::UserRole).toString():QString();list_->clear();
    const bool loading=catalog_.mediaLoading();const auto sources=catalog_.mediaSources();
    const auto disabled=PackSettings::disabled(settings_,mediaRoot_);
    auto roots=settings_.value("library/artworkPacks").toStringList();roots.prepend(mediaRoot_);
    if(std::any_of(sources.cbegin(),sources.cend(),[](const auto& source){return PackSettings::bundled(source.path);})
            && !roots.contains(PackSettings::bundledRoot()))roots<<PackSettings::bundledRoot();
    QVector<QTreeWidgetItem*> groups;
    for(int i=0;i<roots.size();++i){const bool bundled=roots[i]==PackSettings::bundledRoot();
        const auto root=bundled?roots[i]:clean(roots[i]);
        const auto title=bundled?text("Встроенные базы DAT"):i?QFileInfo(root).fileName():text("Библиотека (основная папка)");
        auto* row=new QTreeWidgetItem(list_,{title,{},loading?text("Проверка…"):text("Паки не найдены")});
        row->setData(0,Qt::UserRole,root);row->setToolTip(0,QDir::toNativeSeparators(root));groups<<row;
        if(!loading)for(const auto& source:sources)if(source.kind==GameLibrary::MediaSource::Root&&PackSettings::pathKey(source.path)==PackSettings::pathKey(root)&&!source.error.isEmpty())row->setText(2,source.error);
    }
    for(const auto& source:sources){if(source.kind==GameLibrary::MediaSource::Root)continue;
        const auto path=PackSettings::bundled(source.path)?source.path:clean(source.path),key=PackSettings::pathKey(path);int owner=-1,best=0;
        for(int i=0;i<groups.size();++i){const auto root=PackSettings::pathKey(groups[i]->data(0,Qt::UserRole).toString());if((key==root||key.startsWith(root.endsWith('/')?root:root+'/'))&&root.size()>best){owner=i;best=root.size();}}
        if(owner<0)continue;
        auto* group=groups[owner];
        const bool enabled=!disabled.contains(PackSettings::pathKey(source.path));
        QString status=enabled?source.error:text("Пак отключён");if(status.isEmpty()){
            if(source.kind==GameLibrary::MediaSource::MisterCovers||source.kind==GameLibrary::MediaSource::MisterSnapshots)status=text("%1 записей, %2 изображений").arg(source.records).arg(source.images);
            else if(source.kind==GameLibrary::MediaSource::Covers||source.kind==GameLibrary::MediaSource::Snapshots)status=text("Изображений: %1").arg(source.images);
            else status=text("Записей: %1").arg(source.records);
        }
        auto* row=new QTreeWidgetItem(group,{type(source.kind),source.system,status});row->setData(0,Qt::UserRole,path);row->setData(0,Qt::UserRole+1,QStringList{path});row->setData(0,Qt::UserRole+2,enabled);row->setToolTip(0,QDir::toNativeSeparators(path));row->setToolTip(2,status);
    }
    for(auto* group:groups){
        QStringList paths;int active=0;
        for(int i=0;i<group->childCount();++i){auto* row=group->child(i);paths<<row->data(0,Qt::UserRole).toString();active+=row->data(0,Qt::UserRole+2).toBool();}
        group->setData(0,Qt::UserRole+1,paths);group->setData(0,Qt::UserRole+2,active>0);
        if(!paths.isEmpty())group->setText(2,loading?text("Проверка…"):text("Включено: %1 из %2").arg(active).arg(paths.size()));
    }
    for(int i=0;i<2;++i){const int count=i?zoneCount_:pageCount_;const auto path=i?zonesRoot_:pagesRoot_;
        const auto key=PackSettings::picoKey(i!=0);const bool enabled=settings_.value(key,true).toBool();
        auto status=count<0?text("Папка недоступна"):text("Найдено файлов описания: %1").arg(count);
#ifdef Q_OS_ANDROID
        if(i && count>=0)status=count?text("Встроенные зоны и свои файлы: %1").arg(count):text("Встроенные зоны");
        if(i && count<0 && !path.startsWith("/KegaDocuments/"))status=text("Встроенные зоны");
#endif
        auto* row=new QTreeWidgetItem(list_,{i?text("Зоны Pico"):text("Страницы Pico"),"Sega Pico",!enabled?text("Пак отключён"):picoLoading_?text("Проверка…"):status});row->setData(0,Qt::UserRole,path);row->setData(0,Qt::UserRole+2,enabled);row->setData(0,Qt::UserRole+3,key);row->setToolTip(0,QDir::toNativeSeparators(path));}
    list_->expandAll();
    QTreeWidgetItemIterator it(list_);while(*it){if((*it)->data(0,Qt::UserRole).toString()==selected){list_->setCurrentItem(*it);break;}++it;}
    if(!list_->currentItem())list_->setCurrentItem(list_->topLevelItem(0));
    check_->setEnabled(!loading&&!picoLoading_);selectionChanged();
    emit contentsChanged();
}
void PacksSettingsPage::selectionChanged(){
    auto* item=list_->currentItem();const auto path=item?item->data(0,Qt::UserRole).toString():QString();path_->setText(QDir::toNativeSeparators(path));
    const bool pico=item&&!item->data(0,Qt::UserRole+3).toString().isEmpty();
    remove_->setText(item&&!item->data(0,Qt::UserRole+2).toBool()?text("Включить пак"):text("Отключить пак"));
    remove_->setEnabled(item&&(pico||(!catalog_.mediaLoading()&&!item->data(0,Qt::UserRole+1).toStringList().isEmpty())));open_->setEnabled(!path.isEmpty()&&!path.startsWith("assets:/"));
}

// The desktop tree already groups sources and reports scan results. Present the
// same rows as native gamepad actions. Never keep tree items across rebuilds.
void PacksSettingsPage::setFolder(const QString& category,const QString& path){
    if(category=="library-media")mediaRoot_=clean(path);
    else if(category=="pico-pages")pagesRoot_=clean(path);
    else if(category=="pico-zones")zonesRoot_=clean(path);
    else return;
    if(category!="library-media"){
        emit picoPacksChanged();
        // A page selection must not force another import of the library database.
        if(picoLoading_){cancel_->store(true);picoLoading_=false;}
    }
    refresh();
}

void PacksSettingsPage::bindGamepad(QMenu& menu,GamepadMenu& ui){
    menu.setProperty("gamepadRichList",true);
    auto* media=menu.addMenu(text("Обложки и описания"));
    auto* pages=menu.addMenu(text("Страницы Pico"));
    auto* zones=menu.addMenu(text("Зоны Pico"));
    auto* add=menu.addAction(add_->text(),add_,&QPushButton::click);
    add->setObjectName(add_->objectName());
    add->setProperty("gamepadHint",text("Выберите распакованную папку с изображениями, Metadata.xml или файлами DAT."));
    auto* check=menu.addAction(check_->text(),check_,&QPushButton::click);
    check->setObjectName(check_->objectName());
    check->setProperty("gamepadHint",text("Проверить содержимое всех подключённых папок."));
    const auto setup=[this,&ui](QMenu* sub,const QString& category,const QString& extra){
        sub->setObjectName(category.isEmpty()?"extraPack":category);
        sub->setProperty("gamepadRichList",true);
        const auto group=[this,category,extra]()->QTreeWidgetItem*{
            const int count=list_->topLevelItemCount();
            if(category=="library-media")return list_->topLevelItem(0);
            if(category=="pico-pages")return list_->topLevelItem(count-2);
            if(category=="pico-zones")return list_->topLevelItem(count-1);
            for(int i=1;i<count-2;++i){
                auto* item=list_->topLevelItem(i);
                if(item->data(0,Qt::UserRole).toString()==extra)return item;
            }
            return nullptr;
        };
        auto* toggle=sub->addAction(text("Включён"));
        toggle->setCheckable(true);
        connect(toggle,&QAction::triggered,sub,[this,group]{
            if(auto* item=group()){list_->setCurrentItem(item);remove_->click();}
        });
        if(!category.isEmpty()){
            auto* choose=sub->addAction(text("Выбрать папку…"));
            choose->setObjectName("choosePackFolder");
            connect(choose,&QAction::triggered,sub,[this,group,category]{
                auto* item=group();if(!item)return;
                auto selected=chooseFolder(this,item->data(0,Qt::UserRole).toString());
                if(selected.isEmpty())return;
                if(category=="pico-pages"){
                    // Accept the extracted archive root, its data folder or pico-pages itself.
                    for(const auto* suffix:{"data/pico-pages","pico-pages"}){
                        const auto nested=QDir(selected).filePath(suffix);
                        if(QFileInfo(nested).isDir()){selected=nested;break;}
                    }
                }
                emit folderRequested(category,selected);
            });
            auto* reset=sub->addAction(text("Папка по умолчанию"));
            reset->setObjectName("defaultPackFolder");
            connect(reset,&QAction::triggered,sub,[this,category]{emit folderRequested(category,{});});
        }
        const int fixed=sub->actions().size();
        const auto update=[this,sub,group,toggle,category,fixed,&ui]{
            auto* item=group();if(!item)return;
            const auto path=item->data(0,Qt::UserRole).toString();
            const auto status=item->text(2);
            const bool pico=category=="pico-pages"||category=="pico-zones";
            auto* title=sub->menuAction();
            title->setProperty("gamepadSubtitle",status);
            title->setProperty("gamepadHint",displayPath(path));
            toggle->setText(pico?item->text(0):text("Все паки в папке"));
            toggle->setChecked(item->data(0,Qt::UserRole+2).toBool());
            toggle->setEnabled(pico||(!catalog_.mediaLoading()&&item->childCount()>0));
            toggle->setProperty("gamepadSubtitle",status);
            toggle->setProperty("gamepadHint",displayPath(path));
            auto rows=sub->actions();
            if(!category.isEmpty()){
                rows[1]->setProperty("gamepadSubtitle",QFileInfo(path).fileName());
                rows[1]->setProperty("gamepadHint",displayPath(path));
                rows[2]->setProperty("gamepadHint",text("Файлы в прежней папке останутся на месте."));
            }
            if(ui.activePage()!=sub)return;
            for(int i=0;i<item->childCount();++i){
                auto* child=item->child(i);
                auto* action=rows.value(i+fixed);
                if(!action){
                    action=sub->addAction(QString());
                    action->setCheckable(true);
                    connect(action,&QAction::triggered,sub,[this,action,group]{
                        auto* parent=group();if(!parent)return;
                        for(int j=0;j<parent->childCount();++j){
                            auto* entry=parent->child(j);
                            if(entry->data(0,Qt::UserRole)==action->data()){
                                list_->setCurrentItem(entry);remove_->click();return;
                            }
                        }
                    });
                }
                action->setData(child->data(0,Qt::UserRole));
                action->setText(child->text(1).isEmpty()?child->text(0):child->text(0)+" · "+child->text(1));
                action->setProperty("gamepadSubtitle",child->text(2));
                action->setProperty("gamepadHint",displayPath(action->data().toString()));
                action->setChecked(child->data(0,Qt::UserRole+2).toBool());
                action->setEnabled(!catalog_.mediaLoading());
            }
            for(int i=fixed+item->childCount();i<rows.size();++i){
                sub->removeAction(rows[i]);rows[i]->deleteLater();
            }
        };
        connect(&ui,&GamepadMenu::pageOpened,sub,[update,sub](QMenu* opened){if(sub==opened)update();});
        connect(this,&PacksSettingsPage::contentsChanged,sub,update);
        update();
    };
    setup(media,"library-media",{});
    setup(pages,"pico-pages",{});
    setup(zones,"pico-zones",{});
    const auto sync=[this,&menu,&ui,check,setup]{
        check->setEnabled(check_->isEnabled());
        check->setText(check_->isEnabled()?check_->text():text("Проверка…"));
        // Additional folders can be appended without replacing the open menu.
        for(int i=1;i<list_->topLevelItemCount()-2;++i){
            auto* item=list_->topLevelItem(i);
            const auto path=item->data(0,Qt::UserRole).toString();
            const auto actions=menu.actions();
            if(std::any_of(actions.cbegin(),actions.cend(),[&](QAction* a){return a->data().toString()==path;}))continue;
            auto* sub=menu.addMenu(item->text(0));sub->menuAction()->setData(path);
            setup(sub,{},path);
        }
        if(ui.activePage()==&menu || (ui.activePage() && ui.activePage()->parent()==&menu))ui.refreshPage();
    };
    connect(this,&PacksSettingsPage::contentsChanged,&menu,sync);
    sync();
}
