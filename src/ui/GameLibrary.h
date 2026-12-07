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
    void load();
    void scan(const QStringList& roots);
    void cancelScan();
    void browse(const QString& directory, const QStringList& suffixes = {}, const QStringList& shortcuts = {});
    void browseArchive(const QString& path);
    void validate(const QStringList& paths);
    void stopTransient();
    void requestImages(const QStringList& paths);
    const QImage* image(const QString& path) const { return images_.object(path); }
    const QVector<Entry>& entries() const { return entries_; }
    bool busy() const;
    bool browsing() const;
    bool idle() const { return !poll_.isActive() && workers_.activeThreadCount()==0; }
    void remove(const QString& path);
signals:
    void changed();
    void scanFinished(bool cancelled, const QString& error);
    void browserReady(const QString& directory, const QVector<GameLibrary::Entry>& entries, const QString& error);
    void validated(const QStringList& missing);
    void imagesChanged();
private:
    struct Job;
    QString cachePath_;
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
    void drain();
    void startPoll();
    static void stop(std::shared_ptr<Job>& job);
};
