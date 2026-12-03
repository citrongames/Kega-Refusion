#pragma once
#include "TasTypes.h"
#include "TasInputEditor.h"
#include "TasPlayback.h"
#include <QThreadPool>
#include <future>
#include <optional>
class LibretroHost;
class MovieSession;

// Command/document owner on the emulation worker. File jobs own their snapshots;
// GUI receives only a bounded visible range and status, never a live document.
class TasController final {
public:
    TasController(LibretroHost& host,MovieSession& movie,const QString& directory={});
    ~TasController();
    bool command(const TasCommand& command,QString& error);
    bool tick(QString& error); // true if status/view changed
    bool beforeFrame(const MovieInput& live,QString& error,MovieInput* applied=nullptr);
    void afterFrame();
    bool active() const { return playback_.active(); }
    bool wantsTimeline() const {return playback_.wantsTimeline();}
    void rememberTimeline(const QByteArray& data){playback_.rememberTimeline(data);}
    QByteArray timelineAtCursor() const {return playback_.timelineAtCursor();}
    bool busy() const { return file_.has_value(); }
    TasPlayback::Status playbackStatus() const { return playback_.status(); }
    bool seeking() const { return playback_.status().seeking; }
    bool playing() const { return playing_; }
    bool recording() const { return recording_; }
    bool dirty() const { return dirty_; }
    bool close(QString& error,bool unload=false);
    TasSnapshot snapshot() const;
private:
    bool start(QString& error);
    void stopTransport();
    bool edited(QString& error);
    struct FileResult { MovieTape tape; std::unique_ptr<TasInputEditor> project; quint64 cursor=0; QString error; };
    struct FileJob { std::future<FileResult> result; TasCommand::Kind kind; QString path; quint64 revision=0; };
    LibretroHost& host_;
    MovieSession& movie_;
    TasInputEditor input_;
    TasPlayback playback_;
    std::vector<TasInputEditor::Span> clipboard_;
    QThreadPool pool_;
    std::optional<FileJob> file_;
    quint64 first_=0,viewRequest_=0;
    unsigned rows_=128,recordPlayers_=1;
    bool playing_=false,recording_=false,dirty_=false;
    QString path_,directory_;
    quint64 changes_=1,autoRevision_=0;
    std::chrono::steady_clock::time_point nextAutosave_;
};
