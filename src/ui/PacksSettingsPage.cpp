#include "PacksSettingsPage.h"
#include "GameLibrary.h"
#include "PackSettings.h"
#include "GamepadDialogs.h"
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
namespace {
QString text(const char* s){return Localization::text(QString::fromUtf8(s));}
QString clean(const QString& path){return QDir::cleanPath(QFileInfo(path).absoluteFilePath());}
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
    auto* add=new QPushButton(text("Добавить локальный пак…"),this);add->setObjectName("addLocalPack");actions->addWidget(add);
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
    connect(add,&QPushButton::clicked,this,[this]{
        auto packs=settings_.value("library/artworkPacks").toStringList();
        if(packs.size()>=30){GamepadDialogs::warning(this,text("Паки"),text("Можно подключить не более 30 дополнительных папок."));return;}
        const auto chosen=GamepadDialogs::getExistingDirectory(this,text("Папка с локальным паком"),mediaRoot_);if(chosen.isEmpty())return;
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
    if(picoLoading_)return;
    picoLoading_=true;cancel_=std::make_shared<std::atomic_bool>(false);const auto cancel=cancel_;
    const auto paths=QStringList{pagesRoot_,zonesRoot_};
    auto promise=std::make_shared<QPromise<std::array<int,2>>>();promise->start();
    auto* watcher=new QFutureWatcher<std::array<int,2>>(this);
    connect(watcher,&QFutureWatcherBase::finished,this,[this,watcher]{const auto counts=watcher->result();pageCount_=counts[0];zoneCount_=counts[1];picoLoading_=false;watcher->deleteLater();rebuild();});
    watcher->setFuture(promise->future());
    QThreadPool::globalInstance()->start([promise,cancel,paths]{
        std::array<int,2> counts{{-1,-1}};
        for(int i=0;i<2&&!cancel->load();++i){QFileInfo root(paths[i]);if(!root.isDir()||!root.isReadable())continue;counts[i]=0;
            // Page packs have one pack.ini per game; zone files live directly in their configured folder.
            if(i==0){QDirIterator dirs(paths[i],QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks);int visited=0;
                while(dirs.hasNext()&&!cancel->load()&&visited++<10000){const auto dir=dirs.next();if(QFileInfo::exists(QDir(dir).filePath("pack.ini")))++counts[i];}}
            else {QDirIterator files(paths[i],{"*.pico-zones.json"},QDir::Files|QDir::NoSymLinks);while(files.hasNext()&&!cancel->load()&&counts[i]<50000){files.next();++counts[i];}}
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
    QVector<QTreeWidgetItem*> groups;
    for(int i=0;i<roots.size();++i){const auto root=clean(roots[i]);auto* row=new QTreeWidgetItem(list_,{i?QFileInfo(root).fileName():text("Библиотека (основная папка)"),{},loading?text("Проверка…"):text("Паки не найдены")});
        row->setData(0,Qt::UserRole,root);row->setToolTip(0,QDir::toNativeSeparators(root));groups<<row;
        if(!loading)for(const auto& source:sources)if(source.kind==GameLibrary::MediaSource::Root&&PackSettings::pathKey(source.path)==PackSettings::pathKey(root)&&!source.error.isEmpty())row->setText(2,source.error);
    }
    for(const auto& source:sources){if(source.kind==GameLibrary::MediaSource::Root)continue;
        const auto path=clean(source.path),key=PackSettings::pathKey(path);int owner=-1,best=0;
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
        auto* row=new QTreeWidgetItem(list_,{i?text("Зоны Pico"):text("Страницы Pico"),"Sega Pico",!enabled?text("Пак отключён"):picoLoading_?text("Проверка…"):count<0?text("Папка недоступна"):text("Найдено файлов описания: %1").arg(count)});row->setData(0,Qt::UserRole,path);row->setData(0,Qt::UserRole+2,enabled);row->setData(0,Qt::UserRole+3,key);row->setToolTip(0,QDir::toNativeSeparators(path));}
    list_->expandAll();
    QTreeWidgetItemIterator it(list_);while(*it){if((*it)->data(0,Qt::UserRole).toString()==selected){list_->setCurrentItem(*it);break;}++it;}
    if(!list_->currentItem())list_->setCurrentItem(list_->topLevelItem(0));
    check_->setEnabled(!loading&&!picoLoading_);selectionChanged();
}
void PacksSettingsPage::selectionChanged(){
    auto* item=list_->currentItem();const auto path=item?item->data(0,Qt::UserRole).toString():QString();path_->setText(QDir::toNativeSeparators(path));
    const bool pico=item&&!item->data(0,Qt::UserRole+3).toString().isEmpty();
    remove_->setText(item&&!item->data(0,Qt::UserRole+2).toBool()?text("Включить пак"):text("Отключить пак"));
    remove_->setEnabled(item&&(pico||(!catalog_.mediaLoading()&&!item->data(0,Qt::UserRole+1).toStringList().isEmpty())));open_->setEnabled(!path.isEmpty());
}
