#pragma once
#include "StatePatch.h"
#include <QImage>
#include <QJsonObject>
#include <QString>
#include <map>
class LibretroHost;
class MovieSession;
class TasInputEditor;

// Emulation-thread seek scheduler, using the existing MovieSession player.
// This object never owns/runs another core or thread. The owner calls advance()
// between command-queue polls and publishes only the returned stable boundary.
// Ordinary play never services this class or captures its checkpoints. Stop normal rewind while
// active; never pass seek frames to audio, video, achievements or Lua callbacks.
class TasPlayback final {
public:
    enum class Result { Idle, Working, Complete, Cancelled, Failed };
    struct Status {
        bool active = false, seeking = false, frameValid = false;
        quint64 position = 0, target = 0, revision = 0, request = 0;
        qsizetype cacheBytes = 0;
        size_t checkpoints = 0;
        quint64 calculatedThrough = 0; // Inputs [0, boundary) already executed for this revision.
    };
    TasPlayback(LibretroHost& host, MovieSession& movie, TasInputEditor& input,
                qsizetype cacheLimit = 64*1024*1024, quint64 checkpointInterval = 60);
    ~TasPlayback();
    TasPlayback(const TasPlayback&) = delete;
    TasPlayback& operator=(const TasPlayback&) = delete;
    bool open(QString& error);
    bool close(QString& error, bool unload = false);
    bool seek(quint64 frame, QString& error);
    Result advance(QString& error, unsigned frameBudget = 32, qint64 timeBudgetMs = 8);
    // Cancellation lands on the last completely executed/rendered slice boundary.
    bool cancel(QString& error);
    void observeFrame();
    bool active() const {return active_;}
    bool wantsTimeline() const;
    void rememberTimeline(const QByteArray& data);
    QByteArray timelineAtCursor() const;
    Status status() const;
    void setCacheLimit(qsizetype bytes);
private:
    struct Checkpoint { StatePatch state; QByteArray timeline; };
    bool synchronize(QString& error);
    bool restoreAtOrBefore(quint64 frame, QString& error);
    void captureCheckpoint();
    void trimCache(quint64 focus);
    void erase(std::map<quint64,Checkpoint>::iterator it);
    void clearCache();
    LibretroHost& host_;
    MovieSession& movie_;
    TasInputEditor& input_;
    QByteArray initial_;
    QJsonObject metadata_;
    std::map<quint64,Checkpoint> cache_;
    qsizetype limit_, bytes_ = 0;
    quint64 interval_, revision_ = 0, target_ = 0, request_ = 0;
    quint64 calculatedThrough_ = 0; // Independent of checkpoint eviction.
    double millisecondsPerFrame_ = 0;
    bool active_ = false, seeking_ = false, frameValid_ = false;
};
