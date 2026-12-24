#pragma once
#include "GameLibrary.h"
#include <QMutex>
#include <atomic>

// Offline, worker-only import/resolution. Never consults a ROM's display name.
class LibraryMediaCatalog final {
public:
    struct Fingerprint { QString sha1, crc; qint64 size=0; QString system; };
    struct Result { QString contentId; GameLibrary::Media media; };
    static std::shared_ptr<LibraryMediaCatalog> load(const QStringList& roots,
        const QString& cachePath, const QString& language, const std::atomic_bool& cancel, QString& error, const QStringList& disabled={});
    Result resolve(const QString& path, const QString& system, const std::atomic_bool& cancel);
    GameLibrary::Media lookup(const Fingerprint&, const QString& system) const;
    QHash<QString,QString> cachedRegions() const;
    void flush();
    const QVector<GameLibrary::MediaSource>& sources() const { return sources_; }
    bool allowFilenameFallback() const { return !hasUserIndex_; }
private:
    struct Pack { QString system; QHash<QString,GameLibrary::Media> games;
        QHash<QString,QString> checksums,names; };
    struct Release { QString name,system,region; qint64 size=0; bool bundled=false; };
    bool hasUserIndex_=false;
    QVector<Pack> packs_;
    QVector<GameLibrary::MediaSource> sources_;
    QHash<QString,Release> releases_;
    QHash<QString,GameLibrary::Media> launchbox_;
    QHash<QString,QString> launchboxNames_;
    struct Art {QString path,region,title;bool cover=false;};
    QHash<QString,QVector<Art>> artwork_;
    QString cachePath_;
    struct Cached { QString stamp; Fingerprint value; };
    QHash<QString,Cached> hashes_;
    QMutex mutex_;
    bool dirty_=false;
    qint64 flushed_=0;
};
