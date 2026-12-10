#include "GameLibrary.h"
#include "LibraryMediaCatalog.h"
#include "i18n/Localization.h"
#include "core/RomArchive.h"
#include "pico/Header.h"
#include <QDir>
#include <QDirIterator>
#include <QStorageInfo>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QImageReader>
#include <QXmlStreamReader>
#include <QBuffer>
#include <QCryptographicHash>
#include <QMutex>
#include <QMutexLocker>
#include <QWaitCondition>
#include <QThread>
#include <QRunnable>
#include <functional>
#include <QRegularExpression>
#include <atomic>
#include <algorithm>

struct GameLibrary::Job {
    std::atomic_bool cancel{false}, done{false};
    bool started=false;
    std::function<void()> work;
    QMutex mutex; QWaitCondition space;
    QVector<Entry> pending;
    QVector<QPair<QString,QImage>> images;
    QString location,error;
    QHash<QString,Media> media,overrides;
    QHash<QString,QString> contentIds;
    std::shared_ptr<LibraryMediaCatalog> catalog;
    QStringList missing;
    bool replace=false;
    bool push(Entry entry) {
        QMutexLocker lock(&mutex);
        while(pending.size()>=2048 && !cancel)space.wait(&mutex,50);
        if(cancel)return false;
        pending.push_back(std::move(entry));return true;
    }
};
QString GameLibrary::identity(QString path) {
    path=QDir::cleanPath(QDir::fromNativeSeparators(path));
#ifdef Q_OS_WIN
    path=path.toCaseFolded();
#endif
    return path;
}
bool GameLibrary::supported(const QString& path) {
    static const QStringList extensions={"md","gen","bin","atf","pco","smd","sms","gg","sg","68k","32x","cue","iso","chd","m3u","mmi","zip","7z"};
    return extensions.contains(QFileInfo(path).suffix().toLower());
}
QString GameLibrary::systemFor(const QString& path) {
    const auto ext=QFileInfo(path).suffix().toLower();
    if(ext=="sms")return "Master System";
    if(ext=="gg")return "Game Gear";
    if(ext=="sg")return "SG-1000";
    if(ext=="32x")return "32X";
    if(ext=="pco")return "Sega Pico";
    if(ext=="atf")return "Firecore";
    if(ext=="mmi")return "MegaLD";
    if(ext=="cue"||ext=="iso"||ext=="chd"||ext=="m3u")return "Sega CD";
    if(ext=="zip"||ext=="7z")return "ZIP / 7z";
    return "Mega Drive";
}
QString GameLibrary::title(const Entry& entry) {
    if(entry.parent)return QStringLiteral("..");
    return entry.directory?QFileInfo(entry.path).fileName():QFileInfo(entry.memberName.isEmpty()?entry.path:entry.memberName).completeBaseName();
}
static GameLibrary::Entry makeEntry(const QFileInfo& file, bool inspectRom = true) {
    GameLibrary::Entry e; e.path=file.absoluteFilePath();e.directory=file.isDir();e.size=file.size();e.system=inspectRom?GameLibrary::systemFor(e.path):file.suffix().toUpper();
    // Catalog hints only; the existing loader remains authoritative (including
    // patches, archives, headerless dumps and CD+32X boot-loader detection).
    if(inspectRom && !e.directory && e.system=="Mega Drive") {
        QFile f(e.path);
        if(f.open(QIODevice::ReadOnly)) {
            const auto header=f.read(512);
            if(header.size()>=512 && kr_pico_header(header.constData()+256))e.system="Sega Pico";
            else if(header.mid(0x100,16).contains("32X"))e.system="32X";
        }
    }
    return e;
}
GameLibrary::GameLibrary(QString cachePath,QObject* parent):QObject(parent),cachePath_(std::move(cachePath)) {
    workers_.setMaxThreadCount(3);workers_.setExpiryTimeout(2000);
    poll_.setInterval(40);connect(&poll_,&QTimer::timeout,this,&GameLibrary::drain);
}
void GameLibrary::stop(std::shared_ptr<Job>& job) {
    if(!job)return;
    job->cancel=true;job->space.wakeAll();
    job.reset();
}
GameLibrary::~GameLibrary(){stop(metadata_);stop(mediaEdit_);stop(previewWrites_);stop(scan_);stop(browser_);stop(validation_);stop(pictures_);for(auto& job:retired_)stop(job);workers_.waitForDone();}
void GameLibrary::retire(std::shared_ptr<Job>& job){
    if(!job)return;
    job->cancel=true;job->space.wakeAll();
    if(job->started&&!job->done)retired_.push_back(job);
    job.reset();startPoll();
}
void GameLibrary::launch(const std::shared_ptr<Job>& job){
    if(!job||job->started)return;
    auto* task=QRunnable::create([job]{job->work();});
    if(workers_.tryStart(task))job->started=true;else delete task;
}
void GameLibrary::startPoll(){if(!poll_.isActive())poll_.start();}
bool GameLibrary::busy()const{return bool(scan_);}
bool GameLibrary::browsing()const{return bool(browser_);}
void GameLibrary::load() {
    if(loaded_||scan_)return;
    loaded_=true;scan_=std::make_shared<Job>();auto job=scan_;const auto path=cachePath_;
    job->work=[job=job.get(),path]{
        QFile file(path);
        if(file.open(QIODevice::ReadOnly)&&file.size()<=32*1024*1024) {
            const auto root=QJsonDocument::fromJson(file.readAll()).object();
            int count=0;
            if(root.value("version").toInt()==1)for(const auto& item:root.value("games").toArray()) {
                if(++count>MaxEntries)break;
                if(job->cancel)break;
                const auto o=item.toObject();const auto p=o.value("path").toString();
                if(p.isEmpty()||p.size()>4096||!supported(p))continue;
                if(!job->push({p,o.value("system").toString(systemFor(p)),qint64(o.value("size").toDouble()),false,-1,{}}))break;
            }
        }
        job->done=true;
    };launch(job);startPoll();
}
void GameLibrary::scan(const QStringList& roots) {
    retire(pictures_);images_.clear();imageRequest_.clear();
    retire(scan_);scanned_.clear();missing_.clear();scan_=std::make_shared<Job>();auto job=scan_;job->replace=true;loaded_=true;
    const auto cache=cachePath_;
    job->work=[job=job.get(),roots,cache]{
        QVector<Entry> all; QSet<QString> seen,visited,tracks;
        struct Candidate { QString path; QByteArray hash; };
        QHash<QString,QVector<Candidate>> copies;
        auto digest=[job](const QString& path){
            QFile file(path);if(!file.open(QIODevice::ReadOnly))return QByteArray();
            QCryptographicHash hash(QCryptographicHash::Sha256);
            while(!file.atEnd()){
                if(job->cancel)return QByteArray();
                const auto bytes=file.read(64*1024);
                if(bytes.isEmpty()&&file.error()!=QFile::NoError)return QByteArray();
                hash.addData(bytes);
            }
            return hash.result();
        };
        auto duplicate=[&](const QFileInfo& file,const Entry& entry){
            // Small edge samples shortlist copies (including renamed files); only
            // matching candidates are fully hashed, on this worker. Disc manifests
            // alone cannot establish equal content, and multi-GB images are not read.
            if(entry.size<=0||entry.size>128*1024*1024||entry.system=="Sega CD"||entry.system=="MegaLD")return false;
            QFile probe(file.absoluteFilePath());if(!probe.open(QIODevice::ReadOnly))return false;
            QByteArray sample=probe.read(4096);
            if(entry.size>4096){if(!probe.seek(std::max<qint64>(4096,entry.size-4096)))return false;sample+=probe.read(4096);}
            if(probe.error()!=QFile::NoError)return false;
            const QString key=entry.system+'\n'+QString::number(entry.size)+'\n'+QString::fromLatin1(QCryptographicHash::hash(sample,QCryptographicHash::Sha256).toHex());
            auto& candidates=copies[key];QByteArray value;
            if(!candidates.isEmpty()){
                value=digest(entry.path);if(value.isEmpty())return false;
                for(auto& candidate:candidates){if(candidate.hash.isEmpty())candidate.hash=digest(candidate.path);if(!candidate.hash.isEmpty()&&candidate.hash==value)return true;}
            }
            candidates.push_back({entry.path,value});return false;
        };
        QStringList directories=roots;
        while(!directories.isEmpty()&&!job->cancel) {
            const QString dir=directories.takeLast();QFileInfo info(dir);
            if(!info.isDir()){job->error=QStringLiteral("Некоторые папки недоступны.");continue;}
            const auto key=identity(info.canonicalFilePath());if(visited.contains(key))continue;visited.insert(key);
            if(visited.size()>MaxEntries){job->error=QStringLiteral("Достигнут предел библиотеки (50000).");job->cancel=true;break;}
            QDirIterator it(dir,QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot);
            QVector<QFileInfo> files;tracks.clear();
            while(it.hasNext()&&!job->cancel) {
                it.next();const auto f=it.fileInfo();
                if(f.isDir()){if(!f.isSymLink())directories.push_back(f.absoluteFilePath());}
                else if(supported(f.filePath()))files.push_back(f);
                if(files.size()+directories.size()>MaxEntries){job->error=QStringLiteral("Достигнут предел библиотеки (50000).");job->cancel=true;break;}
            }
            // Do not list the BIN tracks of a CUE as separate cartridges.
            for(const auto& f:files)if(f.suffix().compare("cue",Qt::CaseInsensitive)==0) {
                QFile cue(f.filePath());if(!cue.open(QIODevice::ReadOnly)||cue.size()>256*1024)continue;
                const QString text=QString::fromUtf8(cue.readAll());
                QRegularExpression re(QStringLiteral("(?im)^\\s*FILE\\s+(?:\"([^\"]+)\"|([^\\s]+))\\s+"));
                auto matches=re.globalMatch(text);while(matches.hasNext() && tracks.size()<MaxEntries && !job->cancel) {const auto m=matches.next();tracks.insert(identity(QDir(dir).absoluteFilePath(m.captured(1).isEmpty()?m.captured(2):m.captured(1))));}
            }
            for(const auto& f:files) {
                if(job->cancel)break;
                const auto pathKey=identity(f.absoluteFilePath());const auto canonical=f.canonicalFilePath();
                const auto key=identity(canonical.isEmpty()?f.absoluteFilePath():canonical);
                if(seen.contains(key)||tracks.contains(pathKey))continue;
                seen.insert(key);auto e=makeEntry(f);if(duplicate(f,e))continue;
                all.push_back(e);if(!job->push(e))break;
                if(all.size()>=MaxEntries){job->error=QStringLiteral("Достигнут предел библиотеки (50000).");job->cancel=true;break;}
            }
        }
        if(!job->cancel) {
            QJsonArray rows;for(const auto& e:all)rows.push_back(QJsonObject{{"path",e.path},{"system",e.system},{"size",double(e.size)}});
            if(job->cancel){job->done=true;return;}
            QDir().mkpath(QFileInfo(cache).absolutePath());QSaveFile out(cache);
            if(!out.open(QIODevice::WriteOnly)||out.write(QJsonDocument(QJsonObject{{"version",1},{"games",rows}}).toJson(QJsonDocument::Compact))<0||job->cancel||!out.commit())job->error=QStringLiteral("Не удалось сохранить список библиотеки.");
        }
        job->done=true;
    };launch(job);startPoll();emit changed();
}
void GameLibrary::cancelScan(){if(scan_){if(!scan_->replace)loaded_=false;scan_->cancel=true;scan_->space.wakeAll();}}
void GameLibrary::browse(const QString& directory,const QStringList& suffixes,const QStringList& shortcuts) {
    retire(browser_);browser_=std::make_shared<Job>();auto job=browser_;job->location=directory;
    job->work=[job=job.get(),directory,suffixes,shortcuts]{
        if(directory.isEmpty()) {
            // Mount discovery may touch removable/network storage: keep it in
            // this cancellable browser job, never in painting or input handling.
            QSet<QString> seen;
            auto add=[&](const QString& path){
                if(path.isEmpty()||job->cancel||seen.size()>=256)return;
                const QString clean=QDir::cleanPath(QDir::fromNativeSeparators(path));
                const QString key=identity(clean);if(seen.contains(key))return;
                seen.insert(key);Entry e;e.path=clean;e.directory=true;job->push(e);
            };
            add(QDir::homePath());
            for(const auto& path:shortcuts){if(job->cancel)break;add(path);}
            if(!job->cancel)for(const auto& drive:QDir::drives())add(drive.absoluteFilePath());
#ifdef Q_OS_LINUX
            QSet<QByteArray> devices;
            // Avoid bind mounts of the root disk, service mounts and package
            // images. Explicit library shortcuts above remain available.
            devices.insert(QStorageInfo::root().device());
#endif
            if(!job->cancel)for(const auto& storage:QStorageInfo::mountedVolumes()){
                if(job->cancel)break;
                if(!storage.isValid()||!storage.isReady())continue;
#ifdef Q_OS_LINUX
                const auto type=storage.fileSystemType();const auto path=storage.rootPath();
                if(type=="tmpfs"||type=="devtmpfs"||type=="overlay"||type=="squashfs"||
                   path.startsWith("/usr/")||path.startsWith("/var/")||path.startsWith("/boot/")||
                   path.startsWith("/etc/")||(path.startsWith("/run/")&&!path.startsWith("/run/media/")))continue;
                if(!storage.device().isEmpty()&&devices.contains(storage.device()))continue;
                devices.insert(storage.device());
#endif
                add(storage.rootPath());
            }
        } else {
            const QFileInfo dir(directory);
            if(!dir.isDir()||!dir.isReadable())job->error=QStringLiteral("Папка недоступна.");
            else {
                QDirIterator it(directory,QDir::Files|QDir::Dirs|QDir::NoDotAndDotDot|QDir::Readable);
                int count=0;
                while(it.hasNext()&&!job->cancel){it.next();const auto f=it.fileInfo();if(f.isDir()||(suffixes.isEmpty()?supported(f.filePath()):suffixes.contains(f.suffix(),Qt::CaseInsensitive))) {if(++count>10000){job->error=QStringLiteral("Достигнут предел папки (10000).");break;}if(!job->push(makeEntry(f,suffixes.isEmpty())))break;}}
            }
        }
        job->done=true;
    };launch(job);startPoll();
}
void GameLibrary::browseArchive(const QString& path) {
    retire(browser_);browser_=std::make_shared<Job>();auto job=browser_;job->location=path;
    job->work=[job=job.get(),path]{
        QString error;const auto members=RomArchive::list(path,&error);job->error=error;
        for(const auto& m:members){Entry e{path,systemFor(m.name),m.size,false,m.index,m.name};if(!job->push(e))break;}
        job->done=true;
    };launch(job);startPoll();
}
void GameLibrary::validate(const QStringList& paths) {
    retire(validation_);validation_=std::make_shared<Job>();auto job=validation_;
    job->work=[job=job.get(),paths]{for(const auto& p:paths){if(job->cancel)break;if(!QFileInfo(p).isFile())job->missing.push_back(p);}job->done=true;};
    launch(job);startPoll();
}
void GameLibrary::refreshImages(){retire(pictures_);images_.clear();imageRequest_.clear();}
void GameLibrary::requestImages(const QStringList& paths,bool covers) {
    if(paths==imageRequest_&&covers==coverRequest_)return;
    if(covers!=coverRequest_)images_.clear();
    coverRequest_=covers;
    imageRequest_=paths;retire(pictures_);
    QStringList todo;for(const auto& path:paths.mid(0,12))if(!images_.contains(path))todo.push_back(path);
    if(todo.isEmpty())return;
    pictures_=std::make_shared<Job>();auto job=pictures_;
    QHash<QString,Media> requestedMedia;for(const auto& path:todo)requestedMedia.insert(path,media(path));
    const auto packs=packs_;const auto catalog=mediaCatalog_;const auto overrides=overrides_;
    job->work=[job=job.get(),todo,requestedMedia,packs,covers,catalog,overrides]{
    QHash<QString,QStringList> candidates;
    for(const auto& path:todo){if(job->cancel)break;auto data=requestedMedia.value(path);QStringList files;
        if(catalog&&!path.endsWith(".krs",Qt::CaseInsensitive)){
            auto resolved=catalog->resolve(path,makeEntry(QFileInfo(path)).system,job->cancel);
            if(job->cancel)break;
            if(!resolved.contentId.isEmpty()){
                job->contentIds.insert(identity(path),resolved.contentId);job->media.insert(identity(path),resolved.media);
                for(auto field:{&Media::name,&Media::description,&Media::cover,&Media::snapshot,&Media::year,&Media::publisher,&Media::developer,&Media::genre,&Media::region,&Media::players})
                    if(!(resolved.media.*field).isEmpty())data.*field=resolved.media.*field;
                auto custom=overrides.constFind(resolved.contentId);
                if(custom==overrides.cend())custom=overrides.constFind(identity(path));
                if(custom!=overrides.cend())for(auto field:{&Media::name,&Media::description,&Media::cover,&Media::snapshot,&Media::year,&Media::publisher,&Media::developer,&Media::genre,&Media::region,&Media::players})
                    if(!((*custom).*field).isNull())data.*field=(*custom).*field;
            }
        }
        files<<(covers?data.cover:data.snapshot);
        const QString system=makeEntry(QFileInfo(path)).system;QStringList systems;
        if(system=="Mega Drive"||system=="Firecore")systems<<"Sega - Mega Drive - Genesis";
        else if(system=="32X")systems<<"Sega - 32X";
        else if(system=="Sega CD")systems<<"Sega - Mega-CD - Sega CD";
        else if(system=="Master System")systems<<"Sega - Master System - Mark III";
        else if(system=="Game Gear")systems<<"Sega - Game Gear";
        else if(system=="SG-1000")systems<<"Sega - SG-1000";
        else if(system=="Sega Pico")systems<<"Sega - PICO";
        QString stem=QFileInfo(path).completeBaseName();stem.replace(QRegularExpression("[&*/:`<>?\\\"|]"),"_");
        QStringList kinds=covers?QStringList{"Named_Boxarts","Named_Snaps","Named_Titles"}:QStringList{"Named_Snaps","Named_Titles","Named_Boxarts"};
        if(!catalog||catalog->empty())for(const auto& pack:packs)for(const auto& system:systems){
            // A pack root or its single system folder is accepted, never cross-system fuzzy matching.
            QString base=QFileInfo(pack).fileName()==system?pack:QDir(pack).filePath(system);
            for(const auto& kind:kinds)for(const auto& ext:{".png",".jpg",".jpeg"})files<<QDir(base).filePath(kind+"/"+stem+ext);
        }
        files<<(covers?data.snapshot:data.cover);
        const auto automatic=job->media.value(identity(path));
        files<<(covers?automatic.cover:automatic.snapshot)<<(covers?automatic.snapshot:automatic.cover);
        if(path.endsWith(".krs",Qt::CaseInsensitive))files.prepend(path+".preview.png");
        const QFileInfo f(path);if(!catalog||catalog->empty())for(const auto& ext:{".png",".jpg",".jpeg"})files<<QDir(f.absolutePath()).filePath(f.completeBaseName()+ext);
        files.removeAll(QString());candidates.insert(path,files);
    }
    for(const auto& path:todo) {
        if(job->cancel)break;
        const QFileInfo f(path);QImage image;
        for(const auto& candidate:candidates.value(path)) {
            QImageReader reader(candidate);
            if(candidate==path+".preview.png" && (reader.text("stateModified").toLongLong()!=f.lastModified().toMSecsSinceEpoch()||reader.text("stateSize").toLongLong()!=f.size()))continue;
            const auto size=reader.size();if(!size.isValid()||size.width()>12000||size.height()>12000||qint64(size.width())*size.height()>16000000)continue;
            reader.setScaledSize(size.scaled(640,480,Qt::KeepAspectRatio));image=reader.read();if(!image.isNull())break;
        }
        QMutexLocker lock(&job->mutex);job->images.push_back({path,std::move(image)});
    }if(catalog)catalog->flush();
        job->done=true;};launch(job);startPoll();
}
void GameLibrary::remove(const QString& path) {
    const auto id=identity(path);missing_.insert(id);known_.remove(id);entries_.removeIf([&](const Entry& e){return identity(e.path)==id;});emit changed();
}
void GameLibrary::stopTransient(){if(metadata_){retire(metadata_);mediaConfigured_=false;}cancelScan();retire(browser_);retire(validation_);retire(pictures_);imageRequest_.clear();}
void GameLibrary::drain() {
    retired_.removeIf([](const auto& job){return bool(job->done);});
    launch(scan_);launch(browser_);launch(validation_);launch(pictures_);launch(metadata_);launch(previewWrites_);launch(mediaEdit_);
    if(metadata_&&metadata_->done){mediaCatalog_=std::move(metadata_->catalog);resolvedMedia_.clear();contentIds_.clear();media_=std::move(metadata_->media);overrides_=std::move(metadata_->overrides);const auto error=metadata_->error;stop(metadata_);images_.clear();imageRequest_.clear();emit changed();if(!error.isEmpty())emit scanFinished(false,error);}
    if(mediaEdit_&&mediaEdit_->done){
        for(auto it=mediaEdit_->overrides.cbegin();it!=mediaEdit_->overrides.cend();++it)overrides_.insert(it.key(),it.value());
        for(auto it=mediaEdit_->contentIds.cbegin();it!=mediaEdit_->contentIds.cend();++it)contentIds_.insert(it.key(),it.value());
        const auto error=mediaEdit_->error;stop(mediaEdit_);retire(pictures_);images_.clear();imageRequest_.clear();emit changed();if(!error.isEmpty())emit scanFinished(false,error);
    }
    if(previewWrites_&&previewWrites_->done){stop(previewWrites_);images_.clear();imageRequest_.clear();startPreviewWrites();emit imagesChanged();}
    if(scan_) {
        QVector<Entry> batch;{QMutexLocker lock(&scan_->mutex);batch.swap(scan_->pending);scan_->space.wakeAll();}
        for(auto& e:batch) {
            if(missing_.contains(identity(e.path)))continue;
            if(scan_->replace)scanned_.push_back(e);
            if(entries_.size()<MaxEntries&&!known_.contains(identity(e.path))){known_.insert(identity(e.path));entries_.push_back(std::move(e));}
        }
        if(!batch.isEmpty())emit changed();
        if(scan_->done) {
            bool empty;{QMutexLocker lock(&scan_->mutex);empty=scan_->pending.isEmpty();}if(empty){
                const bool cancelled=scan_->cancel;const QString error=scan_->error;
                if(scan_->replace&&!cancelled){deduplicated_=true;entries_=std::move(scanned_);known_.clear();for(const auto& e:entries_)known_.insert(identity(e.path));}
                scanned_.clear();stop(scan_);emit changed();emit scanFinished(cancelled,error);
            }
        }
    }
    if(browser_) {
        // Accumulate at most 10000 entries; no thousands of queued Qt signals.
        QVector<Entry> batch;{QMutexLocker lock(&browser_->mutex);batch.swap(browser_->pending);browser_->space.wakeAll();}
        if(!batch.isEmpty())emit browserReady(browser_->location,batch,{});
        if(browser_->done) {bool empty;{QMutexLocker lock(&browser_->mutex);empty=browser_->pending.isEmpty();}if(empty){const auto loc=browser_->location,err=browser_->error;stop(browser_);emit browserReady(loc,{},err);}}
    }
    if(validation_&&validation_->done){const auto missing=validation_->missing;stop(validation_);emit validated(missing);}
    if(pictures_) {
        const bool finished=pictures_->done;
        QVector<QPair<QString,QImage>> images;{QMutexLocker lock(&pictures_->mutex);images.swap(pictures_->images);}
        for(auto& pair:images){auto* image=new QImage(std::move(pair.second));images_.insert(pair.first,image);}
        if(!images.isEmpty())emit imagesChanged();
        if(finished){
            for(auto it=pictures_->media.cbegin();it!=pictures_->media.cend();++it)resolvedMedia_.insert(it.key(),it.value());
            for(auto it=pictures_->contentIds.cbegin();it!=pictures_->contentIds.cend();++it)contentIds_.insert(it.key(),it.value());
            if(resolvedMedia_.size()>MaxEntries){resolvedMedia_.clear();contentIds_.clear();}
            stop(pictures_);emit imagesChanged();
        }
    }
    if(!scan_&&!browser_&&!validation_&&!pictures_&&!metadata_&&!mediaEdit_&&!previewWrites_&&retired_.isEmpty())poll_.stop();
}

namespace {
QString resolvedMediaPath(const QString& path,const QDir& root){
    if(path.isEmpty())return {};
    if(path.startsWith("~/"))return QDir::home().absoluteFilePath(path.mid(2));
    return QDir::cleanPath(root.absoluteFilePath(QDir::fromNativeSeparators(path)));
}
QJsonObject mediaJson(const GameLibrary::Media& m){
    QJsonObject result;const QPair<QString,QString> fields[]={{"name",m.name},{"description",m.description},{"cover",m.cover},{"snapshot",m.snapshot},{"year",m.year},{"publisher",m.publisher},{"developer",m.developer},{"genre",m.genre},{"region",m.region},{"players",m.players}};
    for(const auto& field:fields)if(!field.second.isNull())result.insert(field.first,field.second);
    return result;
}
GameLibrary::Media mediaFromJson(const QJsonObject& o){return {o["name"].toString().left(256),o["description"].toString().left(4096),o["cover"].toString().left(4096),o["snapshot"].toString().left(4096),o["year"].toString().left(16),o["publisher"].toString().left(256),o["developer"].toString().left(256),o["genre"].toString().left(256),o["region"].toString().left(64),o["players"].toString().left(32)};}
}
GameLibrary::Media GameLibrary::media(const QString& path)const{
    const auto id=identity(path);auto result=media_.value(id);
    const auto resolved=resolvedMedia_.value(id);
    for(auto field:{&Media::name,&Media::description,&Media::cover,&Media::snapshot,&Media::year,&Media::publisher,&Media::developer,&Media::genre,&Media::region,&Media::players})
        if(!(resolved.*field).isEmpty())result.*field=resolved.*field;
    auto it=overrides_.constFind(contentIds_.value(id));if(it==overrides_.cend())it=overrides_.constFind(id);
    if(it!=overrides_.cend()){
        const auto& m=*it;if(!m.name.isNull())result.name=m.name;if(!m.description.isNull())result.description=m.description;
        if(!m.cover.isNull())result.cover=m.cover;
        if(!m.snapshot.isNull())result.snapshot=m.snapshot;
        if(!m.year.isNull())result.year=m.year;
        if(!m.publisher.isNull())result.publisher=m.publisher;
        if(!m.developer.isNull())result.developer=m.developer;
        if(!m.genre.isNull())result.genre=m.genre;
        if(!m.region.isNull())result.region=m.region;
        if(!m.players.isNull())result.players=m.players;
    }return result;
}
void GameLibrary::configureMedia(const QStringList& packs,const QStringList& lists,const QStringList& roots){
    if(mediaConfigured_&&packs_==packs&&lists_==lists&&romRoots_==roots&&mediaLanguage_==Localization::currentLanguage())return;
    mediaLanguage_=Localization::currentLanguage();
    packs_=packs.mid(0,32);lists_=lists.mid(0,32);romRoots_=roots.mid(0,32);mediaConfigured_=true;retire(metadata_);retire(pictures_);images_.clear();imageRequest_.clear();
    metadata_=std::make_shared<Job>();auto job=metadata_;const QString overrides=cachePath_+".media";const QString mediaCache=cachePath_+".hashes";const auto language=Localization::currentLanguage();
    job->work=[job=job.get(),lists=lists_,roots=romRoots_,packs=packs_,overrides,mediaCache,language]()mutable{
        job->catalog=LibraryMediaCatalog::load(packs,mediaCache,language,job->cancel,job->error);
        // A common media folder may carry an explicit-path gamelist beside the packs.
        for(const auto& pack:packs){const auto list=QDir(pack).filePath("gamelist.xml");if(QFileInfo::exists(list)&&!lists.contains(list)&&lists.size()<32){while(roots.size()<lists.size())roots<<QFileInfo(lists[roots.size()]).absolutePath();lists<<list;roots<<pack;}}
        QSet<QString> ambiguous;qint64 textBytes=0;
        for(int source=0;source<lists.size()&&!job->cancel&&textBytes<=16*1024*1024;++source){
            QFile file(lists[source]);if(!file.open(QIODevice::ReadOnly)||file.size()>32*1024*1024){job->error=QStringLiteral("Не удалось прочитать gamelist.xml.");continue;}
            const QDir root(roots.value(source,QFileInfo(lists[source]).absolutePath()));
            QXmlStreamReader xml(&file);xml.setEntityExpansionLimit(1024);
            while(!xml.atEnd()&&!job->cancel&&job->media.size()<MaxEntries){xml.readNext();
                if(xml.isDTD()){xml.raiseError(QStringLiteral("DTD is not supported"));break;}
                if(!xml.isStartElement()||xml.name()!=QStringLiteral("game"))continue;
                QHash<QString,QString> values;
                while(xml.readNextStartElement()){
                    const auto name=xml.name().toString();
                    if(QStringList{"path","name","desc","image","thumbnail","releasedate","publisher","developer","genre","region","players"}.contains(name))values.insert(name,xml.readElementText().left(4096));else xml.skipCurrentElement();
                    if(job->cancel)break;
                }
                const auto path=resolvedMediaPath(values.value("path"),root);if(path.isEmpty())continue;const auto id=identity(path);
                if(job->media.contains(id)){ambiguous.insert(id);job->media.remove(id);continue;}if(ambiguous.contains(id))continue;
                Media m;m.name=values.value("name").left(256);m.description=values.value("desc");
                m.snapshot=resolvedMediaPath(values.value("image"),root);m.cover=resolvedMediaPath(values.value("thumbnail"),root);
                m.year=values.value("releasedate").left(4);m.publisher=values.value("publisher").left(256);m.developer=values.value("developer").left(256);m.genre=values.value("genre").left(256);m.region=values.value("region").left(64);m.players=values.value("players").left(32);textBytes+=2*(id.size()+m.name.size()+m.description.size()+m.snapshot.size()+m.cover.size()+m.publisher.size()+m.developer.size()+m.genre.size()+m.region.size()+m.players.size());if(textBytes>16*1024*1024)break;job->media.insert(id,m);
            }
            if(xml.hasError()){job->error=QStringLiteral("Повреждён gamelist.xml: %1").arg(xml.errorString());job->media.clear();break;}
        }
        QDir dir(overrides);int count=0;
        QDirIterator files(dir.absolutePath(),{"*.json"},QDir::Files);qint64 overrideBytes=0;
        while(files.hasNext()){if(job->cancel||count++>=MaxEntries||overrideBytes>=16*1024*1024)break;
            QFile file(files.next());if(!file.open(QIODevice::ReadOnly)||file.size()>32*1024)continue;overrideBytes+=file.size();
            const auto o=QJsonDocument::fromJson(file.readAll()).object();const auto path=o["path"].toString();const auto hash=o["contentId"].toString();if(!hash.isEmpty())job->overrides.insert(hash,mediaFromJson(o));else if(!path.isEmpty())job->overrides.insert(identity(path),mediaFromJson(o));
        }
        job->done=true;
    };launch(job);startPoll();
}
void GameLibrary::setMedia(const QString& path,const Media& value){
    // Identification and atomic override writes also belong to a worker.
    retire(mediaEdit_);mediaEdit_=std::make_shared<Job>();auto job=mediaEdit_;
    const auto catalog=mediaCatalog_;const auto cache=cachePath_;const auto existing=overrides_;
    job->work=[job=job.get(),path,value,catalog,cache,existing]{
        QString content;
        if(content.isEmpty()&&catalog)content=catalog->resolve(path,makeEntry(QFileInfo(path)).system,job->cancel).contentId;
        if(job->cancel){job->done=true;return;}
        const auto id=content.isEmpty()?identity(path):content;QDir dir(cache+".media");
        QDir().mkpath(dir.absolutePath());QSaveFile file(dir.filePath(QString::fromLatin1(QCryptographicHash::hash(id.toUtf8(),QCryptographicHash::Sha256).toHex())+".json"));
        auto merged=existing.value(id,existing.value(identity(path)));
        for(auto field:{&Media::name,&Media::description,&Media::cover,&Media::snapshot,&Media::year,&Media::publisher,&Media::developer,&Media::genre,&Media::region,&Media::players})
            if(!(value.*field).isNull())merged.*field=value.*field;
        auto object=mediaJson(merged);object.insert("path",identity(path));object.insert("contentId",content);const auto bytes=QJsonDocument(object).toJson(QJsonDocument::Compact);
        if(bytes.size()<=32*1024&&file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit()){
            job->overrides.insert(id,merged);if(!content.isEmpty())job->contentIds.insert(identity(path),content);
        }else job->error=QStringLiteral("Не удалось сохранить оформление игры.");
        if(catalog)catalog->flush();
        job->done=true;
    };launch(job);startPoll();
}
void GameLibrary::savePreview(const QString& path,const QImage& image,double aspect,qint64 modified,qint64 size){
    if(path.isEmpty()||image.isNull())return;
    if(pendingPreviews_.size()>=10&&!pendingPreviews_.contains(path))pendingPreviews_.erase(pendingPreviews_.begin());
    pendingPreviews_.insert(path,{path,image,aspect,modified,size});startPreviewWrites();
}
void GameLibrary::startPreviewWrites(){
    if(previewWrites_||pendingPreviews_.isEmpty())return;
    const auto batch=std::move(pendingPreviews_);pendingPreviews_.clear();previewWrites_=std::make_shared<Job>();auto job=previewWrites_;
    job->work=[job=job.get(),batch]{for(const auto& item:batch){if(job->cancel)break;
        const QSize target=QSize(int(240*std::clamp(item.aspect,0.5,3.0)),240).boundedTo(QSize(640,240));
        QImage thumb=item.image.scaled(target,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
        thumb.setText("stateModified",QString::number(item.modified));thumb.setText("stateSize",QString::number(item.size));
        QSaveFile file(item.path+".preview.png");if(file.open(QIODevice::WriteOnly)&&thumb.save(&file,"PNG"))file.commit();
    }job->done=true;};launch(job);startPoll();
}
