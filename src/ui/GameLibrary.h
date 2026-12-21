#pragma once
#include <QObject>
#include <QVector>
#include <QStringList>
#include <QImage>
#include <QCache>
#include <QTimer>
#include <QThreadPool>
#include <QSet>
#include <memory>
class QThread;
class LibraryMediaCatalog;
// UI-side catalog. All discovery, cache and image I/O belongs to cancellable jobs.
class GameLibrary final : public QObject {
    Q_OBJECT
public:
    struct Entry { QString path, system; qint64 size=0; bool directory=false; int member=-1; QString memberName; bool parent=false; };
    static constexpr int MaxEntries=50000;
    static QString identity(QString path);
    static bool supported(const QString& path);
    static QString systemFor(const QString& path);
    static QString title(const Entry& entry);
    explicit GameLibrary(QString cachePath, QObject* parent=nullptr);
    ~GameLibrary() override;
    void load(const QStringList& roots = {});
    void scan(const QStringList& roots);
    void cancelScan();
    void browse(const QString& directory, const QStringList& suffixes = {}, const QStringList& shortcuts = {});
    void browseArchive(const QString& path);
    void validate(const QStringList& paths);
    void stopTransient();
    struct Media { QString name,description,cover,snapshot,year,publisher,developer,genre,region,players; };
    struct MediaSource {
        enum Kind { Root, MisterCovers, MisterSnapshots, Covers, Snapshots, Metadata, Identification };
        Kind kind=Root;
        QString path, system, error;
        int records=0, images=0;
        bool enabled=true;
    };
    void configureMedia(const QStringList& packs, bool force=false, const QStringList& disabled={});
    QVector<MediaSource> mediaSources() const;
    bool mediaLoading() const { return bool(metadata_); }
    Media media(const QString& path) const;
    void setMedia(const QString& path,const Media& value);
    void requestImages(const QStringList& paths, bool covers=false);
    void refreshImages();
    void setImageLimit(int count) { images_.setMaxCost(qMax(12,count)); }
    void savePreview(const QString& path,const QImage& image,double aspect,qint64 modified,qint64 size);

    const QImage* image(const QString& path) const { return images_.object(path); }
    const QVector<Entry>& entries() const { return entries_; }
    bool busy() const;
    bool browsing() const;
    bool idle() const { return !poll_.isActive() && workers_.activeThreadCount()==0; }
    void remove(const QString& path);
signals:
    void changed();
    void scanFinished(bool cancelled, const QString& error, bool rescanned = false);
    void browserReady(const QString& directory, const QVector<GameLibrary::Entry>& entries, const QString& error);
    void validated(const QStringList& missing);
    void imagesChanged();
    void mediaSourcesChanged();
private:
    struct Job;
    QString cachePath_;
    QHash<QString,Media> overrides_,resolvedMedia_;
    QHash<QString,QString> contentIds_;
    std::shared_ptr<LibraryMediaCatalog> mediaCatalog_;
    QStringList packs_, disabledMediaSources_;
    QString mediaLanguage_;
    bool mediaConfigured_=false;
    std::shared_ptr<Job> metadata_,previewWrites_,mediaEdit_;
    struct Preview { QString path;QImage image;double aspect; qint64 modified,size; };
    QHash<QString,Preview> pendingPreviews_;
    void startPreviewWrites();
    QVector<Entry> entries_, scanned_;
    QSet<QString> known_, missing_;
    bool loaded_=false;
    std::shared_ptr<Job> scan_, browser_, validation_, pictures_;
    QTimer poll_;
    QThreadPool workers_;
    QVector<std::shared_ptr<Job>> retired_;
    void retire(std::shared_ptr<Job>& job);
    void launch(const std::shared_ptr<Job>& job);
    QCache<QString,QImage> images_{24};
    QStringList imageRequest_;
    bool coverRequest_=false;
    void drain();
    void startPoll();
    static void stop(std::shared_ptr<Job>& job);
};
