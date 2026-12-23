#include "AndroidStorage.h"
#include <QtCore/private/qabstractfileengine_p.h>
#include <QCache>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include "core/DataFolders.h"
#include <QJniObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QSettings>
#include <QTemporaryFile>
#include <unistd.h>

namespace {
constexpr auto activity = "io/github/citrongames/kegarefusion/KegaActivity";
const QString prefix = QStringLiteral("/KegaDocuments/");
struct Node {
    QString uri;
    bool directory = false;
    qint64 size = -1;
    qint64 modified = 0;
};
using Directory = QHash<QString,Node>;
struct Cached {
    Directory files;
    qint64 at;
};
QMutex lock;
QHash<QString,Node> roots;
QCache<QString,Cached> cache(64000);

bool validName(const QString& name) {
    return !name.isEmpty() && name != "." && name != ".." && !name.contains('/')
        && !name.contains('\\') && !name.contains(QChar::Null);
}
int descriptor(const QString& uri) {
    QJniObject context(QNativeInterface::QAndroidApplication::context());
    return QJniObject::callStaticMethod<jint>(activity,"openRead",
        "(Landroid/content/Context;Ljava/lang/String;)I",context.object(),
        QJniObject::fromString(uri).object());
}
Directory query(const Node& node,bool children) {
    if (node.uri.isEmpty()) return {};
    QJniObject context(QNativeInterface::QAndroidApplication::context());
    const QString json = QJniObject::callStaticObjectMethod(activity,"entries",
        "(Landroid/content/Context;Ljava/lang/String;ZZ)Ljava/lang/String;",context.object(),
        QJniObject::fromString(node.uri).object(),jboolean(node.directory),jboolean(children)).toString();
    Directory result;
    const auto list = QJsonDocument::fromJson(json.toUtf8()).array();
    for (const auto& item : list) {
        const auto row = item.toArray();
        const auto name = row.at(0).toString();
        if (!validName(name)) continue;
        result.insert(name,{row.at(1).toString(),row.at(2).toBool(),row.at(3).toInteger(-1),row.at(4).toInteger()});
    }
    return result;
}
Directory listing(const Node& node,bool children,bool refresh=false) {
    const QString key = (children ? "d" : "f") + node.uri;
    {
        QMutexLocker guard(&lock);
        if (!refresh) {
            auto* old = cache.object(key);
            if (old && QDateTime::currentMSecsSinceEpoch() - old->at < 30000) return old->files;
        }
    }
    auto files = query(node,children);
    QMutexLocker guard(&lock);
    cache.insert(key,new Cached{files,QDateTime::currentMSecsSinceEpoch()},1+files.size());
    return files;
}
Node resolve(const QString& path) {
    const auto idEnd = path.indexOf('/',prefix.size());
    if (idEnd < 0) return {};
    Node node;
    {
        QMutexLocker guard(&lock);
        node = roots.value(path.left(idEnd));
    }
    if (node.uri.isEmpty()) return {};
    const auto parts = path.mid(idEnd+1).split('/',Qt::SkipEmptyParts);
    if (parts.isEmpty() || parts.size() > 96) return {};
    node = listing(node,false).value(parts.first());
    for (int i=1;i<parts.size();++i) {
        if (!node.directory) return {};
        node = listing(node,true).value(parts[i]);
    }
    return node;
}

class DocumentIterator final : public QAbstractFileEngineIterator {
public:
    DocumentIterator(const QString& path,QDirListing::IteratorFlags flags,const QStringList& patterns,QStringList names)
        : QAbstractFileEngineIterator(path,flags,patterns), names_(std::move(names)) {}
    bool advance() override { return ++i_ < names_.size(); }
    QString currentFileName() const override { return names_.value(i_); }
private:
    QStringList names_;
    int i_ = -1;
};

class Engine final : public QAbstractFileEngine {
public:
    explicit Engine(const QString& path) : path_(QDir::cleanPath(path)) {}
    Node info() const {
        if (!resolved_) { node_=resolve(path_); resolved_=true; }
        return node_;
    }
    bool open(QIODevice::OpenMode mode,std::optional<QFile::Permissions>) override {
        if ((mode & QIODevice::WriteOnly) || info().uri.isEmpty() || info().directory) return false;
        int fd = descriptor(node_.uri);
        if (fd < 0) return false;
        if (lseek(fd,0,SEEK_SET) == -1) {
            // A stream-only provider can supply a cartridge, never spool a disc.
            if (node_.size > 32*1024*1024 || !spool_.open()) { ::close(fd); return false; }
            QFile source;
            if (!source.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)) { ::close(fd);return false; }
            char block[32768];
            for (;;) {
                const auto n=source.read(block,sizeof block);
                if (n==0) break;
                if (n<0 || spool_.pos()+n > 32*1024*1024 || spool_.write(block,n)!=n) return false;
            }
            if (!spool_.flush()) return false;
            fd = dup(spool_.handle());
            if (fd < 0) return false;
            lseek(fd,0,SEEK_SET);
        }
        if (file_.open(fd,mode|QIODevice::Unbuffered,QFile::AutoCloseHandle)) return true;
        ::close(fd);
        return false;
    }
    bool close() override { file_.close(); return true; }
    qint64 read(char* data,qint64 count) override { return file_.read(data,count); }
    bool seek(qint64 pos) override { return file_.seek(pos); }
    qint64 pos() const override { return file_.pos(); }
    int handle() const override { return file_.handle(); }
    qint64 size() const override {
        if (file_.isOpen()) return file_.size();
        auto n=info();
        if (n.size >= 0 || n.directory || n.uri.isEmpty()) return qMax(qint64(0),n.size);
        int fd=descriptor(n.uri);
        if (fd<0) return -1;
        const auto end=lseek(fd,0,SEEK_END);
        ::close(fd);
        return end;
    }
    bool caseSensitive() const override { return true; }
    bool isRelativePath() const override { return false; }
    FileFlags fileFlags(FileFlags mask) const override {
        const Node n=info();
        if (n.uri.isEmpty()) return {};
        return mask & (ExistsFlag|ReadOwnerPerm|ReadUserPerm|(n.directory ? DirectoryType : FileType));
    }
    QDateTime fileTime(QFile::FileTime) const override { return QDateTime::fromMSecsSinceEpoch(info().modified); }
    QString fileName(FileName type) const override {
        switch(type) {
        case BaseName: return path_.section('/',-1);
        case PathName: case AbsolutePathName: case CanonicalPathName: return path_.left(path_.lastIndexOf('/'));
        case CanonicalName: case AbsoluteName: case DefaultName: return path_;
        default: return {};
        }
    }
    IteratorUniquePtr beginEntryList(const QString& path,QDirListing::IteratorFlags flags,
                                     const QStringList& patterns) override {
        // QDirIterator reuses the parent engine for nested directories.
        const Node directory = path==path_ ? info() : resolve(QDir::cleanPath(path));
        return std::make_unique<DocumentIterator>(path,flags,patterns,
            directory.directory ? listing(directory,true,true).keys() : QStringList{});
    }
private:
    QString path_;
    mutable Node node_;
    mutable bool resolved_ = false;
    QFile file_;
    QTemporaryFile spool_;
};

class Handler final : public QAbstractFileEngineHandler {
    std::unique_ptr<QAbstractFileEngine> create(const QString& path) const override {
        if (!path.startsWith(prefix)) return {};
        return std::make_unique<Engine>(path);
    }
};
}

void AndroidStorage::trimCache(bool small) {
    QMutexLocker guard(&lock);
    cache.clear();
    // A single provider directory may contain up to 50000 items. Keep it
    // cacheable even on a small device to avoid querying it once per file.
    cache.setMaxCost(small ? 50001 : 64000);
}

void AndroidStorage::initialize(QSettings& settings) {
    static Handler handler;
    const auto data=QFileInfo(settings.fileName()).absolutePath();
    for (const auto& category:DataFolders::categories()) {
        const auto path=DataFolders::path(data,category);
        // Persisted document trees are read-only and are mounted below.
        if (!path.startsWith(prefix)) QDir().mkpath(path);
    }
    if (settings.value("android/samples").toString()!=QCoreApplication::applicationVersion()) {
        for (QString folder:{QStringLiteral("scripts"),QStringLiteral("shaders")}) {
            const auto root="assets:/"+folder;
            QDirIterator entries(root,QDir::Files,QDirIterator::Subdirectories);
            while(entries.hasNext()) {
                const auto source=entries.next();
                const auto dest=DataFolders::path(data,folder)+source.mid(root.size());
                QDir().mkpath(QFileInfo(dest).absolutePath());
                if (!QFile::exists(dest)) QFile::copy(source,dest);
            }
        }
        settings.setValue("android/samples",QCoreApplication::applicationVersion());
    }
    QMutexLocker guard(&lock);
    settings.beginGroup("android/documents");
    for (const auto& key : settings.childKeys()) {
        auto parts = settings.value(key).toStringList();
        if (parts.size()==2) roots[prefix+key]={parts[0],parts[1]=="1"};
    }
    settings.endGroup();
}

QString AndroidStorage::mount(QSettings& settings,const QString& uri,const QString& name,bool tree) {
    if (!uri.startsWith("content://") || !validName(name)) return {};
    const QString key = QString::fromLatin1(QCryptographicHash::hash(uri.toUtf8(),QCryptographicHash::Sha256).toHex());
    settings.setValue("android/documents/"+key,QStringList{uri,tree ? "1" : "0"});
    QMutexLocker guard(&lock);
    roots[prefix+key]={uri,tree};
    cache.clear();
    return prefix+key+'/'+name;
}

// The MMI decoder uses FILE* for random access, including sibling data files.
extern "C" FILE* kega_android_open_media(const char* path) {
    if (!path) return nullptr;
    QString file=QString::fromUtf8(path);
    if (!file.startsWith(prefix)) return fopen(path,"rb");
    const auto node=resolve(QDir::cleanPath(file));
    if (node.uri.isEmpty() || node.directory) return nullptr;
    const int fd=descriptor(node.uri);
    if (fd<0) return nullptr;
    FILE* stream=fdopen(fd,"rb");
    if (!stream) ::close(fd);
    return stream;
}
