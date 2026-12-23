#include "i18n/Localization.h"
#include "EmulationSession.h"
#include "TasController.h"
#include "script/ScriptRuntime.h"
#include "LibretroHost.h"
#include "CheatSearch.h"
#include "DataFolders.h"
#include "net/NetplayTimeline.h"
#include "net/NetRollbackSession.h"
#include <QJsonDocument>
#include <QJsonArray>
#include <QBuffer>
#include <QImageReader>
#include "MovieSession.h"
#include "MovieFileTask.h"
#include "VideoRecorder.h"
#include "AchievementsClient.h"
#include <QtEndian>
#include "RewindBuffer.h"
#include "RewindAudio.h"
#include "ScriptStateEnvelope.h"
#include "FramePacer.h"
#ifdef Q_OS_WIN
#include "DisplayPacer.h"
#endif
#ifdef Q_OS_ANDROID
#include "android/FrameCpus.h"
#include "android/FramePresentation.h"
#endif
#include "PerformanceMetrics.h"
#include "VideoFrameGeometry.h"
#include <QPainter>
#include <cstring>
#include <QFileInfo>
#include <QDir>
#include <QStringDecoder>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <future>
#include <system_error>
#include <thread>
#include <utility>

namespace {
struct MovieFileResult {
    QString path, error;
    std::optional<MovieTape> tape;
};

#ifdef KEGA_LUA_MOVIE_TESTS
void delayMovieFileOperationForTest() {
    const int delay = qEnvironmentVariableIntValue("KEGA_TEST_MOVIE_FILE_DELAY_MS");
    if (delay > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay));
}
#endif

MovieFileResult prepareScriptMovie(const QString& dataPath, const QByteArray& name, bool load) {
    MovieFileResult result;
    QStringDecoder decoder(QStringDecoder::Utf8,QStringConverter::Flag::Stateless);
    QString fileName = decoder.decode(name);
    const QString stem = fileName.section('.', 0, 0).toUpper();
    if (decoder.hasError() || stem.isEmpty() || fileName != fileName.trimmed() ||
        fileName.endsWith('.') || stem.endsWith(' ') ||
        stem == QLatin1String("CON") || stem == QLatin1String("PRN") ||
        stem == QLatin1String("AUX") || stem == QLatin1String("NUL") ||
        (stem.size() == 4 && stem.back().isDigit() &&
         (stem.startsWith(QLatin1String("COM")) || stem.startsWith(QLatin1String("LPT")))) ||
        std::any_of(fileName.cbegin(), fileName.cend(), [](QChar c) {
            return c.unicode() < 32 || QStringView(u"<>:\"/\\|?*").contains(c);
        })) {
        result.error = QStringLiteral("Expected a valid movie filename in the Movies folder");
        return result;
    }
    if (!fileName.endsWith(QLatin1String(".krm"), Qt::CaseInsensitive)) fileName += QLatin1String(".krm");
    const QString folder = DataFolders::path(dataPath, QStringLiteral("movies"));
    if (!load && !QDir().mkpath(folder)) {
        result.error = QStringLiteral("Could not create the Movies folder");
        return result;
    }
    const QString physical = QDir(folder).canonicalPath();
    if (physical.isEmpty()) {
        result.error = QStringLiteral("Movies folder is unavailable");
        return result;
    }
    result.path = QDir(physical).filePath(fileName);
    const QFileInfo file(result.path);
    if (file.isSymLink() || (load && !file.isFile())) {
        result.error = QStringLiteral("Expected a regular movie file in the Movies folder");
    } else if (!load && file.exists()) {
        result.error = QStringLiteral("Choose a new movie filename");
    } else if (load) {
        result.tape.emplace();
        result.tape->load(result.path, result.error);
    }
    return result;
}

// Device playback follows the chosen speed. Keep fractional sample position
// across video frames; the recorder continues to consume the original core PCM.
class PlaybackResampler {
public:
    QByteArray convert(const QByteArray& pcm, int percent) {
        const qsizetype count = pcm.size() / 4;
        if (!count) return {};
        const qsizetype outputs = (count * 100 - phase_ + percent - 1) / percent;
        QByteArray result(outputs * 4,Qt::Uninitialized);
        char* out = result.data();
        for (qsizetype i = 0; i < count; ++i) {
            std::array<qint16,2> next;
            std::memcpy(next.data(),pcm.constData()+4*i,4);
            if (!started_) { previous_ = next; started_ = true; }
            while (phase_ < 100) {
                std::array<qint16,2> sample;
                for (int ch = 0; ch < 2; ++ch)
                    sample[ch] = qint16(previous_[ch] + (next[ch]-previous_[ch])*phase_/100);
                std::memcpy(out,sample.data(),4);
                out += 4;
                phase_ += percent;
            }
            phase_ -= 100;
            previous_ = next;
        }
        return result;
    }
private:
    std::array<qint16,2> previous_{};
    int phase_ = 0;
    bool started_ = false;
};

constexpr int LinkPreviewBytes = 48;
struct LinkPreviewGeometry {
    QSize size[2], native[2];
    double aspect[2]{};
};
bool linkPreviewGeometry(const QByteArray& bytes, LinkPreviewGeometry& geometry) {
    if(bytes.size()!=LinkPreviewBytes)return false;
    for(int i=0;i<2;++i) {
        const char* data=bytes.constData()+24*i;
        geometry.size[i]=QSize(qFromBigEndian<quint32>(data),qFromBigEndian<quint32>(data+4));
        geometry.native[i]=QSize(qFromBigEndian<quint32>(data+8),qFromBigEndian<quint32>(data+12));
        const quint64 bits=qFromBigEndian<quint64>(data+16);
        std::memcpy(&geometry.aspect[i],&bits,sizeof(bits));
        if(!VideoFrameGeometry::validSize(geometry.size[i]) || !VideoFrameGeometry::validSize(geometry.native[i]) ||
            !std::isfinite(geometry.aspect[i]) || geometry.aspect[i]<=0 || geometry.aspect[i]>8)return false;
    }
    return geometry.size[0].height()+geometry.size[1].height()<=4096;
}
QImage combineLinkPreview(const QImage& first,double firstAspect,const QImage& second,double secondAspect,QByteArray& geometry) {
    geometry.clear();
    if(first.isNull() || second.isNull())return {};
    QImage combined(std::max(first.width(),second.width()),first.height()+second.height(),QImage::Format_RGB32);
    if(combined.isNull() || combined.sizeInBytes()>64*1024*1024)return {};
    combined.fill(Qt::black);
    { QPainter painter(&combined);painter.drawImage(0,0,first);painter.drawImage(0,first.height(),second); }
    geometry.resize(LinkPreviewBytes);
    const QImage* frames[]={&first,&second};
    const double aspects[]={firstAspect,secondAspect};
    for(int i=0;i<2;++i) {
        char* data=geometry.data()+24*i;
        const auto native=VideoFrameGeometry::nativeSize(*frames[i]);
        qToBigEndian(quint32(frames[i]->width()),data);qToBigEndian(quint32(frames[i]->height()),data+4);
        qToBigEndian(quint32(native.width()),data+8);qToBigEndian(quint32(native.height()),data+12);
        quint64 bits;std::memcpy(&bits,&aspects[i],sizeof(bits));qToBigEndian(bits,data+16);
    }
    return combined;
}
QImage selectLinkPreview(const QImage& image,const QByteArray& bytes,int role,double& aspect) {
    if(bytes.isEmpty())return image;
    LinkPreviewGeometry geometry;
    if(!linkPreviewGeometry(bytes,geometry) || image.width()!=std::max(geometry.size[0].width(),geometry.size[1].width()) ||
        image.height()!=geometry.size[0].height()+geometry.size[1].height())return {};
    const int index=role==2?1:0;
    QImage selected=image.copy(QRect(QPoint(0,index?geometry.size[0].height():0),geometry.size[index]));
    VideoFrameGeometry::setNativeSize(selected,geometry.native[index]);aspect=geometry.aspect[index];return selected;
}
QByteArray encodeRewindPreview(const QImage& image,QByteArray& geometry) {
    QByteArray bytes;
    if(image.isNull())return bytes;
    { QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);image.save(&buffer,"PNG"); }
    if(bytes.size()<=60*1024)return bytes;
    QImage smaller;
    if(!geometry.isEmpty()) {
        double firstAspect=1,secondAspect=1;
        const auto first=selectLinkPreview(image,geometry,1,firstAspect),second=selectLinkPreview(image,geometry,2,secondAspect);
        auto firstSmall=first.scaled(160,120,Qt::KeepAspectRatio,Qt::FastTransformation);
        auto secondSmall=second.scaled(160,120,Qt::KeepAspectRatio,Qt::FastTransformation);
        VideoFrameGeometry::setNativeSize(firstSmall,VideoFrameGeometry::nativeSize(first));
        VideoFrameGeometry::setNativeSize(secondSmall,VideoFrameGeometry::nativeSize(second));
        smaller=combineLinkPreview(firstSmall,firstAspect,secondSmall,secondAspect,geometry);
    } else smaller=image.scaled(320,240,Qt::KeepAspectRatio,Qt::FastTransformation);
    bytes.clear();QBuffer buffer(&bytes);buffer.open(QIODevice::WriteOnly);smaller.save(&buffer,"JPEG",65);
    if(bytes.size()>60*1024)bytes.clear();
    return bytes;
}
}

EmulationSession::EmulationSession(QString corePath, QString dataPath, QObject* parent)
    : QThread(parent), corePath_(std::move(corePath)), dataPath_(std::move(dataPath)) {
    qRegisterMetaType<CheatList>(); qRegisterMetaType<AchievementsState>();
    qRegisterMetaType<AchievementNotice>(); qRegisterMetaType<AchievementHttpRequest>(); start();
}
EmulationSession::~EmulationSession() { shutdown(); }
bool EmulationSession::tasCommand(const TasCommand& request) {
    if(request.path.size()>4096 || request.first>MovieTape::MaxFrames || request.count>MovieTape::MaxFrames)return false;
    Command command{Type::Tas,{}};command.tas=std::make_shared<TasCommand>(request);
    std::lock_guard<std::mutex> lock(mutex_);
    if(!commands_.empty() && commands_.back().type==Type::Tas && commands_.back().tas &&
       commands_.back().tas->kind==request.kind && (request.kind==TasCommand::Rows || request.kind==TasCommand::Seek))
        commands_.pop_back();
    if(commands_.size()>=512)return false;
    commands_.push_back(std::move(command));return true;
}
bool EmulationSession::takeTasSnapshot(TasSnapshot& snapshot) {
    std::lock_guard<std::mutex> lock(tasMutex_);
    if(!tasSnapshotPending_)return false;
    snapshot=std::move(tasSnapshot_);tasSnapshot_={};tasSnapshotPending_=false;return true;
}
void EmulationSession::enqueue(Command command) {
    if(command.type==Type::Load&&networkMode_.load())emit networkGameLoading(command.path,command.value);
    if (networkMode_.load() && !command.networkAuthorized && networkShared(command.type)) {
        const auto packet=encodeNetworkCommand(command);
        if (packet.size()>Cheats::MaxFileBytes) {
            emit errorOccurred(Localization::text(QStringLiteral("Файл читов превышает 2 МиБ."))); return;
        }
        emit networkCommandRequested(packet); return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (command.type == Type::Cheats) {
        command.retainedCheatBytes = command.cheats.size()*qsizetype(sizeof(CheatEntry));
        for (const auto& entry:command.cheats)
            command.retainedCheatBytes += (entry.code.size()+entry.description.size())*qsizetype(sizeof(QChar));
    }
    // Coalesce adjacent complete edits only: never reorder a save across game loading.
    if ((command.type==Type::Cheats || command.type==Type::CheatSearch) &&
        !commands_.empty() && commands_.back().type==command.type) {
        queuedCheatBytes_ -= commands_.back().retainedCheatBytes;
        commands_.pop_back();
    }
    if (commands_.size()<2048 && queuedCheatBytes_+command.retainedCheatBytes <= 8*1024*1024) {
        queuedCheatBytes_ += command.retainedCheatBytes;
        commands_.push_back(std::move(command));
    }
}
void EmulationSession::coverageCommand(const DebugCoverageCommand& command) {
    std::lock_guard<std::mutex> lock(coverageMutex_);
    if (!coverageCommands_.empty() && command.kind==DebugCoverageCommand::Refresh &&
        coverageCommands_.back().kind==DebugCoverageCommand::Refresh) {
        coverageCommands_.back()=command;return;
    }
    if (coverageCommands_.size()>=32 && command.kind!=DebugCoverageCommand::Stop) return;
    if (command.kind==DebugCoverageCommand::Stop) {
        coverageCommands_.erase(std::remove_if(coverageCommands_.begin(),coverageCommands_.end(),
            [](const auto& pending) {
                return pending.kind==DebugCoverageCommand::Refresh ||
                       pending.kind==DebugCoverageCommand::Start ||
                       pending.kind==DebugCoverageCommand::Stop;
            }),coverageCommands_.end());
    }
    coverageCommands_.push_back(command);
    coverageRequested_.store(true);
}
bool EmulationSession::takeCoverageSnapshot(DebugCoverageSnapshot& snapshot) {
    std::lock_guard<std::mutex> lock(coverageMutex_);
    if (!coverageSnapshotPending_)return false;
    snapshot=std::move(coverageSnapshot_);coverageSnapshot_={};
    coverageSnapshotPending_=false;return true;
}
void EmulationSession::traceCommand(const DebugTraceCommand& command) {
    std::lock_guard<std::mutex> lock(traceMutex_);
    if (!traceCommands_.empty() && command.kind==DebugTraceCommand::Refresh &&
        traceCommands_.back().kind==DebugTraceCommand::Refresh) return;
    if (traceCommands_.size()>=32 && command.kind!=DebugTraceCommand::Stop) return;
    if (command.kind==DebugTraceCommand::Stop) {
        // Closing the viewer cancels pending activation/polls, not an explicit
        // export the user has already requested.
        traceCommands_.erase(std::remove_if(traceCommands_.begin(),traceCommands_.end(),
            [](const auto& pending) {
                return pending.kind==DebugTraceCommand::Refresh ||
                       pending.kind==DebugTraceCommand::Start ||
                       pending.kind==DebugTraceCommand::Stop;
            }),traceCommands_.end());
    }
    traceCommands_.push_back(command);
    traceRequested_.store(true);
}
bool EmulationSession::takeTraceSnapshot(DebugTraceSnapshot& snapshot) {
    std::lock_guard<std::mutex> lock(traceMutex_);
    if (!traceSnapshotPending_) return false;
    snapshot=std::move(traceSnapshot_);traceSnapshot_={};
    traceSnapshotPending_=false;return true;
}
void EmulationSession::debuggerCommand(const DebuggerCommand& command) {
    if (command.breakpoints.size()>128) return;
    std::lock_guard<std::mutex> lock(debuggerMutex_);
    if (!debuggerCommands_.empty() && debuggerCommands_.back().kind==command.kind &&
        (command.kind==DebuggerCommand::Refresh || command.kind==DebuggerCommand::Navigate ||
         command.kind==DebuggerCommand::Configure)) debuggerCommands_.back()=command;
    else if (debuggerCommands_.size()<64) debuggerCommands_.push_back(command);
}
bool EmulationSession::takeDebuggerSnapshot(DebuggerSnapshot& snapshot) {
    std::lock_guard<std::mutex> lock(debuggerMutex_);
    if (!debuggerSnapshotPending_) return false;
    snapshot=std::move(debuggerSnapshot_);debuggerSnapshot_={};
    debuggerSnapshotPending_=false;return true;
}
void EmulationSession::requestInspection(const DebugInspectionRequest& request) {
    // A single replaceable request, separate from gameplay/network commands.
    std::lock_guard<std::mutex> lock(inspectionMutex_);
    inspectionRequest_ = request;
    inspectionRequest_.parts &= 15u;
    inspectionRequest_.length = std::min(request.length,4096u);
    inspectionRequest_.watches.resize(std::min(inspectionRequest_.watches.size(), qsizetype(DebugWatchLimit)));
    inspectionRequest_.scriptWatches.resize(std::min(inspectionRequest_.scriptWatches.size(), qsizetype(DebugScriptWatchLimit)));
    inspectionRequested_.store(true);
    if (!request.parts) {
        inspectionSnapshot_ = {};
        inspectionSnapshotPending_ = false;
    }
}
bool EmulationSession::writeDebugMemory(const DebugMemoryWrite& request) {
    if (request.after.isEmpty() || request.after.size() > KR_INSPECT_MAX_WRITE ||
        request.before.size() != request.after.size()) return false;
    std::lock_guard<std::mutex> lock(inspectionMutex_);
    if (inspectionWrite_) return false;
    inspectionWrite_ = request;
    inspectionWriteRequested_.store(true);
    return true;
}
bool EmulationSession::takeInspection(DebugInspectionSnapshot& snapshot) {
    std::lock_guard<std::mutex> lock(inspectionMutex_);
    if (!inspectionSnapshotPending_) return false;
    snapshot = std::move(inspectionSnapshot_);
    inspectionSnapshot_ = {};
    inspectionSnapshotPending_ = false;
    return true;
}
void EmulationSession::loadGame(const QString& path, int archiveIndex, bool allowPatches) {
    Command command{Type::Load,path,archiveIndex}; command.allowPatches = allowPatches;
    enqueue(std::move(command));
}
void EmulationSession::loadGame(const QString& path, const RomArchive::Entry& archiveEntry, bool allowPatches) {
    Command command{Type::Load,path,archiveEntry.index,archiveEntry}; command.allowPatches = allowPatches;
    enqueue(std::move(command));
}
void EmulationSession::closeGame() { enqueue({Type::Close,{}}); }
void EmulationSession::setPaused(bool paused) { enqueue({Type::Pause,{},paused ? 1 : 0}); }
void EmulationSession::resetGame() { enqueue({Type::Reset,{}}); }
void EmulationSession::hardResetGame() { enqueue({Type::HardReset,{}}); }
void EmulationSession::changeDisc(const QString& path) { enqueue({Type::Disc,path}); }
void EmulationSession::selectDisc(int index) { enqueue({Type::DiscIndex,{},index}); }
void EmulationSession::setDiscEjected(bool ejected) { enqueue({Type::Eject,{},ejected ? 1 : 0}); }
void EmulationSession::setRegion(int region) { enqueue({Type::Region,{},region}); }
void EmulationSession::setDebugMasks(quint32 video, quint64 audio) {
    Command command{Type::DebugMasks,{},int(video & 63u)};
    command.requestId = audio & ((quint64(1) << 40)-1); enqueue(std::move(command));
}
void EmulationSession::setDebugAudioGain(unsigned channel, unsigned percent) {
    if (channel >= 39) return;
    percent = std::min(percent,100u);
    std::lock_guard<std::mutex> lock(mutex_);
    // Collapse slider motion before the next emulation boundary; never queue
    // an unbounded stream, and never cross a load/close command boundary.
    for (auto it=commands_.rbegin();it!=commands_.rend();++it) {
        if (it->type==Type::Load || it->type==Type::Close) break;
        if (it->type==Type::DebugGain && it->value==int(channel)) { it->requestId=percent;return; }
    }
    if (commands_.size()<2048) {
        Command command{Type::DebugGain,{},int(channel)};command.requestId=percent;
        commands_.push_back(std::move(command));
    }
}
void EmulationSession::setDebugBackdrop(quint32 rgb) { enqueue({Type::DebugBackdrop,{},int(rgb & 0xffffff)}); }
void EmulationSession::setBlarggFilter(int filter) { enqueue({Type::Filter,{},filter}); }
void EmulationSession::setGameGearLcd(bool enabled) { enqueue({Type::GameGearLcd,{},enabled ? 1 : 0}); }
void EmulationSession::setFastCdLoading(bool enabled) { enqueue({Type::CdLoading,{},enabled ? 1 : 0}); }
void EmulationSession::setPerGameCdBackup(bool enabled) { enqueue({Type::PerGameCdBackup,{},enabled ? 1 : 0}); }
void EmulationSession::setRemoveSpriteLimit(bool enabled) { enqueue({Type::SpriteLimit,{},enabled ? 1 : 0}); }
void EmulationSession::setAutoApplyPatches(bool enabled) { enqueue({Type::AutoPatches,{},enabled ? 1 : 0}); }
void EmulationSession::setAutoFixChecksum(bool enabled) { enqueue({Type::Checksum,{},enabled ? 1 : 0}); }
void EmulationSession::setControllerAdapter(ControllerAdapter adapter) {
    // Connected participants follow host hardware; local bindings remain editable.
    if (networkMode_.load() != 2 && validControllerAdapter(int(adapter))) enqueue({Type::Adapter,{},int(adapter)});
}
void EmulationSession::setControllerConnected(unsigned port, bool connected) {
    if (networkMode_.load() == 2) return; // Host snapshots own hardware; local bindings do not send it back.
    if (port < MaxControllerPlayers) enqueue({Type::Port,{},int(port) | (connected ? 8 : 0)});
}
void EmulationSession::setControllerSixButton(unsigned port, bool sixButton) {
    if (networkMode_.load() == 2) return; // Host snapshots own hardware; local bindings do not send it back.
    if (port < MaxControllerPlayers) enqueue({Type::ControllerType,{},int(port) | (sixButton ? 8 : 0)});
}
void EmulationSession::setControllerKind(unsigned player, ControllerType type) {
    if (networkMode_.load() == 2) return; // Host snapshots own hardware; local bindings do not send it back.
    if (player < MaxControllerPlayers && int(type) >= 0 && int(type) <= int(ControllerType::HeartBeat))
        enqueue({Type::ControllerKind,{},int(player) | (int(type) << 3)});
}
void EmulationSession::setGunAim(unsigned player, int x, int y, bool offscreen) {
    if (player >= 3) return;
    const quint64 packed = quint16(std::clamp(x,-32767,32767)) |
        (quint64(quint16(std::clamp(y,-32767,32767))) << 16) | (quint64(offscreen) << 32);
    gunPositions_[player].store(packed);
}
void EmulationSession::advanceFrame() { enqueue({Type::FrameAdvance,{}}); }
void EmulationSession::backFrame() { enqueue({Type::FrameBack,{}}); }
void EmulationSession::setFrameBackHeld(bool held) { frameBackHeld_.store(held); }
void EmulationSession::setFrameAdvanceHeld(bool held) {
    if (networkMode_.load()) {
        if (networkStepRequested_.exchange(held) != held) enqueue({Type::NetStepHold,{},held?1:0});
    } else frameAdvanceHeld_.store(held);
}
void EmulationSession::startMovieRecording(const QString& path) { enqueue({Type::MovieRecord,path}); }
void EmulationSession::playMovie(const QString& path) { enqueue({Type::MoviePlay,path}); }
void EmulationSession::resumeMovieRecording(const QString& path) { enqueue({Type::MovieResume,path}); }
void EmulationSession::rerecordMovie(const QString& path) { enqueue({Type::MovieFork,path}); }
void EmulationSession::takeOverMovie() { enqueue({Type::MovieTakeOver,{}}); }
void EmulationSession::stopMovie() { enqueue({Type::MovieStop,{}}); }
void EmulationSession::startVideoRecording(const QString& path) { enqueue({Type::VideoStart,path}); }
void EmulationSession::exportMovieVideo(const QString& moviePath, const QString& videoPath) {
    Command c{Type::VideoExport,videoPath}; c.bytes=moviePath.toUtf8(); enqueue(std::move(c));
}
void EmulationSession::stopVideoRecording() { enqueue({Type::VideoStop,{}}); }
void EmulationSession::searchCheats(quint64 id, int width, int comparison, quint32 value, bool restart) {
    Command command{Type::CheatSearch,{}}; command.requestId = id;
    command.bytes = QJsonDocument(QJsonObject{{"width",width},{"comparison",comparison},
        {"value",double(value)},{"restart",restart}}).toJson(QJsonDocument::Compact);
    enqueue(std::move(command));
}
void EmulationSession::clearCheatSearch() { enqueue({Type::CheatSearchClear,{}}); }
void EmulationSession::setCheats(const CheatList& cheats) {
    Command command{Type::Cheats,{}}; command.cheats = cheats; enqueue(std::move(command));
}
void EmulationSession::updateAudioClock(qint64 queuedUsecs, qint64 targetUsecs, bool available) {
    audioQueueUs_.store(queuedUsecs); audioTargetUs_.store(targetUsecs);
    audioClockAvailable_.store(available);
    audioFeedbackNs_.store(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
void EmulationSession::setInputDisplayEnabled(bool enabled) {
    enqueue({Type::InputDisplay, {}, int(enabled)});
}
InputDisplayState EmulationSession::inputDisplay() {
    std::lock_guard<std::mutex> lock(videoMutex_);
    inputDisplayPending_ = false;
    return latestInputDisplay_;
}
bool EmulationSession::scriptCommand(const ScriptCommand& request) {
    // Bounded immutable payloads; no Lua or filesystem work on the GUI thread.
    if (request.source.size() > ScriptLimits::MaxSourceBytes || request.images.size() > ScriptLimits::MaxImages) return false;
    qsizetype imageBytes=0;
    for (const auto& image : request.images) imageBytes += image.sizeInBytes();
    if (imageBytes > ScriptLimits::MaxImageBytes) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    qsizetype retained=0;
    unsigned count=0;
    for (auto it=commands_.begin(); it!=commands_.end();) {
        if (it->type!=Type::Lua) { ++it; continue; }
        if (request.action!=ScriptAction::Run &&
            (request.action==ScriptAction::StopAll || (it->script && it->script->id==request.id))) {
            it=commands_.erase(it); continue;
        }
        ++count;
        if (it->script) {
            retained+=it->script->source.size();
            for (const auto& image : it->script->images) retained+=image.sizeInBytes();
        }
        ++it;
    }
    if (count>=16 || commands_.size()>=2048 || retained+imageBytes+request.source.size()>32*1024*1024) return false;
    Command command{Type::Lua,{}};
    command.requestId=request.machineRevision ? request.machineRevision : scriptMachineRevision_.load();
    command.script=std::make_shared<const ScriptCommand>(request);
    commands_.push_back(std::move(command));
    return true;
}
QVector<ScriptUpdate> EmulationSession::takeScriptUpdates() {
    std::lock_guard<std::mutex> lock(scriptMutex_);
    QVector<ScriptUpdate> result;
    result.swap(scriptUpdates_);
    scriptUpdatePending_=false;
    return result;
}
ScriptDebugAnnotations EmulationSession::takeScriptAnnotations() {
    std::lock_guard<std::mutex> lock(scriptMutex_);
    scriptAnnotationsPending_=false;
    return scriptAnnotations_;
}
bool EmulationSession::postScriptUiEvent(const ScriptUiEvent& event) {
    if (!event.owner || !event.run || !event.window || !event.sequence ||
        event.control.size()>64) return false;
    if (event.kind==ScriptUiEventKind::Change) {
        const auto type=event.value.metaType().id();
        if (type!=QMetaType::Bool && type!=QMetaType::Int &&
            type!=QMetaType::Double && type!=QMetaType::QString) return false;
        if (type==QMetaType::QString &&
            (event.value.toString().size()>1024 ||
             event.value.toString().toUtf8().size()>1024)) return false;
    } else if (event.kind!=ScriptUiEventKind::Click && event.kind!=ScriptUiEventKind::Close) {
        return false;
    } else if (event.value.isValid()) {
        return false;
    }
    std::lock_guard<std::mutex> lock(scriptMutex_);
    // Coalesce only adjacent changes; never move a change across a button click.
    if (event.kind==ScriptUiEventKind::Change && !scriptUiEvents_.empty()) {
        auto& previous=scriptUiEvents_.back();
        if (previous.kind==event.kind && previous.owner==event.owner &&
            previous.run==event.run && previous.window==event.window &&
            previous.epoch==event.epoch && previous.control==event.control &&
            event.sequence>previous.sequence) {
            previous=event;
            return true;
        }
    }
    if (scriptUiEvents_.size()>=64) return false;
    scriptUiEvents_.push_back(event);
    scriptUiEventsPending_.store(true);
    return true;
}
ScriptUiSnapshot EmulationSession::takeScriptUiSnapshot() {
    std::lock_guard<std::mutex> lock(scriptMutex_);
    scriptUiSnapshotPending_=false;
    return scriptUiSnapshot_;
}
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
void EmulationSession::updateDisplayClock(qint64 blankNs, qint64 refreshNs, bool windowed) {
    std::lock_guard<std::mutex> lock(videoMutex_);
    displaySample_ = {blankNs, refreshNs, windowed};
}
#endif
void EmulationSession::publishVideo(const QImage& frame, double aspectRatio, const QImage& spriteOwnership,
                                    const QRectF& inputViewport, ScriptOverlayPtr scriptOverlay) {
    bool notify = false;
    {
        std::lock_guard<std::mutex> lock(videoMutex_);
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
        frameDisplay_ = displaySample_;
#endif
        latestFrame_ = frame; latestAspect_ = aspectRatio;
        latestSpriteOwnership_ = spriteOwnership;
        latestInputViewport_ = inputViewport;
        latestScriptOverlay_ = std::move(scriptOverlay);
        if (!videoPending_) { videoPending_ = true; notify = true; }
    }
    if (notify) emit videoFrameReady();
    // Kept for instrumentation; the application uses the coalesced ready signal.
    emit videoFrame(frame,aspectRatio);
}
bool EmulationSession::takeVideoFrame(QImage& frame, double& aspectRatio, QImage* spriteOwnership,
                                       QRectF* inputViewport, ScriptOverlayPtr* scriptOverlay) {
    std::lock_guard<std::mutex> lock(videoMutex_);
    if (!videoPending_) return false;
    frame = latestFrame_; aspectRatio = latestAspect_; videoPending_ = false;
    if (spriteOwnership) *spriteOwnership = std::move(latestSpriteOwnership_);
    else latestSpriteOwnership_ = {};
    if (inputViewport) *inputViewport = latestInputViewport_;
    if (scriptOverlay) *scriptOverlay = std::move(latestScriptOverlay_);
    else latestScriptOverlay_.reset();
    return !frame.isNull();
}
void EmulationSession::saveState(int slot) { enqueue({Type::Save,{},slot}); }
void EmulationSession::loadState(int slot) { enqueue({Type::Restore,{},slot}); }
void EmulationSession::saveStateToFile(const QString& path) { if (!path.isEmpty()) enqueue({Type::SaveFile,path}); }
void EmulationSession::loadStateFromFile(const QString& path) { if (!path.isEmpty()) enqueue({Type::RestoreFile,path}); }
void EmulationSession::setButton(unsigned port, unsigned id, bool pressed) {
    if (port >= MaxControllerPlayers || id >= 16) return;
    if (pressed) buttons_[port].fetch_or(1u << id); else buttons_[port].fetch_and(~(1u << id));
}
void EmulationSession::setButtons(unsigned port, unsigned mask) { if (port < MaxControllerPlayers) buttons_[port].store(mask & 0xffffu); }
void EmulationSession::releaseButtons() {
    for (auto& mask : buttons_) mask.store(0);
    clearMouseMotion();
}
void EmulationSession::clearMouseMotion() {
    for (auto& motion : mouseMotion_) {
        auto previous=motion.load();
        while(!motion.compare_exchange_weak(previous,((previous>>32)+1)<<32)) {}
    }
}
void EmulationSession::addMouseMotion(unsigned player,int dx,int dy) {
    if(player>=3)return;
    auto& motion=mouseMotion_[player];
    auto previous=motion.load();
    for (;;) {
        const int x=std::clamp(int(qint16(previous))+std::clamp(dx,-32767,32767),-32767,32767);
        const int y=std::clamp(int(qint16(previous>>16))+std::clamp(dy,-32767,32767),-32767,32767);
        const quint64 next=(previous&0xffffffff00000000ULL)|quint16(qint16(x))|(quint64(quint16(qint16(y)))<<16);
        if(motion.compare_exchange_weak(previous,next))break;
    }
}
void EmulationSession::setPaddlePosition(unsigned player,int position) {
    if(player<3)gunPositions_[player].store(quint16(qint16(std::clamp(position,-32768,32767))));
}
void EmulationSession::setFastForward(bool enabled) {
    if (networkMode_.load()) {
        if (networkFastRequested_.exchange(enabled) != enabled) enqueue({Type::NetFast,{},enabled?1:0});
    } else fastForward_.store(enabled);
}
void EmulationSession::setGameSpeedPercent(int percent) {
    gameSpeedPercent_.store(std::clamp(percent,5,200) / 5 * 5);
}
void EmulationSession::setFastForwardFactor(int factor) {
    factor=factor==0?0:std::clamp(factor,2,32);
    if(networkMode_.load()) enqueue({Type::NetFactor,{},factor}); else fastForwardFactor_.store(factor);
}
void EmulationSession::setRewind(bool enabled) {
    if (networkMode_.load()) {
        if (networkRewindRequested_.exchange(enabled) != enabled) enqueue({Type::NetReverse,{},enabled?1:0});
    } else rewind_.store(enabled);
}
void EmulationSession::setRewindEnabled(bool enabled) { rewindEnabled_.store(enabled); }
void EmulationSession::setRewindAudioEnabled(bool enabled) { rewindAudioEnabled_.store(enabled); }
void EmulationSession::setRewindSpeed(bool accelerate, int fixedFactor) {
    rewindFactor_.store(accelerate ? 0 : std::clamp(fixedFactor,1,16));
}
void EmulationSession::setRewindMemoryMiB(int mebibytes) { rewindMemoryMiB_.store(std::clamp(mebibytes,16,1024)); }
void EmulationSession::setFirecoreDmcPcm(bool enabled) { enqueue({Type::FirecoreDmcPcm,{},enabled?1:0}); }
void EmulationSession::setNukedYm2612(bool enabled) { enqueue({Type::NukedYm2612,{},enabled?1:0}); }
void EmulationSession::setAudioLowPass(bool enabled) { enqueue({Type::AudioLowPass,{},enabled ? 1 : 0}); }
void EmulationSession::setSmsFmEnabled(bool enabled) { enqueue({Type::SmsFm,{},enabled?1:0}); }
void EmulationSession::flushBattery() { enqueue({Type::FlushBattery}); }
void EmulationSession::setBackgroundPaused(bool paused) { backgroundPaused_.store(paused); }
void EmulationSession::setRunTimerEnabled(bool enabled) { enqueue({Type::RunTimer,{},int(enabled)}); }
void EmulationSession::setEmulationFpsEnabled(bool enabled) { enqueue({Type::EmulationFps,{},enabled ? 1 : 0}); }
void EmulationSession::setExpansionDevices(ExpansionMode cd, ExpansionMode x32) {
    // Preserve the existing connected bits in shared commands from older clients.
    int flags = 0;
    if (cd == ExpansionMode::Connected) flags |= 1;
    if (x32 == ExpansionMode::Connected) flags |= 2;
    if (cd == ExpansionMode::Disconnected) flags |= 4;
    if (x32 == ExpansionMode::Disconnected) flags |= 8;
    enqueue({Type::Expansions, {}, flags});
}
void EmulationSession::setCd32xRamCart(Cd32xRamCart cart) {
    enqueue({Type::Cd32xRamCart, {}, int(cart)});
}
void EmulationSession::requestSlotStatus(int selected) { enqueue({Type::Slots,{},selected}); }
void EmulationSession::requestSlotDetails(quint64 requestId) {
    Command command{Type::Slots,{},-1};command.requestId=requestId;enqueue(std::move(command));
}
void EmulationSession::configureAchievements(bool enabled, bool hardcore) {
    enqueue({Type::AchievementsConfigure,{},(enabled ? 1 : 0) | (hardcore ? 2 : 0)});
}
void EmulationSession::loginAchievements(QString user, QString password) {
    Command command{Type::AchievementsLogin,std::move(user)};
    command.bytes = password.toUtf8(); enqueue(std::move(command));
}
void EmulationSession::logoutAchievements() { enqueue({Type::AchievementsLogout,{}}); }
void EmulationSession::requestAchievements() { enqueue({Type::AchievementsRefresh,{}}); }
void EmulationSession::achievementResponse(quint64 id, int status, QByteArray body) {
    if (body.size() > 8*1024*1024) { body.clear(); status = 0; }
    Command command{Type::AchievementsResponse,{},status};
    command.requestId = id; command.bytes = std::move(body); enqueue(std::move(command));
}
bool EmulationSession::networkShared(Type t) {
    switch(t) {
    case Type::Close: case Type::Pause: case Type::Reset: case Type::HardReset:
    case Type::Region: case Type::CdLoading: case Type::SpriteLimit:
    case Type::Checksum: case Type::Port: case Type::ControllerType: case Type::ControllerKind:
    case Type::FrameAdvance: case Type::Cheats: case Type::Save: case Type::Restore:
    case Type::DiscIndex: case Type::Eject: case Type::Expansions: case Type::NetFast: case Type::NetReverse: case Type::NetFactor: case Type::NetStepHold: return true;
    default:return false;
    }
}
QByteArray EmulationSession::encodeNetworkCommand(const Command& c) {
    QJsonObject o{{"type",int(c.type)},{"value",c.value}};
    if (c.type==Type::Cheats) {
        QJsonArray a; for (const auto& e:c.cheats) a.append(QJsonObject{{"code",e.code},{"description",e.description},{"enabled",e.enabled}});
        o.insert("cheats",a);
    }
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}
void EmulationSession::applyNetworkCommand(const QByteArray& bytes) {
    if (networkMode_.load()!=1 || bytes.size()>Cheats::MaxFileBytes) return;
    const auto o=QJsonDocument::fromJson(bytes).object();
    const int t=o.value("type").toInt(-1), v=o.value("value").toInt();
    if (t<0 || t>int(Type::NetStepHold) || !networkShared(Type(t))) return;
    if (Type(t)!=Type::Cheats && bytes.size()>64*1024) return;
    Command c{Type(t),{},v}; c.networkAuthorized=true;
    if ((c.type==Type::Save || c.type==Type::Restore) && (v<0 || v>9)) return;
    if (c.type==Type::Expansions && ((v & ~15) || (v & 5) == 5 || (v & 10) == 10)) return;
    if (c.type==Type::Region && (v<0 || v>3)) return;
    if (c.type==Type::Filter && (v<0 || v>4)) return;
    if ((c.type==Type::ControllerType || c.type==Type::Port) && (v<0 || v>15)) return;
    if (c.type==Type::ControllerKind && (v<0 || v>47 || ((v&7)>=3 && (v>>3)!=0) || ((v&7)==2 && (v>>3)!=0 && (v>>3)!=3))) return;
    if (c.type==Type::Cheats) {
        if (!o.value("cheats").isArray()) return;
        const auto a=o.value("cheats").toArray(); if(a.size()>Cheats::MaxEntries) return;
        for (const auto& v:a) { const auto e=v.toObject();
            const auto code=e.value("code").toString(), description=e.value("description").toString();
            if(!v.isObject() || !e.value("code").isString() || !e.value("description").isString() ||
               !e.value("enabled").isBool() || code.size()>Cheats::MaxCodeLength || description.size()>Cheats::MaxDescriptionLength) return;
            c.cheats.push_back({code,description,e.value("enabled").toBool()});
        }
    }
    const auto now=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if(c.type==Type::Save){if(now-lastNetworkSaveMs_<1000)return;lastNetworkSaveMs_=now;}
    if(c.type==Type::Restore||c.type==Type::Reset||c.type==Type::HardReset){if(now-lastNetworkHeavyMs_<200)return;lastNetworkHeavyMs_=now;}
    enqueue(std::move(c));
}
bool EmulationSession::isNetworkMomentaryCommand(const QByteArray& bytes) {
    if(bytes.size()>64*1024)return false;
    const auto document=QJsonDocument::fromJson(bytes);
    if(!document.isObject())return false;
    const auto object=document.object();const auto value=object.value("value");
    if(!value.isDouble() || (value.toDouble()!=0.0 && value.toDouble()!=1.0))return false;
    const int type=object.value("type").toInt(-1);
    return type==int(Type::NetFast)||type==int(Type::NetReverse)||type==int(Type::NetStepHold);
}
bool EmulationSession::isNetworkMomentaryRelease(const QByteArray& bytes) {
    return isNetworkMomentaryCommand(bytes) && QJsonDocument::fromJson(bytes).object().value("value").toInt()==0;
}
void EmulationSession::setNetworkMode(int mode,const QString& scope) {
    if(mode==0 && networkLinkCableDesired_.exchange(false))networkLinkCableRevision_.fetch_add(1);
    if (networkMode_.exchange(mode) != mode) {
        networkFastRequested_.store(false);
        networkRewindRequested_.store(false);
        networkStepRequested_.store(false);
    }
    networkWaiting_.store(mode==2);
    enqueue({Type::NetMode,scope,mode});
}
void EmulationSession::setNetworkRole(int role) {
    role=std::clamp(role,0,int(MaxControllerPlayers));
    if(networkRole_.exchange(role)==role)return;
    enqueue({Type::NetRole,{},role});
    emit networkRoleChanged(role);
}
void EmulationSession::setNetworkLinkCableEnabled(bool enabled) {
    if(networkLinkCableDesired_.exchange(enabled)!=enabled)networkLinkCableRevision_.fetch_add(1);
    std::lock_guard<std::mutex> lock(mutex_);
    for(auto command=commands_.rbegin();command!=commands_.rend();++command) {
        if(command->type==Type::NetMode || command->type==Type::Load || command->type==Type::Close)break;
        if(command->type==Type::NetLinkCable){command->value=enabled?1:0;return;}
    }
    if(commands_.size()<2048)commands_.push_back({Type::NetLinkCable,{},enabled?1:0});
}
void EmulationSession::receiveNetworkSlots(unsigned mask) {
    if(networkMode_.load()==2)enqueue({Type::NetSlots,{},int(mask&0x3ff)});
}
void EmulationSession::closeNetworkGame() {
    if(networkMode_.load()!=2)return;
    Command c{Type::Close,{}};c.networkAuthorized=true;enqueue(std::move(c));
}
void EmulationSession::requestNetworkSnapshot() { enqueue({Type::NetSnapshot,{}}); }
void EmulationSession::receiveNetworkSnapshot(const QByteArray& bytes) {
    if(bytes.size()>128*1024*1024) return;
    Command c{Type::NetReceiveState,{}};c.bytes=bytes;c.requestId=networkLinkCableRevision_.load();enqueue(std::move(c));
}
void EmulationSession::receiveNetworkRewindPreview(const QByteArray& bytes) {
    if(networkMode_.load()!=2 || bytes.size()<4 || bytes.size()>64*1024)return;
    std::lock_guard<std::mutex> lock(mutex_);
    // A delayed GUI/worker needs only the latest preview, not a growing video queue.
    for(auto& command:commands_)if(command.type==Type::NetRewindPreview){command.bytes=bytes;return;}
    Command command{Type::NetRewindPreview,{}};command.bytes=bytes;commands_.push_back(std::move(command));
}
void EmulationSession::setNetworkRoster(const QByteArray& roster) {
    if(roster.size()>16*1024)return;
    Command c{Type::NetRoster,{}};c.bytes=roster;enqueue(std::move(c));
}
void EmulationSession::receiveNetworkDatagram(quint64 peer,const QByteArray& packet) {
    if(!networkMode_.load() || packet.size()<9 || packet.size()>8200)return;
    Command c{Type::NetDatagram,{}};c.bytes=packet;c.requestId=peer;
    std::lock_guard<std::mutex> lock(mutex_);
    if(commands_.size()<256)commands_.push_back(std::move(c));
}
void EmulationSession::advanceNetworkFrame() {
    if(networkMode_.load()==2)enqueue({Type::NetAdvance,{}});
}
void EmulationSession::shutdown() { quitting_.store(true); if (isRunning()) wait(); }
void EmulationSession::run() {
    using Clock = std::chrono::steady_clock;
    LibretroHost host(corePath_,dataPath_);
    ScriptRuntime scripts;
    ScriptOverlayPtr scriptOverlay;
    quint64 scriptGeneration=1, scriptAccessRevision=0, scriptAnnotationRevision=0;
    QHash<quint32,ScriptDebugLabel> scriptLabelLocations;
    quint64 publishedUiRevision=0;
    Clock::time_point nextUiPublication{};
    const auto publishScriptUi = [&] {
        const auto revision=scripts.uiRevision();
        if (revision==publishedUiRevision) return;
        const auto now=Clock::now();
        if (scripts.hasScripts() && now<nextUiPublication) return;
        auto snapshot=scripts.uiSnapshot();
        publishedUiRevision=revision;
        nextUiPublication=now+std::chrono::milliseconds(50);
        bool notify;
        {
            std::lock_guard<std::mutex> lock(scriptMutex_);
            scriptUiSnapshot_=std::move(snapshot);
            notify=!scriptUiSnapshotPending_;scriptUiSnapshotPending_=true;
        }
        if (notify) emit scriptUiReady();
    };
    auto publishScriptUpdates = [&] {
        publishScriptUi();
        if (!scripts.hasScripts() && scriptUiEventsPending_.load()) {
            std::lock_guard<std::mutex> lock(scriptMutex_);
            scriptUiEvents_.clear();
            scriptUiEventsPending_.store(false);
        }
        const auto annotationRevision=scripts.annotationRevision();
        if (annotationRevision!=scriptAnnotationRevision) {
            auto annotations=scripts.annotations();
            QHash<quint32,ScriptDebugLabel> locations;
            for (auto& label : annotations.labels) {
                const auto previous=scriptLabelLocations.constFind(label.id);
                if (previous!=scriptLabelLocations.cend() && previous->instance==label.instance &&
                    previous->cpu==label.cpu && previous->address==label.address) {
                    label.source=previous->source;label.offset=previous->offset;
                } else {
                    kr_cov_location location{};
                    if (host.inspectionCodeLocation(label.instance,label.cpu,label.address,location)) {
                        label.source=location.source; label.offset=location.offset;
                    }
                }
                locations.insert(label.id,label);
            }
            scriptLabelLocations=std::move(locations);
            scriptAnnotationRevision=annotationRevision;
            bool notify=false;
            {
                std::lock_guard<std::mutex> lock(scriptMutex_);
                scriptAnnotations_=std::move(annotations);
                notify=!scriptAnnotationsPending_;scriptAnnotationsPending_=true;
            }
            if (notify) emit scriptAnnotationsReady();
        }
        auto updates=scripts.takeUpdates();
        if (updates.isEmpty()) return;
        bool notify=false;
        {
            std::lock_guard<std::mutex> lock(scriptMutex_);
            for (auto& update : updates) {
                if (scriptUpdates_.size()>=256) {
                    const auto log=std::find_if(scriptUpdates_.begin(),scriptUpdates_.end(),
                        [](const ScriptUpdate& item) { return item.status==ScriptStatus::Log; });
                    if (log!=scriptUpdates_.end()) scriptUpdates_.erase(log);
                    else scriptUpdates_.removeFirst();
                }
                scriptUpdates_.append(std::move(update));
            }
            notify=!scriptUpdatePending_;
            scriptUpdatePending_=true;
        }
        if (notify) emit scriptsReady();
    };
    auto stopScripts = [&] (const QString& reason) {
        host.setDebugAccessObserver({},nullptr,nullptr);
        scripts.stopAll(reason);
        scriptAccessRevision=scripts.accessRevision();
        scriptOverlay.reset();
        ++scriptGeneration;
        scriptMachineRevision_.fetch_add(1);
        publishScriptUpdates();
        emit scriptsContextChanged();
    };

    bool timerEnabled = false;
    LibretroHost::RunClock shownClock;
    auto publishClock = [&](bool force = false) {
        if (!timerEnabled) return;
        const auto clock = host.runClock();
        if (!force && shownClock.frames == clock.frames && shownClock.ticks == clock.ticks) return;
        shownClock = clock;
        emit runTimerChanged(clock.frames,clock.microseconds());
    };
    bool inputDisplayEnabled = false;
    InputDisplayState frameInput, publishedInput;
    auto publishInput = [&] {
        if (frameInput == publishedInput) return;
        publishedInput = frameInput;
        bool notify;
        {
            std::lock_guard<std::mutex> lock(videoMutex_);
            latestInputDisplay_ = frameInput;
            notify = !inputDisplayPending_;
            inputDisplayPending_ = true;
        }
        if (notify) emit inputDisplayChanged();
    };
    auto presentFrame = [&](const QImage& frame, double aspect, const QImage& ownership = {},
                            const QRectF& inputViewport = {}, ScriptOverlayPtr overlay = {}) {
        publishClock();
        if (inputDisplayEnabled) publishInput();
        picoPage_.store(host.picoPage());
        publishVideo(frame,aspect,ownership,inputViewport,std::move(overlay));
    };
    auto presentHostFrame = [&] {
        const bool matches=scriptOverlay && scriptOverlay->generation==scriptGeneration &&
            scriptOverlay->frame==host.runClock().frames &&
            scriptOverlay->instance==(int(host.inspectionPresentedInstance()));
        presentFrame(host.frame(),host.aspectRatio(),host.spriteOwnership(),host.inputViewport(),
                     matches ? scriptOverlay : ScriptOverlayPtr{});
    };
    auto addNetworkClock = [&](QJsonObject& metadata) {
        const auto clock = host.runClock();
        metadata.insert("runFrames",QString::number(clock.frames));
        metadata.insert("runTicks",QString::number(clock.ticks));
    };
    auto readNetworkClock = [&](const QJsonObject& metadata) {
        bool framesOk = false, ticksOk = false;
        const auto frames = metadata.value("runFrames").toString().toULongLong(&framesOk);
        const auto ticks = metadata.value("runTicks").toString().toULongLong(&ticksOk);
        if (framesOk && ticksOk) host.setRunClock({frames,ticks});
    };
    host.message = [this](const QString& message) { emit notification(message); };
    MovieSession movie(host, dataPath_);
    TasController tas(host,movie,DataFolders::path(dataPath_,QStringLiteral("movies")));
    qint64 nextTasStatus=0;
    QString tasError;
    bool tasStatusDirty=false;
    QThreadPool movieFilePool;
    movieFilePool.setMaxThreadCount(1);
    movieFilePool.setExpiryTimeout(-1); // Reuse the lazy worker; no per-save thread teardown.
    struct MovieFileRequest {
        ScriptControl control{};
        quint64 revision = 0, generation = 0;
        bool saving = false;
        std::future<MovieFileResult> future;
    };
    struct DetachedMovie {
        QString path;
        std::shared_ptr<const MovieTape> tape;
        bool scriptPath = false, requiresNewFile = false;
    };
    std::optional<MovieFileRequest> movieFile;
    DetachedMovie detachedMovie;
    QString scriptMovieError;
    bool guiMovieSaveRequested = false, scriptMoviePath = false;
    auto publishMovieFileStatus = [&] {
        const bool saving = bool(detachedMovie.tape);
        const bool pending = movieFile.has_value();
        const bool wasSaving = unsavedMovie_.exchange(saving);
        const bool wasPending = movieFilePending_.exchange(pending);
        if (saving != wasSaving || pending != wasPending) emit movieFileOperationChanged();
    };
    VideoRecorder videoRecorder;
    bool videoPending = false, videoExport = false;
    QString videoPath;
    qint64 nextVideoProgressNs = 0;
    auto finishVideo = [&] {
        host.setRecordingVideoEnabled(false);
        videoRecorder.finish();
    };
    AchievementsState achievementState;
    bool achievementEnabled = false, achievementHardcoreRequested = false;
    bool achievementHardcore = false, achievementResetRequested = false;
    bool achievementPolicyRejected = false;
    bool achievementSuppressed = false;
    int networkMode=0, achievementNetworkRole=0;
    const QByteArray* confirmedAchievementMemory=nullptr;
    QString achievementStatusOverride;
    auto scriptPolicy = [&] {
        const bool local = !networkMode && !achievementHardcore && !videoExport;
        scripts.setHostPolicy(local && !movie.readOnly(), local && !tas.active(), local && !tas.active(),
                              local && !movie.active(), local);
    };
    const auto syncScriptAccess = [&] {
        const auto revision=scripts.accessRevision();
        if (scriptAccessRevision==revision) return;
        const auto subscriptions=scripts.accessSubscriptions();
        // Removing the last observer is safe even at a suspended breakpoint;
        // changing nonempty masks waits for the native frame to finish.
        if (!subscriptions.isEmpty() && host.debuggerFramePending()) return;
        if (!host.setDebugAccessObserver(subscriptions,
                subscriptions.isEmpty() ? nullptr : +[](void* opaque,const DebugAccessEvent& event) {
                    static_cast<ScriptRuntime*>(opaque)->dispatchMemoryAccess(event);
                },subscriptions.isEmpty() ? nullptr : &scripts)) {
            stopScripts(Localization::text(QStringLiteral("Не удалось подключить обработчики Lua к процессорам.")));
        }
        scriptAccessRevision=scripts.accessRevision();
    };
    auto scriptEvent = [&] (ScriptEvent event, bool draw=true) {
        if (!scripts.hasScripts()) { scriptOverlay.reset(); return; }
        if (achievementHardcore || videoExport) {
            stopScripts(Localization::text(QStringLiteral("Lua недоступен в Hardcore и при экспорте видео.")));
            return;
        }
        if (event!=ScriptEvent::Frame && !scripts.compatible(host)) {
            stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
            return;
        }
        if (event==ScriptEvent::Reset) scripts.resetTimeline();
        const int instance=int(host.inspectionPresentedInstance());
        scriptPolicy();
        scriptOverlay=scripts.event(event,host,scriptGeneration,host.runClock().frames,instance,draw);
        publishScriptUpdates();
    };
    AchievementsClient achievements(dataPath_, {
        [&](uint32_t address, uint8_t* buffer, uint32_t count) {
            return confirmedAchievementMemory
                ? LibretroHost::readAchievementSnapshot(*confirmedAchievementMemory,address,buffer,count)
                : host.readAchievementMemory(address,buffer,count);
        },
        [this](const AchievementHttpRequest& request) { emit achievementHttpRequest(request); },
        [&](const AchievementsState& state) {
            achievementState = state;
            if (!achievementStatusOverride.isEmpty()) achievementState.status = achievementStatusOverride;
            if (achievementSuppressed) achievementState.status = Localization::text(QStringLiteral("Учёт достижений отключён при воспроизведении записи."));
            else if (networkMode && state.enabled && state.loggedIn && state.gameId && !state.loading)
                achievementState.status = Localization::text(achievementNetworkRole>0
                    ? QStringLiteral("Сетевая игра: достижения учитываются в Softcore.")
                    : QStringLiteral("Режим зрителя: достижения не засчитываются."));
            emit achievementsChanged(achievementState);
            const bool hardcore = state.enabled && state.loggedIn && state.hardcore && host.loaded() && !achievementSuppressed && !networkMode;
            if (hardcore && !host.achievementHardcoreBlockReason().isEmpty()) {
                achievementPolicyRejected = true;
                achievementStatusOverride = Localization::text(QStringLiteral("Hardcore недоступен: %1")).arg(host.achievementHardcoreBlockReason());
            }
            if (hardcore != achievementHardcore) {
                if (hardcore && !achievementPolicyRejected) achievementResetRequested = true;
                achievementHardcore = hardcore;
                if (hardcore) host.setDebugMasks(0,host.debugAudioMask());
                emit achievementsHardcoreChanged(hardcore);
            }
        },
        [this](const AchievementNotice& notice) { emit achievementNotice(notice); },
        [&] { if (!networkMode) achievementResetRequested = true; }
    });
    host.captureAchievementProgress = [&] {
        return achievementSuppressed || networkMode ? QByteArray() : achievements.saveProgress();
    };
    host.restoreAchievementProgress = [&](const QByteArray& progress) {
        if (networkMode) achievements.reset();
        else achievements.restoreProgress(progress);
    };
    host.captureScriptData = [&] { return networkMode ? QByteArray{} : scripts.captureTimeline(); };
    host.validateScriptData = ScriptRuntime::validateTimeline;
    host.restoreScriptData = [&](const QByteArray& data) {
        scripts.restoreTimeline(networkMode ? QByteArray{} : data);
    };
    const auto loadAchievements = [&](bool changedMedia = false) {
        if (achievementSuppressed || !achievementEnabled || !host.loaded()) { achievements.unloadGame(); achievements.refresh(); return; }
        if (!achievements.wantsGame()) return;
        QString hashError;
        const auto hash = host.achievementHash(hashError);
        if (hash.isEmpty()) {
            achievements.unloadGame(); achievementStatusOverride = hashError; achievements.refresh(); return;
        }
        if (changedMedia) achievements.changeMedia(hash,host.achievementConsoleId());
        else achievements.loadGame(hash,host.achievementConsoleId());
        achievements.refresh();
    };
    const auto configureAchievements = [&] {
        achievementStatusOverride.clear();
        const auto blocked = achievementHardcoreRequested && host.loaded()
            ? host.achievementHardcoreBlockReason() : QString();
        if (!blocked.isEmpty()) achievementStatusOverride = Localization::text(QStringLiteral("Hardcore недоступен: %1")).arg(blocked);
        if (achievementSuppressed && achievementHardcoreRequested)
            achievementStatusOverride = Localization::text(QStringLiteral("Завершите запись ввода перед включением Hardcore."));
        if (achievementHardcoreRequested && !AchievementsHardcoreApproved)
            achievementStatusOverride = Localization::text(QStringLiteral("Hardcore требует одобрения Kega Refusion сервисом RetroAchievements. Учёт работает в Softcore."));
        achievements.configure(achievementEnabled,achievementHardcoreRequested && AchievementsHardcoreApproved &&
            blocked.isEmpty() && !achievementSuppressed && !networkMode);
        achievements.refresh();
    };
    auto nextAchievementIdle = Clock::now();
    bool lastAchievementBackground = false;
    std::array<quint64,3> mouseSnapshots{};
    auto liveInput = [&] {
        MovieInput input;
        if(host.isSC3000()) {
            std::lock_guard<std::mutex> lock(picoMutex_);
            input.pico[0]=ScKeyboard::Tag;
            std::copy(scKeys_.begin(),scKeys_.end(),input.pico.begin()+1);
        } else if(host.isPico()) {
            std::lock_guard<std::mutex> lock(picoMutex_);
            input.pico=picoInput_;input.pico[0]=1;
            const unsigned b=buttons_[0].load();
            input.pico[3]|=((b>>4)&15);
            if(b&1)input.pico[2]|=8;
            if(b&(1<<8))input.pico[2]|=1;
        }
        for (unsigned player = 0; player < MaxControllerPlayers; ++player)
            input.buttons[player] = quint16(buttons_[player].load());
        for (unsigned player = 0; player < MaxGunPlayers; ++player) {
            if(isRelativeController(host.controllerKind(player)) || (host.isPico() && ((host.picoProfile()>>9)&3) && player==0)) {
                const auto pending=mouseSnapshots[player]=mouseMotion_[player].load();
                input.aim[player] = quint16(qint16(std::clamp(int(qint16(pending)),-255,255))) |
                    (quint64(quint16(qint16(std::clamp(int(qint16(pending>>16)),-255,255))))<<16);
            }
            else input.aim[player] = gunPositions_[player].load();
        }
        if(host.isPico() && ((host.picoProfile()>>9)&3)) {
            qToLittleEndian<quint16>(quint16(input.aim[0]),input.pico.data()+12);
            qToLittleEndian<quint16>(quint16(input.aim[0]>>16),input.pico.data()+14);
            input.pico[16]=((input.buttons[0]>>1)&1)|((input.buttons[0]&1)<<1)|((input.buttons[0]>>6)&4);
        }
        return input;
    };
    auto consumeMouseInput = [&](const MovieInput& input) {
        if(host.isPico()) {
            std::lock_guard<std::mutex> lock(picoMutex_);
            if(picoInput_[1]==input.pico[1])picoInput_[1]=255;
            if(picoInput_[19]==input.pico[19])picoInput_[19]=0;
            // Relative Pico mouse motion uses the same generation-aware path below.
        }
        for(unsigned player=0;player<MaxGunPlayers;++player) if(isRelativeController(host.controllerKind(player)) || (host.isPico() && ((host.picoProfile()>>9)&3) && player==0)) {
            auto& motion=mouseMotion_[player];
            auto previous=motion.load();
            // A focus/topology reset invalidates this sample; never subtract it from new input.
            while((previous>>32)==(mouseSnapshots[player]>>32)) {
                const int x=std::clamp(int(qint16(previous))-int(qint16(input.aim[player])),-32767,32767);
                const int y=std::clamp(int(qint16(previous>>16))-int(qint16(input.aim[player]>>16)),-32767,32767);
                const quint64 next=(previous&0xffffffff00000000ULL)|quint16(qint16(x))|(quint64(quint16(qint16(y)))<<16);
                if(motion.compare_exchange_weak(previous,next))break;
            }
        }
    };
    auto cheatStatus = [&] {
        emit cheatsChanged(host.cheats(),int(host.cheatPlatform()),host.cheatsSupported(),host.cheatSupportText());
    };
    bool lastDiscEjected = false;
    int lastDiscIndex = -1;
    auto discStatus = [&] {
        lastDiscEjected = host.discEjected();
        lastDiscIndex = host.discIndex();
        emit discStateChanged(host.discPaths(),lastDiscIndex,lastDiscEjected,host.isMegaLd());
    };
    const auto refreshMegaLdSide = [&] {
        // The native state owns the side. Refresh after restore boundaries;
        // no path-list construction or media probing belongs in the frame loop.
        if (host.isMegaLd() && host.discIndex() != lastDiscIndex) discStatus();
    };
    Cheats::Search cheatSearch;
    NetRollbackSession networkTimeline;
    RewindRecorder history;
#ifdef Q_OS_ANDROID
    AndroidFrameCpus frameCpus;
#endif
    bool historyEnabled = rewindEnabled_.load();
    int historyMemoryMiB = rewindMemoryMiB_.load();
    bool historyHealthy = true;
    bool manualHistory = false;
    auto clearHistory = [&] {
#ifdef Q_OS_ANDROID
        // A newly created rewind worker must inherit the original mask.
        frameCpus.release();
#endif
        history.buffer().setByteLimit(qsizetype(historyMemoryMiB) * 1024 * 1024);
        history.buffer().configure(true);
        history.clear();
        networkTimeline.setHistoryEnabled(false);
        historyHealthy = true;
        manualHistory = false;
    };
    clearHistory();
    bool paused = false, effectivePaused = false, rewindLatched = false, rewinding = false;
    bool masterSystem = false, gameGear = false;
    LibretroHost::DebugCapabilities debugAvailable;
    const auto updateDebugControls = [&] {
        const auto available = host.debugCapabilities();
        if (available.video != debugAvailable.video || available.audio != debugAvailable.audio || available.firecore != debugAvailable.firecore) {
            debugAvailable = available;
            emit debugControlsChanged(available.video,available.audio,available.firecore);
        }
    };
    auto rewindStatus = [&](bool enabled) {
        if (rewinding != enabled) { rewinding = enabled; emit rewindingChanged(enabled); }
    };
    auto nowNs = [] { return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count(); };
    qint64 rewindTotalMs = 0, rewindLastProgressMs = 0, nextRewindProgressNs = 0;
    double rewindStepMs = 0;
    qint64 rewindStartedNs = 0;
    auto rewindAvailableMs = [&] {
        const size_t checkpoints = history.buffer().size();
        return qint64(std::llround(double(checkpoints ? checkpoints-1 : 0) * rewindStepMs));
    };
    PerformanceMetrics metrics;
    metrics.reset(nowNs());
    bool emulationFpsEnabled = false;
    bool metricsWindowRunning = false;
    auto resetMetrics = [&] {
        metrics.reset(nowNs());
        if (emulationFpsEnabled) emit emulationFpsChanged(0.0);
    };
    FramePacer pacer;
#ifdef Q_OS_WIN
    DisplayPacer displayPacer;
#endif
    FrameWaiter waiter;
    pacer.reset(nowNs());
    PlaybackResampler resampler;
    RewindAudio rewindAudio;
    bool rewindAudioEnabled = rewindAudioEnabled_.load();
    QByteArray slowAudio;
    qsizetype slowOffset = 0;
    qint64 slowStartNs = 0, slowDeadlineNs = 0;
    auto clearAudio = [&] {
        slowAudio.clear(); slowDeadlineNs = 0; resampler = {}; rewindAudio.reset();
        audioClockAvailable_.store(false); emit audioReset();
    };
    bool networkAchievementTracking=false;
    const auto resetNetworkAchievements = [&] {
        networkTimeline.setAchievementsEnabled(false);
        networkAchievementTracking=false;
        achievements.reset();
    };
    const auto evaluateConfirmedAchievements = [&](const QByteArray& memory) {
        if (memory.isEmpty()) { achievements.reset(); return; }
        confirmedAchievementMemory=&memory;
        achievements.frame();
        confirmedAchievementMemory=nullptr;
    };
    bool networkQualityVisible=false;
    QJsonArray networkRoster;
    bool networkStepAnnounced=false, frameRequested=false;
    int loadedArchiveIndex=-1;
    bool networkLinkCableRequested=false;
    unsigned networkSlots=0;
    quint64 networkEpoch=0, networkPosition=0;
    bool networkDirty=false, networkReady=false, networkRemoteRewinding=false;
    QJsonObject lastNetworkConfiguration;
    qint64 nextNetworkRewind=0,lastNetworkRewindRemaining=-1;
    QImage networkRewindImage;
    QByteArray networkRewindLinkPreview;
    double networkRewindAspect=4.0/3.0;
    // Rewind previews do not run the core on clients. Include the input that
    // produced the preview in its existing packet, even for a spectator.
    auto addPreviewInput = [](QJsonObject& metadata, const InputDisplayState& state) {
        MovieInput input;
        for (unsigned i = 0; i < state.players.size(); ++i) {
            const auto& slot = state.players[i];
            input.buttons[i] = slot.buttons;
            if (i < input.aim.size())
                input.aim[i] = quint16(slot.x) | (quint64(quint16(slot.y)) << 16) |
                               (quint64(slot.offscreen) << 32);
        }
        metadata.insert("input", QString::fromLatin1(NetplayTimeline::inputBytes(input).toBase64()));
    };
    auto readPreviewInput = [&](const QJsonObject& metadata) {
        if (!inputDisplayEnabled) return;
        frameInput = host.inputDisplay(false);
        MovieInput input;
        const QString encoded = metadata.value("input").toString();
        if ((encoded.size() == 56 || encoded.size() == 96) && NetplayTimeline::parseInput(QByteArray::fromBase64(encoded.toLatin1()), input)) {
            for (unsigned i = 0; i < frameInput.players.size(); ++i) {
                auto& slot = frameInput.players[i];
                if (slot.device == InputDisplayDevice::None) continue;
                slot.buttons = input.buttons[i];
                if (i < input.aim.size()) {
                    slot.x = qint16(input.aim[i]);
                    slot.y = qint16(input.aim[i] >> 16);
                    slot.offscreen = (input.aim[i] >> 32) & 1;
                }
            }
        }
        publishInput();
    };
    auto networkRewindPreview=[&](qint64 remaining,qint64 total) {
        if(networkMode!=1 || networkRoster.size()<2 || networkPreviewPending_.exchange(true))return false;
        QByteArray geometry=networkRewindLinkPreview;
        const auto preview=encodeRewindPreview(networkRewindImage,geometry);
        QJsonObject metadata{{"epoch",QString::number(networkEpoch)},
            {"remaining",remaining},{"total",total},{"aspect",networkRewindAspect}};
        addNetworkClock(metadata);
        addPreviewInput(metadata,frameInput);
        if(!geometry.isEmpty())metadata.insert("linkPreview",QString::fromLatin1(geometry.toBase64()));
        const auto json=QJsonDocument(metadata).toJson(QJsonDocument::Compact);
        QByteArray packet;packet.reserve(4+json.size()+preview.size());
        const auto size=qToBigEndian(quint32(json.size()));packet.append(reinterpret_cast<const char*>(&size),4);
        packet+=json;packet+=preview;emit networkRewindPreviewReady(packet);return true;
    };
    auto networkSnapshot=[&] {
        if(networkMode!=1 || !host.loaded()) return;
        if(networkSnapshotPending_.exchange(true)) {networkDirty=true;return;}
        const auto state=host.captureNetworkState();
        if(state.isEmpty()) {
            networkSnapshotPending_.store(false);networkDirty=false;networkWaiting_.store(true);
            emit networkModeFailed(QStringLiteral("Не удалось синхронизировать состояние игры."));return;
        }
        ++networkEpoch;
        resetNetworkAchievements();
        auto configuration=host.movieConfiguration();
        configuration.insert("networkCompatibility",QString::fromLatin1(host.networkCompatibility().toHex()));
        QString startError;
        if(!networkTimeline.start(host,networkEpoch,networkRoster,0,
            [this](quint64 peer,const QByteArray& packet){if(networkQueuedDatagrams_.fetch_add(1)<512)emit networkDatagramReady(peer,packet);else networkQueuedDatagrams_.fetch_sub(1);},startError)) {
            networkSnapshotPending_.store(false);networkDirty=false;
            emit networkModeFailed(startError);return;
        }
        networkStepAnnounced=false;networkReady=true;
        QJsonObject metadata{{"epoch",QString::number(networkEpoch)},{"configuration",configuration},{"roster",networkRoster},
            {"paused",paused},{"fast",fastForward_.load()},{"factor",fastForwardFactor_.load()},
            {"rewinding",rewind_.load() && !paused},{"rewindRemaining",rewindLastProgressMs},{"rewindTotal",rewindTotalMs},{"slots",int(host.occupiedStateSlots())}};
        addNetworkClock(metadata);
        addPreviewInput(metadata,networkRewindImage.isNull() ? host.inputDisplay() : frameInput);
        QImage snapshotImage=!networkRewindImage.isNull()?networkRewindImage:host.frame();
        QByteArray snapshotGeometry=networkRewindLinkPreview;
        if(host.linkCableEnabled() && networkRewindImage.isNull())
            snapshotImage=combineLinkPreview(host.frameForLinkRole(1),host.aspectRatioForLinkRole(1),
                host.frameForLinkRole(2),host.aspectRatioForLinkRole(2),snapshotGeometry);
        if(!snapshotImage.isNull()) {
            QByteArray preview;QBuffer buffer(&preview);buffer.open(QIODevice::WriteOnly);
            if(snapshotImage.save(&buffer,"PNG") && preview.size()<=2*1024*1024) {
                metadata.insert("image",QString::fromLatin1(preview.toBase64()));
                metadata.insert("aspect",!networkRewindImage.isNull()?networkRewindAspect:host.aspectRatio());
                if(!snapshotGeometry.isEmpty())metadata.insert("linkPreview",QString::fromLatin1(snapshotGeometry.toBase64()));
            }
        }
        auto json=QJsonDocument(metadata).toJson(QJsonDocument::Compact);
        if (json.size()>4*1024*1024) {
            // A large imported catalog takes priority over the optional screenshot.
            metadata.remove("image"); metadata.remove("linkPreview"); metadata.remove("aspect");
            json=QJsonDocument(metadata).toJson(QJsonDocument::Compact);
        }
        QByteArray packet; const auto n=qToBigEndian(quint32(json.size()));
        packet.append(reinterpret_cast<const char*>(&n),4); packet+=json; packet+=qCompress(state,1);
        networkPosition=0; networkDirty=false; emit networkSnapshotReady(packet);
    };
    auto lastBatteryCheck = Clock::now();
    bool optionsPending = false, fastLatched = false;
    int previousSpeedPercent = 100;
    qint64 nextPresentationNs = 0;
    qint64 nextMovieStatusNs = 0, nextHeldFrameNs = 0;
    bool stepHeldLatched = false, backHeldLatched = false;
    qint64 nextBackFrameNs = 0;
    auto slotStatus = [&](int selected = -1) {
        emit stateSlotsChanged(selected, networkMode==2?networkSlots:movie.active() ? movie.occupiedSlots() : host.occupiedStateSlots());
    };
    auto movieStatus = [&](bool force = false) {
        if (force || (movie.active() && nowNs() >= nextMovieStatusNs)) {
            activeMovieRecording_.store(movie.recording());
            emit movieStatusChanged(int(movie.mode()), movie.path(), movie.position(), movie.length(), movie.frameRate());
            nextMovieStatusNs = nowNs() + 100000000;
        }
    };
    auto movieBoundary = [&](quint64 preserveRun = 0) {
        scripts.invalidateTimeline(true,preserveRun);
        publishScriptUpdates();
        emit movieHardwareChanged(movie.controllers());
        movieStatus(true); slotStatus();
        clearHistory(); clearAudio(); rewind_.store(false); rewindStatus(false);
        frameAdvanceHeld_.store(false); stepHeldLatched = false;
        pacer.reset(nowNs()); nextPresentationNs = 0;
        resetMetrics();
    };
    MovieInput frameControls;
    bool needsFirstPicture = false;
    auto beforeFrame = [&] {
        QString error;
        if(networkMode) {
            MovieInput input;
            if(!networkReady)return false;
            const auto local=liveInput();
            const auto result=networkTimeline.beforeFrame(local,input,error);
            if(networkTimeline.localInputConsumed())consumeMouseInput(local);
            if(result==NetRollbackSession::Wait) {std::this_thread::sleep_for(std::chrono::milliseconds(1));return false;}
            if(result==NetRollbackSession::Failed) {
                networkReady=false;
#ifdef KEGA_NETPLAY_TEST_INPUTS
                qWarning("GGPO before-frame failure: %s",qPrintable(error));
#endif
                emit networkResyncRequested();return false;
            }
#ifdef KEGA_NETPLAY_TEST_INPUTS
            emit networkFrameReady(NetplayTimeline::frameBytes(networkEpoch,networkPosition,input));
#endif
            frameControls=input; NetplayTimeline::apply(host,input); return true;
        }
        const auto local=liveInput();
        auto effective=local;
        if (scripts.hasScripts() && !movie.readOnly()) {
            scriptPolicy();
            scripts.beforeFrame(host,scriptGeneration,host.runClock().frames,effective);
            publishScriptUpdates();
        }
        // Consume physical mouse motion, never a scripted replacement delta.
        if (tas.active() ? tas.beforeFrame(effective,error,&frameControls) : movie.beforeFrame(effective, error, &frameControls)) {
            consumeMouseInput(local);
            syncScriptAccess();
            if (scripts.hasScripts()) scripts.beginAccessFrame(host,host.runClock().frames+1);
            return true;
        }
        if(tas.active()){tasError=error;tasStatusDirty=true;}
        paused = true; frameAdvanceHeld_.store(false);
        clearAudio(); emit pausedChanged(true);
        if (movie.recording() && !error.isEmpty()) {
            QString saveError;
            if (movie.finish(false,saveError)) {
                achievementSuppressed = false; achievements.reset(); achievements.refresh();
                movieBoundary();
                error += Localization::text(QStringLiteral("\nЗаписанная часть записи сохранена; игра оставлена на паузе."));
            } else error += QStringLiteral("\n") + saveError;
        }
        if (!error.isEmpty()) emit errorOccurred(error);
        return false;
    };
    auto afterFrame = [&] {
        if (inputDisplayEnabled) frameInput = host.inputDisplay();
        if(networkMode) {
            QString error;
            if(!networkTimeline.afterFrame(error)){
                networkReady=false;
#ifdef KEGA_NETPLAY_TEST_INPUTS
                qWarning("GGPO after-frame failure: %s",qPrintable(error));
#endif
                emit networkResyncRequested();
            }
            if (networkReady) networkTimeline.processConfirmedAchievements(evaluateConfirmedAchievements);
            ++networkPosition;return;
        }
        if(tas.active()) {tas.afterFrame();tasStatusDirty=true;}
        else movie.afterFrame();
        if (movie.mode() == MovieSession::Finished && !tas.recording()) {
            paused = true; frameAdvanceHeld_.store(false);
            clearAudio(); emit pausedChanged(true); movieStatus(true);
            emit actionNotice(Localization::text(QStringLiteral("Воспроизведение завершено")));
        } else movieStatus();
    };
    auto captureVideo = [&] {
        if (!videoPending || !videoRecorder.accepting()) return;
        const auto image = host.recordingFrame();
        if (image.isNull()) {
            videoRecorder.abort(Localization::text(QStringLiteral("Не удалось получить исходный кадр игры.")));
        } else if (!videoRecorder.submit(image,host.audio(),host.sampleRate(),host.fps())) {
            if (videoRecorder.accepting()) videoRecorder.abort(Localization::text(QStringLiteral(
                "Запись видео остановлена: кодирование или диск не успевают за игрой. Записанная часть сохранена.")));
        }
        if (!videoRecorder.accepting()) host.setRecordingVideoEnabled(false);
    };
    auto captureHistory = [&] {
        auto state = movie.active() ? movie.captureRewind() : host.captureRewindState();
        if (state.isEmpty()) return state;
        const auto progress = achievementSuppressed ? QByteArray() : achievements.saveProgress(false);
        if (!progress.isEmpty()) {
            QByteArray wrapped("KRACHRW1",8);
            wrapped.reserve(16+state.size()+progress.size());
            for (quint32 length : {quint32(state.size()),quint32(progress.size())}) {
                const auto encoded = qToBigEndian(length);
                wrapped.append(reinterpret_cast<const char*>(&encoded),4);
            }
            wrapped += state; wrapped += progress;
            state=std::move(wrapped);
        }
        return state;
    };
    auto historyPayload = [](const QByteArray& packed, QByteArray& state, QByteArray& progress) {
        const auto& payload=packed;
        state = payload;
        progress.clear();
        if (!payload.startsWith("KRACHRW1")) return true;
        if (payload.size() < 16) return false;
        const auto stateSize = qFromBigEndian<quint32>(payload.constData()+8);
        const auto progressSize = qFromBigEndian<quint32>(payload.constData()+12);
        if (progressSize > 2*1024*1024 || quint64(stateSize)+progressSize+16 != quint64(payload.size())) return false;
        state = payload.mid(16,stateSize); progress = payload.mid(16+stateSize,progressSize);
        return true;
    };
    auto restoreHistory = [&](const QByteArray& packed, QString& error) {
        if(networkMode && packed.startsWith("KRGGORW1")) {
            networkRewindLinkPreview.clear();return host.restoreMovieState(packed.mid(8),error,true);
        }
        if(networkMode && packed.startsWith("KRGGORW2")) {
            LinkPreviewGeometry geometry;
            const auto bytes=packed.mid(8,LinkPreviewBytes);
            if(packed.size()<=8+LinkPreviewBytes || !linkPreviewGeometry(bytes,geometry))return false;
            if(!host.restoreMovieState(packed.mid(8+LinkPreviewBytes),error,true))return false;
            networkRewindLinkPreview=bytes;return true;
        }
        QByteArray state, progress;
        if (!historyPayload(packed,state,progress)) return false;
        const bool ok = movie.active() ? movie.restoreRewind(state,error) : host.restoreRewindState(state);
        if (ok) achievements.restoreProgress(progress,true);
        return ok;
    };
    // Capture on the emulation thread. Only immutable, completed frames
    // (confirmed frames in netplay) can enter the single compression slot.
    auto recordHistory = [&] {
        if(networkMode==1) {
            NetRollbackSession::RewindFrame frame;
            while(networkTimeline.takeConfirmedHistory(frame)) {
                QImage image=frame.image;QByteArray geometry;
                if(host.linkCableEnabled() && !frame.replay) {
                    if(frame.secondImage.isNull())return false;
                    image=combineLinkPreview(frame.image,frame.aspect,frame.secondImage,frame.secondAspect,geometry);
                    if(image.isNull())return false;
                }
                QByteArray packed(geometry.isEmpty()?"KRGGORW1":"KRGGORW2",8);
                packed.reserve(8+geometry.size()+frame.state.size());packed+=geometry;packed+=frame.state;
                if(frame.replay) {
                    if(!history.queueReplay(packed,frame.aspect,frame.controls,&frame.input,frame.twoFields,{}))return false;
                } else if(!history.buffer().capture(packed,image,frame.aspect,&frame.input))return false;
            }
            return true;
        }
        const auto state = captureHistory();
        const auto* display = inputDisplayEnabled ? &frameInput : nullptr;
        if (needsFirstPicture) {
            needsFirstPicture = false;
            return history.buffer().capture(state,host.frame(),host.aspectRatio(),display,scripts.captureTimeline());
        }
        return history.queueReplay(state,host.aspectRatio(),frameControls,display,host.rewindPreviewNeedsPair(),
                                   scripts.captureTimeline());
    };
    // Capture the pre-input state once when a new local timeline starts.
    // At power-on the core has not delivered its first picture yet.
    auto seedHistory = [&] {
        if (history.hasHistory() || !historyHealthy) return;
        // The first produced picture may use startup raster/viewport data that
        // native states do not retain. Keep that single boundary picture exact.
        QImage frame = host.frame();
        needsFirstPicture = frame.width() <= 1 || frame.height() <= 1;
        if (frame.isNull()) {
            frame = QImage(1,1,QImage::Format_RGB32);
            frame.fill(Qt::black);
        }
        historyHealthy = history.buffer().capture(captureHistory(),frame,host.aspectRatio(),
                                        inputDisplayEnabled ? &frameInput : nullptr,scripts.captureTimeline());
    };
    auto restorePreviousFrame = [&](bool exactStep, int steps = 1) {
        QByteArray state, restoredScriptData, previewAudio;
        const bool captureAudio = !exactStep && rewindAudioEnabled;
        QImage frame;
        double aspect = 4.0 / 3.0;
        InputDisplayState previousInput;
        const bool needInput = inputDisplayEnabled || networkMode == 1;
        RewindBuffer::ReplayFrame replay;
        if (!history.buffer().stepBack(state,frame,aspect,steps,needInput ? &previousInput : nullptr,&replay,&restoredScriptData)) return false;
        if (!ScriptRuntime::validateTimeline(restoredScriptData)) {
            clearHistory(); historyHealthy=false;
            return false;
        }
        QString error;
        bool previewRestored = true;
        if (!replay.previousState.isEmpty()) {
            host.beginRewindPreview();
            QByteArray coreState, ignoredProgress;
            previewRestored = networkMode ? restoreHistory(replay.previousState,error) :
                historyPayload(replay.previousState,coreState,ignoredProgress) &&
                (movie.active() ? movie.restoreRewindCore(coreState,error) : host.restoreRewindState(coreState));
            if (previewRestored) {
                // Rendering must use the actual recorded controls, including mouse
                // deltas. Never consume live input or append/branch the movie here.
                auto runInput = [&](const MovieInput& controls, bool singleField, bool publish) {
                    if (controls.commands & MovieTape::SoftReset) host.reset();
                    NetplayTimeline::apply(host,controls);
                    host.runRewindPreviewFrame(true,singleField,publish,captureAudio && publish);
                };
                if (replay.firstFieldControls) runInput(*replay.firstFieldControls,false,false);
                runInput(replay.controls,replay.singleFieldFallback,true);
                if (captureAudio) previewAudio = host.audio();
                frame = host.frame(); aspect = host.aspectRatio();
                if(networkMode && host.linkCableEnabled()) {
                    frame=combineLinkPreview(host.frameForLinkRole(1),host.aspectRatioForLinkRole(1),
                        host.frameForLinkRole(2),host.aspectRatioForLinkRole(2),networkRewindLinkPreview);
                    aspect=host.aspectRatioForLinkRole(1);
                }
                previewRestored = !frame.isNull();
            }
        }
        // Restore canonical post-frame core, battery, clock, achievement progress
        // and movie position even if preview generation failed partway through.
        const auto regeneratedGeometry = networkMode && !replay.previousState.isEmpty()
            ? networkRewindLinkPreview : QByteArray();
        bool restored = restoreHistory(state,error);
        if (!replay.previousState.isEmpty()) host.endRewindPreview();
        if (restored) {
            scripts.invalidateTimeline(false);
            restored = scripts.restoreTimeline(restoredScriptData);
        }
        if (restored) ++scriptGeneration;
        if(restored && !regeneratedGeometry.isEmpty())networkRewindLinkPreview=regeneratedGeometry;
        if (!restored || !previewRestored) {
            if (restored) scriptEvent(ScriptEvent::Rewind,false);
            clearHistory(); historyHealthy = false;
            emit errorOccurred(Localization::text(QStringLiteral("Ядро отклонило состояние перемотки. История очищена.")));
            return false;
        }
        if (needInput) frameInput = previousInput == InputDisplayState{}
            ? host.inputDisplay(false) : previousInput;
        if (!networkMode) {
            host.restoreFramePreview(frame,aspect);
            needsFirstPicture = frame.width() <= 1 || frame.height() <= 1;
        }
        const auto selected = selectLinkPreview(frame,networkRewindLinkPreview,networkRole_.load(),aspect);
        scriptEvent(ScriptEvent::Rewind);
        if (!selected.isNull()) presentFrame(selected,aspect,{},host.inputViewport(),scriptOverlay);
        if (networkMode) { networkRewindImage = frame; networkRewindAspect = aspect; }
        if (captureAudio) {
            const auto pcm = rewindAudio.convert(previewAudio,host.sampleRate());
            if (!pcm.isEmpty()) emit audioSamples(pcm,host.sampleRate());
        }
        movieStatus(exactStep && movie.active());
        refreshMegaLdSide();
        return true;
    };
    const auto canWriteDebugMemory = [&] {
        return host.loaded() && paused && !frameRequested && !rewind_.load() &&
               !host.debuggerFramePending() && !achievementHardcore && !networkMode &&
               !movie.active() && !videoExport;
    };
    auto processInspection = [&] {
        if (inspectionWriteRequested_.load()) {
            std::optional<DebugMemoryWrite> write;
            {
                std::lock_guard<std::mutex> lock(inspectionMutex_);
                write.swap(inspectionWrite_);
                inspectionWriteRequested_.store(false);
            }
            if (write) {
                QString error;
                if (!canWriteDebugMemory()) {
                    error = Localization::text(QStringLiteral(
                        "Изменение доступно на паузе, вне записи и воспроизведения ввода."));
                } else if (host.writeInspectionMemory(*write, error)) {
                    clearHistory();
                    clearAudio();
                    inspectionRequested_.store(true);
                }
                emit debugMemoryWriteFinished(error);
            }
        }
        if (inspectionRequested_.load()) {
            DebugInspectionRequest request;
            {
                std::lock_guard<std::mutex> lock(inspectionMutex_);
                request = inspectionRequest_;
                inspectionRequested_.store(false);
            }
            if (request.parts) {
                DebugInspectionSnapshot snapshot;
                if (achievementHardcore || videoExport) {
                    snapshot.serial = request.serial;
                    snapshot.parts = request.parts;
                    snapshot.generation = host.inspectionGeneration();
                    snapshot.status = Localization::text(achievementHardcore
                        ? QStringLiteral("Просмотр состояния недоступен в Hardcore.")
                        : QStringLiteral("Просмотр состояния недоступен при экспорте видео."));
                } else {
                    snapshot = host.inspect(request);
                    snapshot.canEdit = !snapshot.writableDomains.isEmpty() && canWriteDebugMemory();
                }
                bool notify = false;
                {
                    std::lock_guard<std::mutex> lock(inspectionMutex_);
                    // Discard a result if its viewer closed or changed meanwhile.
                    if (inspectionRequest_.parts && inspectionRequest_.serial == request.serial) {
                        inspectionSnapshot_ = std::move(snapshot);
                        notify = !inspectionSnapshotPending_;
                        inspectionSnapshotPending_ = true;
                    }
                }
                if (notify) emit inspectionReady();
            }
        }
    };
    auto processTrace = [&] {
        const bool forbidden=achievementHardcore || networkMode || videoExport;
        if (forbidden) { host.traceDisableExceptions(); if (host.traceActive()) host.traceStop(); }
        const bool exception=host.takeExceptionNotification();
        if (!traceRequested_.load() && !exception) return;
        std::deque<DebugTraceCommand> commands;
        {
            std::lock_guard<std::mutex> lock(traceMutex_);
            commands.swap(traceCommands_);
            traceRequested_.store(false);
        }
        QString error;
        for(const auto& command:commands) {
            if(forbidden && (command.kind==DebugTraceCommand::Start ||
                (command.kind==DebugTraceCommand::Exceptions && command.exceptionsEnabled))) {
                error=Localization::text(QStringLiteral(
                    "Трассировка недоступна в Hardcore, сетевой игре и при экспорте видео."));
                continue;
            }
            QString failure;
            if(!host.traceCommand(command,failure)) error=failure;
        }
        auto snapshot=host.traceSnapshot();
        if(forbidden) {
            snapshot.available=false;snapshot.canNavigate=false;snapshot.exceptionsAvailable=false;
            if(error.isEmpty())error=Localization::text(QStringLiteral(
                "Трассировка недоступна в Hardcore, сетевой игре и при экспорте видео."));
        }
        if(!error.isEmpty())snapshot.status=error;
        bool notify;
        {
            std::lock_guard<std::mutex> lock(traceMutex_);
            traceSnapshot_=std::move(snapshot);
            notify=!traceSnapshotPending_;traceSnapshotPending_=true;
        }
        if(notify)emit traceReady();
    };
    auto processCoverage = [&] {
        const bool forbidden=achievementHardcore || networkMode || videoExport;
        if (forbidden && host.coverageActive())host.coverageStop();
        if (!coverageRequested_.load())return;
        std::deque<DebugCoverageCommand> commands;
        {
            std::lock_guard<std::mutex> lock(coverageMutex_);
            commands.swap(coverageCommands_);coverageRequested_.store(false);
        }
        QString error;
        for(const auto& command:commands) {
            if(forbidden && command.kind==DebugCoverageCommand::Start) {
                error=Localization::text(QStringLiteral(
                    "Учёт кода и данных недоступен в Hardcore, сетевой игре и при экспорте видео."));
                continue;
            }
            QString failure;
            if(!host.coverageCommand(command,failure))error=failure;
        }
        auto snapshot=host.coverageSnapshot();
        if(forbidden) {
            snapshot.available=false;snapshot.canNavigate=false;
            if(error.isEmpty())error=Localization::text(QStringLiteral(
                "Учёт кода и данных недоступен в Hardcore, сетевой игре и при экспорте видео."));
        }
        if(!error.isEmpty())snapshot.status=error;
        bool notify;
        {
            std::lock_guard<std::mutex> lock(coverageMutex_);
            coverageSnapshot_=std::move(snapshot);
            notify=!coverageSnapshotPending_;coverageSnapshotPending_=true;
        }
        if(notify)emit coverageReady();
    };
    struct PendingDebugFrame {
        bool active=false, manual=false, fast=false, present=true;
        int speedPercent=100, factor=1;
    } debugFrame;
    quint64 configureReplyId = 0;
    bool configureReplyAccepted = false;
    QString configureReplyError;
    auto publishDebugger = [&](const QString& error = QString()) {
        auto snapshot=host.debuggerSnapshot();
        if (configureReplyId) {
            if (!configureReplyAccepted && configureReplyError.isEmpty() && !error.isEmpty()) configureReplyError=error;
            snapshot.configureRequestId=configureReplyId;
            snapshot.configureAccepted=configureReplyAccepted;
            snapshot.configureError=configureReplyError;
        }
        if (snapshot.attached && !snapshot.partialFrame && paused && !host.debuggerRunRequested()) snapshot.stopped=true;
        const bool editAllowed=paused && !achievementHardcore && !networkMode && !videoExport && !movie.active();
        snapshot.canEdit=snapshot.canEdit && editAllowed;
        if(!snapshot.canEdit)snapshot.writableRegisters.clear();
        snapshot.linkSupported=snapshot.linkSupported && !achievementHardcore && !networkMode && !videoExport && !movie.active();
        if (!error.isEmpty()) snapshot.status=error;
        bool notify;
        {
            std::lock_guard<std::mutex> lock(debuggerMutex_);
            debuggerSnapshot_=std::move(snapshot);
            notify=!debuggerSnapshotPending_;debuggerSnapshotPending_=true;
        }
        if (notify) emit debuggerReady();
    };
    QVector<ScriptControl> scriptSteps;
    auto movieWaitsFor = [&](const ScriptControl& control) {
        return movieFile && movieFile->control.run && movieFile->control.run == control.run;
    };
    auto finishFramePipeline = [&] {
        if (!debugFrame.active) return;
        const auto context=debugFrame;debugFrame.active=false;
        scripts.endAccessFrame();
        scriptSteps.erase(std::remove_if(scriptSteps.begin(),scriptSteps.end(),
            [&](const auto& step) { return !movieWaitsFor(step); }),scriptSteps.end());
        const auto observeCommittedFrame = [&] {
            if (!scripts.hasScripts()) { scriptOverlay.reset(); return; }
            if (achievementHardcore || videoExport) {
                stopScripts(Localization::text(QStringLiteral("Lua недоступен в Hardcore и при экспорте видео.")));
                return;
            }
            scriptPolicy();
            scriptOverlay=scripts.event(ScriptEvent::Frame,host,scriptGeneration,
                host.runClock().frames,int(host.inspectionPresentedInstance()),context.present,&frameControls);
            if(tas.active() && scripts.hasTimelineData() && tas.wantsTimeline())tas.rememberTimeline(scripts.captureTimeline());
            publishScriptUpdates();
        };
        if (context.manual) {
            captureVideo();
            if (!achievementSuppressed && !networkMode) achievements.frame();
            afterFrame();
            observeCommittedFrame();
            if (host.isCd() && host.discEjected() != lastDiscEjected) { clearHistory(); discStatus(); cheatStatus(); }
            if (optionsPending) optionsPending = false;
            if ((historyEnabled || manualHistory) && historyHealthy && !recordHistory()) {
                history.clear(); historyHealthy = false;
            }
            presentHostFrame();
            clearAudio(); pacer.reset(nowNs());
            if (host.debuggerRunRequested()) waiter.waitUntil(nowNs()+qint64(1000000000.0/host.fps()));
            return;
        }
        const bool fast=context.fast, present=context.present;
        const int speedPercent=context.speedPercent, factor=context.factor;
        captureVideo();
        if (metricsWindowRunning) metrics.recordFrame();
        if (!achievementSuppressed && !networkMode) achievements.frame();
        afterFrame();
        observeCommittedFrame();
        if (host.isCd() && host.discEjected() != lastDiscEjected) {
            clearHistory(); discStatus();
        }
        if (optionsPending) {
            optionsPending = false; clearAudio(); pacer.reset(nowNs());
        }
        if (!fast && historyEnabled && historyHealthy) {
            if (!recordHistory()) {
                history.clear(); historyHealthy = false;
                emit notification(Localization::text(QStringLiteral("История перемотки недоступна для текущей игры.")));
            }
        }
        if (present) {
            presentHostFrame();
            nextPresentationNs = nowNs() + 16666667; // Fast-forward display stays near60Hz, independent of emulation speed.
        }
        if (!fast && !paused && !host.audio().isEmpty()) {
            if (speedPercent == 100) emit audioSamples(host.audio(),host.sampleRate());
            else if (speedPercent > 100) emit audioSamples(resampler.convert(host.audio(),speedPercent),host.sampleRate());
            else slowAudio = resampler.convert(host.audio(),speedPercent);
        } else slowAudio.clear();
        const double clockScale = fast ? 1.0 : pacer.audioPeriodScale(nowNs(),audioFeedbackNs_.load(),
            audioQueueUs_.load(),audioTargetUs_.load(),audioClockAvailable_.load());
        if (factor != 0) {
            const auto period = qint64(100000000000.0 * clockScale / (host.fps() * factor * speedPercent));
            const auto ready = nowNs();
            auto deadline = pacer.next(ready,period);
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
            const bool syncInput = !fast && speedPercent == 100 && !networkMode && !videoExport &&
                                   !tas.active() && !paused && frameDisplay_.refresh && factor == 1;
#endif
#ifdef Q_OS_WIN
            if (syncInput) {
                deadline = displayPacer.schedule(pacer, ready, deadline, period, frameDisplay_.blank,
                                                 frameDisplay_.refresh, audioClockAvailable_.load() &&
                                                 ready - audioFeedbackNs_.load() < 250000000 ? audioQueueUs_.load() : 0,
                                                 frameDisplay_.windowed);
            } else displayPacer.reset();
#endif
#ifdef Q_OS_ANDROID
            if (syncInput)
                deadline = AndroidVideo::PresentationClock::inputDeadline(
                    ready, deadline, period, frameDisplay_.blank, frameDisplay_.refresh);
            if (!fast && speedPercent == 100 && host.has32x())
                frameCpus.frame(deadline-ready,period);
#endif
            if (speedPercent < 100 && !paused) {
                slowDeadlineNs = deadline;
                slowStartNs = deadline - period;
                slowOffset = 0;
            } else waiter.waitUntil(deadline);
        } else pacer.reset(nowNs());
    };
    auto stoppedInDebugger = [&] {
        if(tas.active()) {
            TasCommand pause;pause.kind=TasCommand::Play;pause.value=0;
            tas.command(pause,tasError);tasStatusDirty=true;
        }
        paused=true;emit pausedChanged(true);
        if (!effectivePaused) {effectivePaused=true;emit effectivePauseChanged(true);}
        clearAudio();pacer.reset(nowNs());
        resetMetrics();publishDebugger();processTrace();
    };
    // Lua sees complete canonical states only. Snapshot bytes are owned and
    // budgeted by the runtime; no file I/O or second emulation session is used.
    auto publishMovieTopology = [&] {
        if (inputDisplayEnabled) { frameInput = host.inputDisplay(false); publishInput(); }
        const bool sms = host.isMasterSystem();
        if (sms != masterSystem) { masterSystem = sms; emit masterSystemChanged(sms); }
        const bool gg = host.isGameGear();
        if (gg != gameGear) { gameGear = gg; emit gameGearChanged(gg); }
        if (heartBeat_.exchange(host.hasHeartBeat()) != host.hasHeartBeat()) emit heartBeatChanged(host.hasHeartBeat());
        const bool jcart = host.hasJCart();
        if (jcart_.exchange(jcart) != jcart) emit jcartChanged(jcart);
        const auto adapter = int(host.controllerAdapter());
        const auto players = host.controllerPlayerCount();
        const auto oldAdapter = controllerAdapter_.exchange(adapter);
        const auto oldPlayers = controllerPlayerCount_.exchange(players);
        if (oldAdapter != adapter || oldPlayers != players) emit controllerTopologyChanged(adapter,players);
        updateDebugControls();
        publishClock(true);
    };
    auto completeMovieStart = [&](Type type, quint64 preserveRun = 0) {
        scriptMoviePath = preserveRun != 0;
        achievementSuppressed = type != Type::MovieRecord;
        achievements.reset(); achievements.refresh();
        releaseButtons(); movieBoundary(preserveRun); optionsPending = false;
        scriptOverlay.reset(); ++scriptGeneration;
        if (!preserveRun || movie.mode() == MovieSession::Finished) {
            paused = movie.mode() == MovieSession::Finished;
            emit pausedChanged(paused);
        }
        if (type == Type::MoviePlay || type == Type::MovieResume) scripts.restoreTimeline({});
        scriptEvent(type == Type::MovieRecord ? ScriptEvent::Reset : ScriptEvent::LoadState);
        if ((type == Type::MoviePlay || type == Type::MovieResume) &&
            !host.movieCompatibilityWarning().isEmpty()) {
            emit movieCompatibilityWarning(host.movieCompatibilityWarning());
            emit notification(host.movieCompatibilityWarning());
        }
    };
    auto completeMovieStop = [&](bool takeOver, quint64 preserveRun = 0) {
        scriptMoviePath = false;
        scriptOverlay.reset(); ++scriptGeneration;
        if (preserveRun) {
            scriptMachineRevision_.fetch_add(1);
            emit scriptsContextChanged();
        }
        achievementSuppressed = false; achievements.reset(); achievements.refresh();
        movieBoundary(preserveRun); cheatStatus(); discStatus();
        if (takeOver) { paused = false; emit pausedChanged(false); }
        publishMovieTopology();
        if (paused && !host.frame().isNull()) presentHostFrame();
    };
    auto reportScriptMovieError = [&](const ScriptControl& control, const QString& error) {
        scriptMovieError = error;
        scripts.movieFailed(control,error);
        publishScriptUpdates();
    };
    const auto rejectMovie = [&](ScriptMovieAction action) -> const char* {
        if (!host.loaded() || networkMode || achievementHardcore || videoExport || tas.active())
            return "Movie control is unavailable in this session";
        if (movieFile) return "A movie operation is pending";
        if (detachedMovie.tape)
            return action == ScriptMovieAction::Stop ? nullptr : "Retry saving the previous recording first";
        switch (action) {
        case ScriptMovieAction::Record: case ScriptMovieAction::Play: case ScriptMovieAction::Resume:
            return movie.active() ? "Finish the current input recording or playback first" : nullptr;
        case ScriptMovieAction::Rerecord: case ScriptMovieAction::TakeOver:
            return movie.readOnly() ? nullptr : "Start input playback first";
        case ScriptMovieAction::Stop:
            return movie.active() ? nullptr : "No input recording or playback is active";
        }
        return "Unknown movie operation";
    };
    auto startMovieSave = [&](const ScriptControl& control, QString& error) {
        const bool starting = !detachedMovie.tape;
        if (starting) {
            auto tape = std::make_shared<MovieTape>();
            const QString path = movie.path();
            const bool requiresNewFile = movie.requiresNewFile();
            if (!movie.detachRecording(*tape,error)) {
                if (error.isEmpty()) error = QStringLiteral("Could not capture the end of the recording");
                return false;
            }
            detachedMovie = {path,std::move(tape),scriptMoviePath,requiresNewFile};
        }
        scriptMovieError.clear();
        try {
            auto future = submitMovieFileTask(movieFilePool,[recording = detachedMovie] {
#ifdef KEGA_LUA_MOVIE_TESTS
                delayMovieFileOperationForTest();
#endif
                MovieFileResult result;
                const QFileInfo target(recording.path);
                if ((target.exists() && !target.isFile()) ||
                    (recording.scriptPath &&
                     (target.isSymLink() ||
                      target.absolutePath() != QDir(target.absolutePath()).canonicalPath()))) {
                    result.error = QStringLiteral("Movie output path is unavailable or no longer a regular path");
                } else {
                    recording.tape->save(recording.path,result.error,recording.requiresNewFile);
                }
                return result;
            });
            movieFile.emplace(MovieFileRequest{control,0,0,true,std::move(future)});
            scripts.waitForMovie(control.run);
        } catch (const std::system_error&) {
            error = QStringLiteral("Unable to start the movie file worker");
        }
        publishMovieFileStatus();
        if (starting) completeMovieStop(false,control.run);
        return error.isEmpty();
    };
    auto processMovieFile = [&] {
        if (!movieFile || movieFile->future.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto request = std::move(*movieFile);
        movieFile.reset();
        scripts.waitForMovie(0);
        MovieFileResult result;
        try {
            result = request.future.get();
        } catch (const std::exception&) {
            result.error = QStringLiteral("The movie file worker failed");
        }
        if (request.saving) {
            if (result.error.isEmpty()) detachedMovie = {};
            else {
                reportScriptMovieError(request.control,result.error);
                if (guiMovieSaveRequested || !scripts.ownsControl(request.control)) emit errorOccurred(result.error);
            }
            guiMovieSaveRequested = false;
            publishMovieFileStatus();
            movieStatus(true);
            return;
        }
        if (!scripts.ownsControl(request.control)) { publishMovieFileStatus(); return; }
        const auto action = request.control.movieAction;
        if (request.revision != scriptMachineRevision_.load() || request.generation != scriptGeneration ||
            host.debuggerFramePending()) {
            result.error = QStringLiteral("The movie request was cancelled because the emulation context changed");
        } else if (const auto* reason = rejectMovie(action)) result.error = QString::fromLatin1(reason);
        if (result.error.isEmpty()) {
            const Type type = action == ScriptMovieAction::Record ? Type::MovieRecord
                : action == ScriptMovieAction::Rerecord ? Type::MovieFork
                : action == ScriptMovieAction::Resume ? Type::MovieResume : Type::MoviePlay;
            const bool ok = type == Type::MovieRecord ? movie.startRecording(result.path,result.error,false)
                : type == Type::MovieFork ? movie.rerecord(result.path,result.error,false)
                : movie.playPrepared(result.path,std::move(*result.tape),type == Type::MovieResume,result.error);
            loaded_.store(host.loaded());
            if (ok) {
                scriptMachineRevision_.fetch_add(1);
                emit scriptsContextChanged();
                completeMovieStart(type,request.control.run);
                if (paused && !host.frame().isNull()) presentHostFrame();
                discStatus(); cheatStatus(); publishMovieTopology();
            } else {
                if (!host.loaded()) { emit gameClosed(); stopScripts(result.error); }
                if (result.error.isEmpty()) result.error = QStringLiteral("Unable to apply the movie operation");
            }
        }
        if (!result.error.isEmpty()) reportScriptMovieError(request.control,result.error);
        publishMovieFileStatus();
        if (movie.mode() == MovieSession::Finished) {
            for (const auto& step : scriptSteps)
                scripts.controlFailed(step,QStringLiteral("Input playback has finished"));
            scriptSteps.clear();
        }
    };
    ScriptHostServices scriptServices;
    scriptServices.movieStatus = [&] {
        constexpr std::array modes{"off","recording","playback","finished"};
        return ScriptMovieStatus{modes[size_t(movie.mode())],movie.position(),movie.length(),movie.frameRate(),
            movie.path(),scriptMovieError,movie.id().toHex(),movieFile.has_value()};
    };
    scriptServices.movieRejection = rejectMovie;
    scriptServices.captureSave = [&](qsizetype remaining, QString& error) -> QByteArray {
        if (!host.loaded() || networkMode || achievementHardcore || videoExport ||
            host.debuggerFramePending()) {
            error=QStringLiteral("Temporary saves are unavailable in this context"); return {};
        }
        const QByteArray scriptData=scripts.captureTimeline();
        const qsizetype scriptBytes=scriptData.isEmpty() ? 0 : ScriptStateEnvelope::HeaderBytes+scriptData.size();
        remaining-=scriptBytes;
        const QByteArray progress=achievementSuppressed ? QByteArray() : achievements.saveProgress(false);
        constexpr qsizetype headerSize=17;
        if (progress.size()>2*1024*1024 || remaining<=headerSize+progress.size()) {
            error=QStringLiteral("Temporary save memory limit exceeded"); return {};
        }
        QByteArray core=movie.active()
            ? movie.captureTemporaryState(error,remaining-headerSize-progress.size())
            : host.captureMovieState();
        if (core.isEmpty()) {
            if (error.isEmpty()) error=QStringLiteral("Could not capture temporary save");
            return {};
        }
        if (core.size()>remaining-headerSize-progress.size()) {
            error=QStringLiteral("Temporary save memory limit exceeded"); return {};
        }
        QByteArray packed("KRLUAS01",8);
        packed.reserve(headerSize+core.size()+progress.size());
        packed.append(char(movie.active()));
        for (quint32 length : {quint32(core.size()),quint32(progress.size())}) {
            const auto encoded=qToBigEndian(length);
            packed.append(reinterpret_cast<const char*>(&encoded),4);
        }
        packed+=core; packed+=progress;
        return ScriptStateEnvelope::wrap(packed,scriptData);
    };
    scripts.setHostServices(std::move(scriptServices));
    auto processScriptControls = [&] {
        scriptPolicy();
        quint64 repositionedBy=0;
        bool failed=false, mutated=false;
        for (const auto& control : scripts.takeControls()) {
            if (!scripts.ownsControl(control) || (repositionedBy && control.run!=repositionedBy)) continue;
            QString error;
            if (!host.loaded() || networkMode || achievementHardcore || videoExport || tas.active() ||
                host.debuggerFramePending()) {
                scripts.controlFailed(control,QStringLiteral("Script control is unavailable in this context"));
                failed=true;
                continue;
            }
            switch (control.type) {
            case ScriptControlType::MemoryWrite:
            case ScriptControlType::RegisterWrite: {
                if (movie.active()) {
                    error=QStringLiteral("Memory and register changes are unavailable during input recording or playback");
                    break;
                }
                bool changed=true, okay=false;
                if (control.type==ScriptControlType::MemoryWrite) {
                    char previous[KR_INSPECT_MAX_WRITE]{};
                    const auto count=control.bytes.size();
                    if (count>0 && count<=KR_INSPECT_MAX_WRITE &&
                        host.inspectionDomainWritable(control.instance,control.target) &&
                        host.inspectionRead(control.instance,control.target,control.offset,previous,size_t(count))) {
                        changed=std::memcmp(previous,control.bytes.constData(),size_t(count))!=0;
                        okay=!changed || host.inspectionWrite(control.instance,control.target,control.offset,
                                                             control.bytes.constData(),size_t(count));
                    }
                } else {
                    kr_debug_cpu registers{};
                    if (host.inspectionRegisterWritable(control.instance,control.target,control.registerName.constData()) &&
                        host.inspectionRegisters(control.instance,control.target,registers)) {
                        for (unsigned i=0;i<registers.count;++i)
                            if (control.registerName==registers.regs[i].name) changed=registers.regs[i].value!=control.valueBits;
                        okay=!changed || host.inspectionWriteRegister(control.instance,control.target,
                                                                     control.registerName.constData(),control.valueBits);
                    }
                }
                if (!okay) error=QStringLiteral("The core rejected the memory or register write");
                else if (changed) {
                    if (!mutated) {
                        scripts.discardSavedStates();
                        clearHistory();clearAudio();resetMetrics();pacer.reset(nowNs());
                        scriptOverlay.reset();++scriptGeneration;
                    }
                    mutated=true;
                }
                break;
            }
            case ScriptControlType::Movie: {
                const auto action = control.movieAction;
                if (const auto* reason = rejectMovie(action)) error = QString::fromLatin1(reason);
                else if ((action == ScriptMovieAction::Stop && movie.recording()) || detachedMovie.tape) {
                    if (startMovieSave(control,error)) repositionedBy = control.run;
                } else if (action == ScriptMovieAction::Stop || action == ScriptMovieAction::TakeOver) {
                    if (movie.finish(false,error)) {
                        scriptMovieError.clear();
                        completeMovieStop(action == ScriptMovieAction::TakeOver,control.run);
                        repositionedBy = control.run;
                    }
                } else {
                    scriptMovieError.clear();
                    const bool load = action == ScriptMovieAction::Play || action == ScriptMovieAction::Resume;
                    try {
                        auto future = submitMovieFileTask(movieFilePool,[root = dataPath_,name = control.bytes,load] {
#ifdef KEGA_LUA_MOVIE_TESTS
                            delayMovieFileOperationForTest();
#endif
                            return prepareScriptMovie(root,name,load);
                        });
                        movieFile.emplace(MovieFileRequest{control,scriptMachineRevision_.load(),scriptGeneration,
                                                           false,std::move(future)});
                        scripts.waitForMovie(control.run);
                        publishMovieFileStatus();
                    } catch (const std::system_error&) {
                        error = QStringLiteral("Unable to start the movie file worker");
                    }
                }
                if (!error.isEmpty()) reportScriptMovieError(control,error);
                break;
            }
            case ScriptControlType::FrameAdvance:
                if (movie.mode()==MovieSession::Finished && !movieWaitsFor(control))
                    error=QStringLiteral("Input playback has finished");
                else if (scriptSteps.size()<ScriptLimits::MaxScripts) scriptSteps.append(control);
                else error=QStringLiteral("Too many pending frame requests");
                break;
            case ScriptControlType::Pause:
                // Resuming a finished recording follows the explicit UI action.
                if (!control.value && movie.mode()==MovieSession::Finished) {
                    error=QStringLiteral("Input playback has finished"); break;
                }
                paused=control.value;
                clearAudio(); pacer.reset(nowNs()); emit pausedChanged(paused);
                break;
            case ScriptControlType::Reset:
                if (movie.active()) {
                    error=QStringLiteral("Finish input recording or playback before resetting"); break;
                }
                if (control.value && !host.hardReset(error)) {
                    loaded_.store(host.loaded());
                    if (!host.loaded()) emit gameClosed();
                    if (!scripts.compatible(host)) stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                    break;
                }
                if (!control.value) host.reset();
                if (!scripts.compatible(host)) {
                    stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                    break;
                }
                scripts.invalidateTimeline(control.value,control.run);
                repositionedBy=control.run;
                scriptSteps.clear(); scriptOverlay.reset(); ++scriptGeneration;
                achievements.reset(); clearHistory(); clearAudio(); resetMetrics();
                rewind_.store(false); rewindStatus(false); frameBackHeld_.store(false);
                pacer.reset(nowNs()); discStatus(); updateDebugControls();
                scriptEvent(ScriptEvent::Reset);
                break;
            case ScriptControlType::LoadState: {
                if (!control.snapshot) { error=QStringLiteral("Temporary save is empty"); break; }
                QByteArray packed, scriptData;
                if (!ScriptStateEnvelope::split(*control.snapshot,packed,scriptData) ||
                    !ScriptRuntime::validateTimeline(scriptData)) {
                    error=QStringLiteral("Invalid temporary script data"); break;
                }
                if (packed.size()<17 || !packed.startsWith("KRLUAS01") ||
                    (packed[8]!=char(0) && packed[8]!=char(1)) ||
                    bool(packed[8])!=movie.active()) {
                    error=QStringLiteral("Temporary save belongs to a different recording context"); break;
                }
                const auto coreSize=qFromBigEndian<quint32>(packed.constData()+9);
                const auto progressSize=qFromBigEndian<quint32>(packed.constData()+13);
                if (!coreSize || progressSize>2*1024*1024 ||
                    quint64(coreSize)+progressSize+17!=quint64(packed.size())) {
                    error=QStringLiteral("Invalid temporary save"); break;
                }
                const auto state=QByteArray::fromRawData(packed.constData()+17,coreSize);
                const bool restored=movie.active() ? movie.restoreTemporaryState(state,error)
                    : host.restoreMovieState(state,error);
                if (!restored) {
                    if (error.isEmpty()) error=QStringLiteral("Could not restore temporary save");
                    break;
                }
                if (!achievementSuppressed) achievements.restoreProgress(packed.mid(17+coreSize,progressSize),true);
                scripts.invalidateTimeline(false,control.run);
                scripts.restoreTimeline(scriptData);
                repositionedBy=control.run;
                scriptSteps.clear(); scriptOverlay.reset(); ++scriptGeneration;
                clearHistory(); clearAudio(); resetMetrics(); pacer.reset(nowNs());
                rewind_.store(false); rewindStatus(false); frameBackHeld_.store(false);
                frameAdvanceHeld_.store(false); frameRequested=false;
                if (inputDisplayEnabled) {frameInput=host.inputDisplay(false);publishInput();}
                scriptEvent(ScriptEvent::LoadState);
                // As with file loading, this is a predictive picture. The next
                // actual frame supplies matching script observations again.
                if (paused || backgroundPaused_.load()) {
                    if (host.previewLoadedState()) {
                        scriptOverlay.reset(); presentHostFrame();
                    } else {
                        // Failed prediction must not become the live timeline.
                        QString recovery;
                        const bool recovered=movie.active() ? movie.restoreTemporaryState(state,recovery)
                            : host.restoreMovieState(state,recovery);
                        if (!recovered) {
                            paused=true; emit pausedChanged(true);
                            error=QStringLiteral("Could not restore temporary save after preview failure: %1").arg(recovery);
                        } else error=QStringLiteral("Could not render temporary save preview");
                        loaded_.store(host.loaded());
                        if (!host.loaded()) {
                            emit gameClosed();
                            stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                        }
                    }
                }
                movieStatus(true); discStatus(); publishClock(true);
                break;
            }
            }
            if (!error.isEmpty() && control.type != ScriptControlType::Movie) {
                scripts.controlFailed(control,error); failed=true;
            }
        }
        if (mutated) {
            inspectionRequested_.store(true);
            if (host.debuggerAttached()) publishDebugger();
        }
        if ((failed || mutated) && host.loaded() && !networkRemoteRewinding) {
            scriptEvent(ScriptEvent::Draw);
            if (!host.frame().isNull()) presentHostFrame();
        }
        scriptSteps.erase(std::remove_if(scriptSteps.begin(),scriptSteps.end(),
            [&](const ScriptControl& request) { return !scripts.ownsControl(request); }),scriptSteps.end());
        syncScriptAccess();
        publishScriptUpdates();
    };
    auto publishTas = [&](bool force=false) {
        if(!force && nowNs()<nextTasStatus)return;
        auto snapshot=tas.snapshot();snapshot.error=tasError;
        tasActive_.store(snapshot.active);tasDirty_.store(snapshot.dirty);
        bool notify=false;{
            std::lock_guard<std::mutex> lock(tasMutex_);
            tasSnapshot_=std::move(snapshot);notify=!tasSnapshotPending_;tasSnapshotPending_=true;
        }
        if(notify)emit tasReady();
        nextTasStatus=nowNs()+100000000;tasStatusDirty=false;
    };
    auto presentTasBoundary = [&] {
        scripts.invalidateTimeline(true);scripts.restoreTimeline(tas.timelineAtCursor());++scriptGeneration;
        scriptEvent(ScriptEvent::LoadState);scriptMachineRevision_.fetch_add(1);emit scriptsContextChanged();
        presentHostFrame();publishClock(true);
    };
    auto applyTasCommand = [&](const TasCommand& request) {
        const auto before=tas.playbackStatus();
        const bool ok=tas.command(request,tasError);
        const auto after=tas.playbackStatus();
        // A seek to power-on can complete during the command itself, without an
        // advance slice. Publish that boundary just like an asynchronous seek.
        if(before.active && after.active && !after.seeking && after.frameValid &&
            (before.seeking || before.position!=after.position || before.revision!=after.revision ||
             request.kind==TasCommand::Seek || request.kind==TasCommand::Step))presentTasBoundary();
        return ok;
    };
    auto finishTas = [&](bool unload=false) {
        if(!tas.active() && !tas.busy())return true;
        QString error;if(!tas.close(error,unload)){tasError=error;publishTas(true);return false;}
        achievementSuppressed=false;achievements.reset();achievements.refresh();clearHistory();clearAudio();movieStatus(true);
        emit movieHardwareChanged(movie.controllers());
        paused=true;emit pausedChanged(true);publishTas(true);return true;
    };
    while (!quitting_.load()) {
        if(tasStatusDirty)publishTas();
        std::deque<Command> pending;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            while (!commands_.empty()) {
                queuedCheatBytes_ -= commands_.front().retainedCheatBytes;
                pending.push_back(std::move(commands_.front()));
                commands_.pop_front();
                // Execute a queued forward step before a following back, save or reset.
                if (!networkMode && pending.back().type == Type::FrameAdvance) break;
            }
        }
        if(!networkMode)frameRequested=false;
        // A suspended retro_run retains its entire CPU/device stack. Complete
        // that frame before state changes; never serialize an in-flight stack.
        const bool boundaryRequested=std::any_of(pending.begin(),pending.end(),
            [](const Command& command) {
                return command.type!=Type::Lua && !(command.type==Type::Tas && command.tas && command.tas->kind==TasCommand::Rows);
            }) ||
            rewind_.load() || frameBackHeld_.load();
        if (host.debuggerAttached() && boundaryRequested) {
            host.finishDebugFrame();finishFramePipeline();
        }
        std::deque<DebuggerCommand> debugCommands;
        {
            std::lock_guard<std::mutex> lock(debuggerMutex_);
            debugCommands.swap(debuggerCommands_);
        }
        for (const auto& command:debugCommands) {
            if ((command.kind==DebuggerCommand::Configure || command.kind==DebuggerCommand::Validate) && command.configureRequestId) {
                configureReplyId=command.configureRequestId;
                configureReplyAccepted=false;
                configureReplyError.clear();
            }
            if (command.kind==DebuggerCommand::Detach) {
                host.finishDebugFrame();finishFramePipeline();
                host.debuggerDetach();publishDebugger();continue;
            }
            if (achievementHardcore || networkMode || videoExport) {
                host.finishDebugFrame();finishFramePipeline();host.debuggerDetach();
                publishDebugger(Localization::text(QStringLiteral(
                    "Отладчик недоступен в Hardcore, сетевой игре и при экспорте видео.")));
                continue;
            }
            QString error;
            if ((command.kind==DebuggerCommand::WriteRegister || command.kind==DebuggerCommand::SetLink) &&
                (movie.active() || (command.kind==DebuggerCommand::WriteRegister && !paused))) {
                publishDebugger(Localization::text(QStringLiteral(
                    "Изменение доступно на паузе, вне записи и воспроизведения ввода.")));
                continue;
            }
            if(command.kind==DebuggerCommand::SetLink) {
                host.finishDebugFrame();finishFramePipeline();
                const bool attached=host.debuggerAttached();
                if(!host.setLinkCableEnabled(command.linkEnabled,error)) {publishDebugger(error);continue;}
                stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                clearHistory();clearAudio();resetMetrics();pacer.reset(nowNs());
                rewind_.store(false);rewindStatus(false);frameRequested=false;
                host.setLinkPresentationRole(1);
                loaded_.store(host.loaded());
                if(!host.loaded())emit gameClosed();
                else {
                    emit stateSlotsChanged(-1,host.occupiedStateSlots());
                    if(!host.frame().isNull())presentHostFrame();
                }
                if(attached)host.debuggerAttach(error);
                publishDebugger(error);continue;
            }
            if(tas.active() && (command.kind==DebuggerCommand::Continue || command.kind==DebuggerCommand::Pause ||
               command.kind==DebuggerCommand::StepInto || command.kind==DebuggerCommand::StepOver || command.kind==DebuggerCommand::StepOut)) {
                TasCommand play;play.kind=TasCommand::Play;play.value=1;
                if(!applyTasCommand(play)){publishDebugger(tasError);publishTas(true);continue;}
                tasStatusDirty=true;
            }
            if (!host.debuggerCommand(command,error)) {publishDebugger(error);continue;}
            if ((command.kind==DebuggerCommand::Configure || command.kind==DebuggerCommand::Validate) && command.configureRequestId)
                configureReplyAccepted=true;
            if(command.kind==DebuggerCommand::WriteRegister) {
                clearHistory();clearAudio();resetMetrics();
            }
            if (command.kind==DebuggerCommand::Continue) {
                paused=false;emit pausedChanged(false);clearAudio();pacer.reset(nowNs());
            } else if (command.kind==DebuggerCommand::Pause || command.kind==DebuggerCommand::StepInto ||
                       command.kind==DebuggerCommand::StepOver || command.kind==DebuggerCommand::StepOut) {
                paused=true;emit pausedChanged(true);frameRequested=host.debuggerRunRequested();
                clearAudio();pacer.reset(nowNs());
            }
            publishDebugger();
        }
        if (host.debuggerFramePending()) {
            if (!host.debuggerStopped()) {
                frameRequested=false;
                if (host.runDebugFrame()) {
                    finishFramePipeline();publishDebugger();
                } else {stoppedInDebugger();}
            }
            if (host.debuggerFramePending()) {
                // Read-only script startup waits for a complete frame; it must
                // not resume a stopped CPU just to inspect it. Stops need no
                // core access and can free their environments immediately.
                for (auto& command : pending) {
                    if(command.type==Type::Tas && command.tas && command.tas->kind==TasCommand::Rows) {
                        tas.command(*command.tas,tasError);publishTas(true);continue;
                    }
                    if (command.type!=Type::Lua || !command.script) continue;
                    if (command.script->action==ScriptAction::Run) continue;
                    const auto stop=command.script;
                    scripts.command(*stop,host);
                    syncScriptAccess();
                    for (auto& queued : pending)
                        if (queued.type==Type::Lua && queued.script &&
                            queued.script->action==ScriptAction::Run &&
                            (stop->action==ScriptAction::StopAll || queued.script->id==stop->id))
                            queued.script.reset();
                    command.script.reset();
                    scriptOverlay.reset();
                    publishScriptUpdates();
                    presentHostFrame();
                }
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    for (auto it=pending.rbegin();it!=pending.rend();++it)
                        if (it->type==Type::Lua && it->script) commands_.push_front(std::move(*it));
                }
                if (movieFile && movieFile->saving) processMovieFile();
                // No battery writes, preview frames or background hardware
                // setters while a CPU hook holds the native execution stack.
                processInspection();
                processTrace();
                processCoverage();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
        }
        if (paused && host.debuggerRunRequested() && !host.debuggerStopped()) frameRequested=true;
        // Read after the command boundary so a GUI shader switch preceding a
        // queued load/step applies to that frame, including while paused.
        // Presentation-only: never enters recordings or network commands.
        host.setSpriteOwnershipEnabled(spriteOwnershipEnabled_.load());
        for (const auto& command : pending) {
            QString error;
            // Export is a read-only pass over a fixed recording. GUI changes,
            // background pauses and input must not alter its deterministic timeline.
            if (videoExport && command.type != Type::Lua && command.type != Type::VideoStop && command.type != Type::RunTimer &&
                command.type != Type::InputDisplay &&
                command.type != Type::AchievementsResponse && command.type != Type::AchievementsRefresh)
                continue;
            if ((command.type==Type::Load || command.type==Type::Close) && videoRecorder.accepting())
                finishVideo();
            if (command.type==Type::Load || command.type==Type::Close || command.type==Type::NetMode)
                cheatSearch.clear();
            if(networkMode && (command.type==Type::Load || command.type==Type::Close))networkTimeline.stop();
            if(networkMode==2 && (command.type==Type::SaveFile || command.type==Type::RestoreFile)) {
                emit actionNotice(QStringLiteral("Сохранение в файл доступно только хосту онлайн-сессии.")); continue;
            }
            if(networkMode && (command.type==Type::MovieRecord || command.type==Type::MoviePlay ||
                command.type==Type::MovieResume || command.type==Type::MovieFork || command.type==Type::Disc)) {
                emit actionNotice(QStringLiteral("Завершите онлайн-сессию перед этим действием.")); continue;
            }
            if(networkMode==1 && command.networkAuthorized && command.type!=Type::Cheats && command.type!=Type::Save && command.type!=Type::NetStepHold && command.type!=Type::FrameAdvance && command.type!=Type::NetReverse &&
               command.type!=Type::Port && command.type!=Type::ControllerType && command.type!=Type::ControllerKind &&
               command.type!=Type::Region && command.type!=Type::CdLoading && command.type!=Type::SpriteLimit &&
               command.type!=Type::DiscIndex && command.type!=Type::Eject)
                networkDirty=true;
            if (achievementHardcore) {
                const bool prohibited = command.type == Type::Restore || command.type == Type::RestoreFile || command.type == Type::FrameAdvance || command.type == Type::FrameBack ||
                    command.type == Type::MoviePlay || command.type == Type::MovieResume || command.type == Type::MovieFork ||
                    command.type == Type::Cheats || command.type == Type::Region ||
                    (command.type == Type::Checksum && command.value) ||
                    (command.type == Type::CdLoading && command.value) ||
                    (command.type == Type::SpriteLimit && command.value);
                if (prohibited) {
                    achievementStatusOverride = Localization::text(QStringLiteral("Это действие недоступно в Hardcore. Переключите режим в настройках достижений."));
                    achievements.refresh(); continue;
                }
            }
            if(command.type==Type::Tas && command.tas) {
                const auto& request=*command.tas;
                tasError.clear();const bool wasActive=tas.active();
                if(request.kind==TasCommand::Rows) {
                    tas.command(request,tasError);publishTas(true);continue;
                }
                if(networkMode || achievementHardcore || videoExport || videoPending || movieFile || detachedMovie.tape) {
                    tasError=Localization::text(QStringLiteral("TAS недоступен в сети, Hardcore и во время файловых операций или видеозаписи."));
                } else if(request.kind==TasCommand::Close) {
                    finishTas();
                } else {
                    host.finishDebugFrame();finishFramePipeline();
                    if(!applyTasCommand(request)) { /* publish the actual error below */ }
                    if(tas.active()) {
                        achievementSuppressed=true;
                        const bool nextPause=!tas.playing();
                        if(nextPause!=paused || tas.seeking() || !wasActive)clearAudio();
                        if(nextPause!=paused) {paused=nextPause;emit pausedChanged(paused);}
                        if(!wasActive) {
                            clearHistory();rewind_.store(false);emit rewindingChanged(false);
                            presentHostFrame();publishClock(true);
                            releaseButtons();scripts.invalidateTimeline(true);scripts.restoreTimeline({});scriptOverlay.reset();++scriptGeneration;
                            movieStatus(true);emit movieHardwareChanged(movie.controllers());publishMovieTopology();
                            if(!host.movieCompatibilityWarning().isEmpty())emit movieCompatibilityWarning(host.movieCompatibilityWarning());
                        }
                    }
                }
                publishTas(true);continue;
            }
            if(tas.active() || tas.busy()) {
                if(command.type==Type::Load || command.type==Type::Close || command.type==Type::NetMode) {
                    if(!finishTas())continue;
                } else if(tas.active()) {
                    TasCommand request;bool handled=true;
                    if(command.type==Type::Pause) {request.kind=TasCommand::Play;request.value=!command.value;}
                    else if(command.type==Type::FrameAdvance) {request.kind=TasCommand::Step;request.value=1;}
                    else if(command.type==Type::FrameBack) {request.kind=TasCommand::Step;request.value=-1;}
                    else if(command.type==Type::MovieStop || command.type==Type::MovieTakeOver) {finishTas();continue;}
                    else if(command.type==Type::Save || command.type==Type::Restore || command.type==Type::SaveFile ||
                        command.type==Type::RestoreFile || command.type==Type::MovieRecord || command.type==Type::MoviePlay ||
                        command.type==Type::MovieResume || command.type==Type::MovieFork || command.type==Type::VideoStart ||
                        command.type==Type::VideoExport) {
                        tasError=Localization::text(QStringLiteral("Сначала закройте текущий проект TAS."));publishTas(true);continue;
                    } else handled=false;
                    if(handled) {
                        tasError.clear();applyTasCommand(request);paused=!tas.playing();emit pausedChanged(paused);
                        clearAudio();publishTas(true);continue;
                    }
                }
            }
            if (movie.active()) {
                // Recorded hardware/logic is fixed; pause, speed, input bindings and rewind remain live.
                bool blocked = false;
                switch (command.type) {
                case Type::Port:
                    blocked = host.controllerConnected(unsigned(command.value & 7)) != bool(command.value & 8);
                    if (!blocked) continue;
                    break;
                case Type::ControllerType:
                    blocked = host.controllerSixButton(unsigned(command.value & 7)) != bool(command.value & 8);
                    if (!blocked) continue;
                    break;
                case Type::ControllerKind:
                    blocked = host.controllerKind(unsigned(command.value & 7)) != ControllerType(command.value >> 3);
                    if (!blocked) continue;
                    break;
                case Type::Adapter:
                    blocked = host.controllerAdapter() != ControllerAdapter(command.value);
                    if (!blocked) continue;
                    break;
                case Type::Reset: case Type::HardReset: case Type::Region:
                case Type::CdLoading: case Type::SpriteLimit: case Type::Checksum: case Type::Cheats:
                case Type::Disc: case Type::DiscIndex: case Type::Eject: blocked = true; break;
                default: break;
                }
                if (blocked) {
                    emit actionNotice(Localization::text(QStringLiteral("Сначала завершите запись: параметры консоли зафиксированы в записи.")));
                    continue;
                }
            }
            if (command.type == Type::MovieStop && detachedMovie.tape) {
                guiMovieSaveRequested = true;
                if (!movieFile && !startMovieSave({},error)) {
                    guiMovieSaveRequested = false;
                    scriptMovieError = error;
                    emit errorOccurred(error);
                }
                continue;
            }
            if ((movieFile || detachedMovie.tape) &&
                (command.type == Type::MovieRecord || command.type == Type::MoviePlay ||
                 command.type == Type::MovieResume || command.type == Type::MovieFork ||
                 command.type == Type::VideoExport)) {
                const auto busy = Localization::text(QStringLiteral("Дождитесь завершения текущей операции с записью."));
                if (command.type == Type::VideoExport) emit videoRecordingFinished(command.path,busy);
                else emit errorOccurred(busy);
                continue;
            }
            if (scripts.hasScripts()) {
                switch (command.type) {
                case Type::Reset: case Type::Restore: case Type::RestoreFile:
                    if (movieFile && !movieFile->saving) movieFile->revision = 0;
                    scripts.invalidateTimeline(false); break;
                case Type::NetMode: case Type::NetLinkCable: case Type::NetReceiveState:
                case Type::MovieRecord: case Type::MoviePlay: case Type::MovieResume:
                case Type::MovieFork: case Type::MovieStop: case Type::MovieTakeOver:
                case Type::HardReset: case Type::Region: case Type::Disc:
                case Type::DiscIndex: case Type::Eject: case Type::Cheats:
                case Type::Port: case Type::ControllerType: case Type::ControllerKind:
                case Type::Adapter: case Type::CdLoading: case Type::SpriteLimit:
                    if (movieFile && !movieFile->saving) movieFile->revision = 0;
                    scripts.invalidateTimeline(true); break;
                default: break;
                }
                publishScriptUpdates();
            }
            // These commands can rebuild a machine even when no Lua VM exists.
            // Cancel in-flight starts conservatively; running compatible scripts
            // are retained. Simple view/audio/input changes do not enter here.
            switch (command.type) {
            case Type::NetMode: case Type::NetLinkCable: case Type::NetReceiveState:
            case Type::MovieRecord: case Type::MoviePlay: case Type::MovieResume:
            case Type::MovieFork: case Type::MovieStop: case Type::Region:
            case Type::HardReset: case Type::Disc: case Type::DiscIndex:
                scriptMachineRevision_.fetch_add(1);
                emit scriptsContextChanged();
                break;
            default: break;
            }
            // A restored/replaced native machine may have the same numeric frame.
            // Never carry its previous drawing packet across the boundary.
            switch (command.type) {
            case Type::NetMode: case Type::NetLinkCable: case Type::NetReceiveState:
            case Type::MovieRecord: case Type::MoviePlay: case Type::MovieResume:
            case Type::MovieFork: case Type::MovieStop: case Type::Region:
            case Type::Reset: case Type::HardReset: case Type::Restore: case Type::RestoreFile:
            case Type::Load: case Type::Close: case Type::NetRole:
                scriptOverlay.reset(); break;
            default: break;
            }
            switch (command.type) {
            case Type::Tas: break; // Already dispatched above.
            case Type::Lua: {
                if (!command.script) break;
                const auto& request=*command.script;
                QString rejection;
                if (request.action==ScriptAction::Run) {
                    if (command.requestId!=scriptMachineRevision_.load())
                        rejection=Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились."));
                    else if (achievementHardcore || videoExport)
                        rejection=Localization::text(QStringLiteral("Lua недоступен в Hardcore и при экспорте видео."));
                    else if (!host.loaded())
                        rejection=Localization::text(QStringLiteral("Сначала откройте игру."));
                }
                if (!rejection.isEmpty()) {
                    std::lock_guard<std::mutex> lock(scriptMutex_);
                    if (scriptUpdates_.size()>=256) scriptUpdates_.removeFirst();
                    scriptUpdates_.append({request.id,request.path,ScriptStatus::Error,rejection});
                    if (!scriptUpdatePending_) { scriptUpdatePending_=true; emit scriptsReady(); }
                } else {
                    scriptPolicy();
                    auto prepared = request;
                    if (prepared.action == ScriptAction::Run) {
                        prepared.storageRoot = QDir(dataPath_).filePath(QStringLiteral("scripts-data"));
                        if (QDir::isAbsolutePath(prepared.path)) {
                            const QDir root(DataFolders::path(dataPath_,QStringLiteral("scripts")));
                            const QString relative = root.relativeFilePath(QDir::cleanPath(prepared.path));
                            if (!QDir::isAbsolutePath(relative) && relative != QLatin1String("..") &&
                                !relative.startsWith(QLatin1String("../")))
                                prepared.storageIdentity = QStringLiteral("scripts/") + relative;
                        }
                    }
                    scripts.command(prepared,host);
                    publishScriptUpdates();
                    // A received remote rewind image has no matching local memory.
                    // Keep it visible until a canonical network snapshot arrives.
                    if (!networkRemoteRewinding) {
                        scriptEvent(ScriptEvent::Draw);
                        if (host.loaded() && !host.frame().isNull()) presentHostFrame();
                    } else scriptOverlay.reset();
                }
                break;
            }
            case Type::NetMode: {
                // Preserve offline progress before joining somebody else's game.
                if (command.value==2 && networkMode!=2 && !host.flushSaveRam(error)) {
                    networkMode_.store(networkMode); emit networkModeFailed(error); break;
                }
                networkTimeline.stop();
                if(movie.active() && !movie.finish(false,error)) {networkMode_.store(networkMode);emit networkModeFailed(error);break;}
                if(command.value==0) {
                    const bool keepHostGame=host.loaded() && networkMode==1;
                    if(!host.setLinkCableEnabled(false,error))emit actionNotice(error);
                    networkLinkCableRequested=false;
                    if(!keepHostGame && networkMode && host.loaded()) {
                        host.unload(); loaded_.store(false); emit gameClosed();
                    }
                    {
                        std::lock_guard<std::mutex> lock(videoMutex_);
                        latestFrame_={};latestSpriteOwnership_={};latestInputViewport_={};videoPending_=false;latestAspect_=4.0/3.0;
                    }
                    host.restoreMovieConfiguration(error);
                    releaseButtons();
                    paused=false;emit pausedChanged(false);
                    frameAdvanceHeld_.store(false);stepHeldLatched=false;
                    rewindLatched=false;rewindStatus(false);emit rewindProgress(0,0);
                }
                if(command.value==1 && !host.setLinkCableEnabled(networkLinkCableRequested,error)) {
                    networkLinkCableRequested=host.linkCableEnabled();emit actionNotice(error);
                }
                host.setLinkPresentationRole(networkRole_.load());
                if(networkLinkCableDesired_.load()==networkLinkCableRequested)emit networkLinkCableChanged(host.linkCableEnabled());
                emit movieHardwareChanged({});
                host.setNetworkReadOnly(command.value==2);
                networkMode=command.value; networkReady=networkMode==1; networkDirty=networkMode==1;
                networkRoster=networkMode==1?QJsonArray{QJsonObject{{"id","0"},{"role",networkRole_.load()}}}:QJsonArray{};
                networkEpoch=networkPosition=0; networkRemoteRewinding=false;rewindStatus(false);networkRewindImage={};networkRewindLinkPreview.clear(); networkTimeline.stop(); networkStepAnnounced=false; frameRequested=false; lastNetworkConfiguration={};
                achievementSuppressed=false;
                achievementNetworkRole=networkRole_.load();
                achievementResetRequested=false;
                resetNetworkAchievements();
                configureAchievements();
                // A lobby transition does not change the game/account. Preserve
                // the loaded set and avoid repeating optional HTTP requests.
                if (!host.loaded()) achievements.unloadGame();
                else if (!achievementState.gameId && !achievements.loading()) loadAchievements();
                clearHistory(); clearAudio(); fastForward_.store(false); rewind_.store(false);
                pacer.reset(nowNs());
                if(networkMode && host.loaded()) emit networkGameSource(host.gamePath(),loadedArchiveIndex,host.patchedRomForTransfer());
                emit networkModeApplied(networkMode);
                break;
            }
            case Type::NetRole:
                achievementNetworkRole=command.value;
                resetNetworkAchievements();
                configureAchievements();
                host.setLinkPresentationRole(command.value);
                scriptEvent(ScriptEvent::Draw);
                clearAudio();
                if(host.loaded() && !host.frame().isNull() && networkRewindImage.isNull())presentHostFrame();
                break;
            case Type::NetLinkCable: {
                const bool requested=command.value!=0;
                networkLinkCableRequested=requested;
                if(networkMode!=1)break; // Clients apply hardware atomically with the authenticated snapshot.
                if(host.linkCableEnabled()!=networkLinkCableRequested) {
                    networkTimeline.stop();networkReady=false;
                    if(!host.setLinkCableEnabled(networkLinkCableRequested,error)) {
                        networkLinkCableRequested=host.linkCableEnabled();emit actionNotice(error);
                    }
                    host.setLinkPresentationRole(networkRole_.load());
                    networkRewindImage={};networkRewindLinkPreview.clear();networkRemoteRewinding=false;
                    rewind_.store(false);rewindStatus(false);frameRequested=false;networkStepAnnounced=false;
                    clearHistory();clearAudio();resetMetrics();pacer.reset(nowNs());
                    networkDirty=true;lastNetworkConfiguration={};
                    loaded_.store(host.loaded());
                    if(!host.loaded())emit gameClosed();
                    if(host.loaded()) {
                        emit stateSlotsChanged(-1,host.occupiedStateSlots());
                        if(!host.frame().isNull())presentHostFrame();
                    }
                }
                networkDirty=true; // Readiness was cleared by the lobby even when requests coalesced.
                if(networkLinkCableDesired_.load()==requested)emit networkLinkCableChanged(host.linkCableEnabled());
                break;
            }
            case Type::NetSnapshot: if(networkMode==1) networkDirty=true; break;
            case Type::NetRoster: {
                const auto roster=QJsonDocument::fromJson(command.bytes).array();
                if(networkMode==1 && !roster.isEmpty() && roster.size()<=32 && roster!=networkRoster) {
                    networkRoster=roster;networkDirty=true;
                }
                break;
            }
            case Type::NetDatagram: networkTimeline.receive(command.requestId,command.bytes);break;
            case Type::NetAdvance: if(networkMode==2 && paused)frameRequested=true;break;
            case Type::NetReceiveFrame: break; // Obsolete TCP frame packets are never executed.
            case Type::NetReceiveState: {
                if(networkMode!=2 || !host.loaded()) { emit networkSnapshotApplied(false,QStringLiteral("Сначала откройте игру хоста.")); break; }
                const auto& b=command.bytes;
                bool ok=false;
                if(b.size()>=8) {
                    const quint32 n=qFromBigEndian<quint32>(b.constData());
                    if(n<=4*1024*1024 && quint64(n)+8<=quint64(b.size()) && qFromBigEndian<quint32>(b.constData()+4+n)<=128*1024*1024) {
                        const auto meta=QJsonDocument::fromJson(b.mid(4,n)).object();
                        const auto config=meta.value("configuration").toObject();
                        bool epochValid=false; const auto epoch=meta.value("epoch").toString().toULongLong(&epochValid);
                        const auto state=LibretroHost::unpackNetworkState(b.mid(4+n));
                        if(epochValid && epoch && !state.isEmpty()) {
                            const auto current=host.movieConfiguration();
                            if(command.requestId!=networkLinkCableRevision_.load() || config.value("linkCable").toBool()!=networkLinkCableDesired_.load()) {
                                emit networkSnapshotDiscarded();break;
                            }
                            if(config.value("coreVersion")!=current.value("coreVersion"))
                                error=QStringLiteral("Для онлайн-игры нужны одинаковые версии Kega Refusion и совместимые ядра.");
                            else {
                                networkTimeline.stop();networkReady=false;
                                const bool prepared=config==lastNetworkConfiguration;
                                lastNetworkConfiguration={};
                                ok=prepared || host.prepareNetwork(config,error);
                                if(ok && (host.networkCompatibility().isEmpty() || config.value("networkCompatibility").toString()!=QString::fromLatin1(host.networkCompatibility().toHex()))) {
                                    error=QStringLiteral("Для онлайн-игры нужны одинаковые версии Kega Refusion и совместимые ядра.");ok=false;
                                }
                                if(ok) ok=host.restoreNetworkState(state,error);
                                if(ok && (command.requestId!=networkLinkCableRevision_.load() || config.value("linkCable").toBool()!=networkLinkCableDesired_.load())) {
                                    emit networkSnapshotDiscarded();break;
                                }
                                if(ok) {
                                    readNetworkClock(meta);
                                    networkRoster=meta.value("roster").toArray();
                                    ok=networkTimeline.start(host,epoch,networkRoster,networkPeerId_.load(),
                                        [this](quint64 peer,const QByteArray& packet){if(networkQueuedDatagrams_.fetch_add(1)<512)emit networkDatagramReady(peer,packet);else networkQueuedDatagrams_.fetch_sub(1);},error);
                                }
                            }
                            if(ok) {
                                resetNetworkAchievements();
                                readPreviewInput(meta);
                                lastNetworkConfiguration=config; networkEpoch=epoch; networkPosition=0;
                                host.setLinkPresentationRole(networkRole_.load());
                                if(config.value("linkCable").toBool()==networkLinkCableDesired_.load())emit networkLinkCableChanged(host.linkCableEnabled());
                                networkReady=true; networkWaiting_.store(false); frameRequested=false; networkStepAnnounced=false;
                                paused=meta.value("paused").toBool();
                                networkRemoteRewinding=meta.value("rewinding").toBool();
                                rewindStatus(networkRemoteRewinding);
                                if(networkRemoteRewinding)emit rewindProgress(meta.value("rewindRemaining").toInteger(),meta.value("rewindTotal").toInteger());
                                fastForward_.store(meta.value("fast").toBool());
                                fastForwardFactor_.store(std::clamp(meta.value("factor").toInt(4),0,32));
                                networkSlots=unsigned(meta.value("slots").toInt())&0x3ff;
                                emit pausedChanged(paused);emit stateSlotsChanged(-1,networkSlots);
                                emit movieHardwareChanged(QJsonDocument(QJsonObject{{"adapter",config.value("adapter")},{"controllers",config.value("controllers")},{"jcart",config.value("jcart")},{"jcartBase",config.value("jcartBase")}}).toJson(QJsonDocument::Compact));
                                clearHistory(); clearAudio(); pacer.reset(nowNs()); cheatStatus(); discStatus();
                                QByteArray preview=QByteArray::fromBase64(meta.value("image").toString().toLatin1());
                                ++scriptGeneration;
                                // Remote core state never imports another participant's Lua data.
                                scripts.restoreTimeline({});
                                scriptEvent(ScriptEvent::LoadState);
                                if(!preview.isEmpty()) {
                                QBuffer imageBuffer(&preview);imageBuffer.open(QIODevice::ReadOnly);
                                QImageReader reader(&imageBuffer,"PNG");const auto size=reader.size();
                                if(size.isValid()&&size.width()<=2048&&size.height()<=2048) {
                                    const auto image=reader.read();double aspect=meta.value("aspect").toDouble(4.0/3.0);
                                    const auto selected=selectLinkPreview(image,QByteArray::fromBase64(meta.value("linkPreview").toString().toLatin1()),networkRole_.load(),aspect);
                                    if(!selected.isNull())presentFrame(selected,aspect,{},host.inputViewport(),scriptOverlay);
                                }
                                }
                            }
                        }
                    }
                }
                if(!ok) { networkReady=false; if(error.isEmpty()) error=QStringLiteral("Повреждено состояние онлайн-игры."); }
                emit networkSnapshotApplied(ok,error); break;
            }
            case Type::NetRewindPreview: {
                if(networkMode!=2 || !host.loaded())break;
                const auto& packet=command.bytes;
                const quint32 size=qFromBigEndian<quint32>(packet.constData());
                if(size>1024 || quint64(size)+4>quint64(packet.size()))break;
                const auto meta=QJsonDocument::fromJson(packet.mid(4,size)).object();
                const auto remaining=meta.value("remaining").toInteger(-1),total=meta.value("total").toInteger(-1);
                if(meta.value("epoch").toString().toULongLong()!=networkEpoch || remaining<0 || total<remaining)break;
                if(!networkRemoteRewinding) {networkRemoteRewinding=true;networkTimeline.stop();clearAudio();}
                readNetworkClock(meta);
                readPreviewInput(meta);
                rewindStatus(true);emit rewindProgress(remaining,total);
                QByteArray preview=packet.mid(4+size);
                if(!preview.isEmpty()) {
                    QBuffer buffer(&preview);buffer.open(QIODevice::ReadOnly);QImageReader reader(&buffer);
                    const auto dimensions=reader.size();
                    if(dimensions.isValid() && dimensions.width()<=2048 && dimensions.height()<=2048) {
                        const auto image=reader.read();double aspect=meta.value("aspect").toDouble(4.0/3.0);
                        const auto selected=selectLinkPreview(image,QByteArray::fromBase64(meta.value("linkPreview").toString().toLatin1()),networkRole_.load(),aspect);
                        if(!selected.isNull() && std::isfinite(aspect) && aspect>0 && aspect<=8)presentFrame(selected,aspect);
                    }
                }
                break;
            }
            case Type::NetSlots: networkSlots=unsigned(command.value)&0x3ff;slotStatus();break;
            case Type::FirecoreDmcPcm: host.setFirecoreDmcPcm(command.value!=0); break;
            case Type::NukedYm2612: host.setNukedYm2612(command.value!=0); break;
            case Type::SmsFm: host.setSmsFmEnabled(command.value!=0); break;
            case Type::Cd32xRamCart:
                host.setCd32xRamCart(cd32xRamCartFromMiB(command.value));
                break;
            case Type::NetFactor: fastForwardFactor_.store(command.value==0?0:std::clamp(command.value,2,32)); break;
            case Type::NetStepHold: frameAdvanceHeld_.store(command.value!=0); break;
            case Type::NetFast: fastForward_.store(command.value!=0); break;
            case Type::NetReverse:
                if(rewind_.exchange(command.value!=0) && !command.value && networkMode==1)networkDirty=true;
                break;
            case Type::InputDisplay:
                inputDisplayEnabled = command.value != 0;
                frameInput = inputDisplayEnabled ? host.inputDisplay() : InputDisplayState{};
                publishInput();
                break;
            case Type::RunTimer:
                timerEnabled = command.value != 0;
                publishClock(true);
                break;
            case Type::EmulationFps:
                if (emulationFpsEnabled != (command.value != 0)) {
                    emulationFpsEnabled = command.value != 0;
                    resetMetrics();
                }
                break;
            case Type::Expansions: {
                const auto mode = [&command](int connectedBit) {
                    if (command.value & connectedBit) return ExpansionMode::Connected;
                    if (command.value & (connectedBit << 2)) return ExpansionMode::Disconnected;
                    return ExpansionMode::Auto;
                };
                host.setExpansionDevices(mode(1), mode(2));
                break;
            }
            case Type::AchievementsConfigure:
                achievementEnabled = bool(command.value & 1);
                achievementHardcoreRequested = bool(command.value & 2);
                configureAchievements();
                if (host.loaded()) loadAchievements();
                break;
            case Type::AchievementsLogin:
                achievementStatusOverride.clear();
                achievements.login(command.path,QString::fromUtf8(command.bytes));
                if (host.loaded()) loadAchievements();
                break;
            case Type::AchievementsLogout:
                achievementStatusOverride.clear(); achievements.logout();
                break;
            case Type::AchievementsRefresh: achievements.refresh(); break;
            case Type::AchievementsResponse:
                achievements.respond(command.requestId,command.value,command.bytes);
                break;
            case Type::VideoStart:
            case Type::VideoExport: {
                const bool exporting = command.type == Type::VideoExport;
                if (videoPending || !host.loaded() ||
                    (exporting && (networkMode || movie.active() || achievementHardcore))) {
                    emit videoRecordingFinished(command.path,Localization::text(QStringLiteral(
                        "Сначала откройте игру и завершите текущую запись или сетевую сессию.")));
                    break;
                }
                if (exporting) {
                    if (!movie.play(QString::fromUtf8(command.bytes),false,error)) {
                        loaded_.store(host.loaded());
                        if (!host.loaded()) emit gameClosed();
                        emit videoRecordingFinished(command.path,error); break;
                    }
                    achievementSuppressed = true; achievements.reset(); achievements.refresh();
                    releaseButtons(); optionsPending = false;
                    paused = true; emit pausedChanged(true);
                }
                if (!videoRecorder.start(command.path,error)) {
                    if (exporting) movieBoundary();
                    emit videoRecordingFinished(command.path,error); break;
                }
                videoPending = true; videoExport = exporting; videoPath = command.path;
                nextVideoProgressNs = 0;
                if (!host.setRecordingVideoEnabled(true))
                    videoRecorder.abort(Localization::text(QStringLiteral("Ядро не поддерживает запись исходного изображения.")));
                emit videoRecordingChanged(true,exporting,videoPath);
                if (exporting) {
                    movieBoundary();
                    if (!host.movieCompatibilityWarning().isEmpty())
                        emit movieCompatibilityWarning(host.movieCompatibilityWarning());
                    emit videoExportProgress(0,movie.length());
                    if (!movie.length()) finishVideo();
                }
                break;
            }
            case Type::VideoStop:
                if (videoPending) finishVideo();
                break;
            case Type::MovieRecord:
            case Type::MoviePlay:
            case Type::MovieResume:
            case Type::MovieFork: {
                const bool ok = command.type == Type::MovieRecord ? movie.startRecording(command.path,error)
                    : command.type == Type::MovieFork ? movie.rerecord(command.path,error)
                    : movie.play(command.path,command.type == Type::MovieResume,error);
                loaded_.store(host.loaded());
                if (!ok) {
                    if (!host.loaded()) emit gameClosed();
                    emit errorOccurred(error); break;
                }
                completeMovieStart(command.type);
                break;
            }
            case Type::MovieStop:
            case Type::MovieTakeOver:
                if (command.type == Type::MovieStop && movie.recording()) {
                    guiMovieSaveRequested = true;
                    if (!startMovieSave({},error)) {
                        guiMovieSaveRequested = false;
                        scriptMovieError = error;
                        emit errorOccurred(error);
                    }
                } else if (movie.active()) {
                    if (!movie.finish(false,error)) { emit errorOccurred(error); break; }
                    completeMovieStop(command.type == Type::MovieTakeOver);
                } else movieStatus(true); // Acknowledge stop after a failed pending start (window-close handshake).
                break;
            case Type::Load:
                if (movie.active()) {
                    if (!movie.finish(true,error)) { emit errorOccurred(error); break; }
                    movieBoundary();
                }
                stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
#ifdef Q_OS_ANDROID
                frameCpus.release();
#endif
                if (host.load(command.path,error,command.value,
                              command.archiveEntry ? &*command.archiveEntry : nullptr,command.allowPatches)) {
#ifdef Q_OS_ANDROID
                    if (host.has32x()) frameCpus.prepare();
#endif
                    debugAvailable = {}; emit debugControlsChanged(0,0);
                    host.setLinkPresentationRole(networkRole_.load());
                    loaded_.store(true); releaseButtons(); paused = false;
                    achievementSuppressed = false; configureAchievements();
                    loadAchievements();
                    networkReady=networkMode==1; networkDirty=networkMode==1;
                    lastNetworkConfiguration={};
                    loadedArchiveIndex=command.value;
                    if(networkMode) emit networkGameSource(command.path,command.value,host.patchedRomForTransfer());
                    rewind_.store(false); rewindStatus(false); clearHistory();
                    clearAudio();
                    resetMetrics();
                    {
                        std::lock_guard<std::mutex> lock(picoMutex_);
                        scKeys_={};
                        picoInput_={};picoInput_[0]=host.isPico()?1:0;picoInput_[1]=255;
                    }
                    picoPage_.store(host.picoPage());
                    emit scChanged(host.scProfile());
                    emit picoChanged(host.picoRomHash(),host.picoProfile());
                    emit gameLoaded(host.gamePath(),host.fps(),host.contentName(),host.controllerProfile());
                    if (!host.appliedPatches().isEmpty())
                        emit actionCompleted(Localization::text(QStringLiteral("Применено патчей: %1")).arg(host.appliedPatches().size()));
                    emit stateSlotsChanged(-1,host.occupiedStateSlots());
                    emit pausedChanged(false);
                    pacer.reset(nowNs());
                } else {
                    if (!host.loaded()) { clearHistory(); rewindStatus(false); emit gameClosed(); }
                    else if(networkMode)emit networkGameSource(host.gamePath(),loadedArchiveIndex,host.patchedRomForTransfer());
                    emit errorOccurred(error);
                }
                loaded_.store(host.loaded());
                if (!host.loaded()) { achievements.unloadGame(); achievements.refresh(); }
                discStatus(); cheatStatus();
                break;
            case Type::Close:
                if (movie.active()) {
                    if (!movie.finish(true,error)) { emit errorOccurred(error); break; }
                    movieBoundary();
                }
                // Keep the running game intact if a changed battery save cannot be written.
                if (host.loaded() && !host.flushSaveRam(error)) {
                    emit errorOccurred(error);
                    break;
                }
                achievements.unloadGame(); achievementSuppressed = false;
                stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                host.unload(); achievements.refresh();
                loaded_.store(false);
                releaseButtons();
                for (auto& aim : gunPositions_) aim.store(quint64(1) << 32);
                paused = false;
                fastForward_.store(false);
                rewind_.store(false);
                rewindLatched = false;networkRemoteRewinding=false;networkRewindImage={};networkRewindLinkPreview.clear();
                fastLatched = false;
                clearHistory();
                rewindStatus(false);
                rewindTotalMs = rewindLastProgressMs = nextRewindProgressNs = 0;
                rewindStepMs = 0;
                emit rewindProgress(0,0);
                optionsPending = false;
                frameRequested = false;
                nextPresentationNs = 0;
                {
                    std::lock_guard<std::mutex> lock(videoMutex_);
                    latestFrame_ = QImage();
                    latestSpriteOwnership_ = {};
                    latestInputViewport_ = {};
                    latestAspect_ = 4.0 / 3.0;
                    videoPending_ = false;
                }
                clearAudio();
                emit pausedChanged(false);
                effectivePaused = false;
                emit effectivePauseChanged(false);
                emit stateSlotsChanged(-1,0);
                discStatus();
                cheatStatus();
                lastBatteryCheck = Clock::now();
                pacer.reset(nowNs()); resetMetrics();
                emit gameClosed();
                break;
            case Type::FrameBack:
                if (!networkMode && host.loaded() && paused && !backgroundPaused_.load() &&
                    !optionsPending) {
                    if (restorePreviousFrame(true)) clearAudio();
                    else if (historyHealthy) emit actionNotice(Localization::text(QStringLiteral("Нет предыдущего кадра")));
                }
                break;
            case Type::FrameAdvance:
                if (movie.mode() == MovieSession::Finished) {
                    if (!movie.finish(false,error)) { emit errorOccurred(error); break; }
                    achievementSuppressed = false; achievements.reset(); achievements.refresh();
                    movieBoundary(); cheatStatus();
                }
                if (host.loaded() && paused && !backgroundPaused_.load()) frameRequested = true;
                break;
            case Type::CheatSearchClear: cheatSearch.clear(); break;
            case Type::CheatSearch: {
                const auto args = QJsonDocument::fromJson(command.bytes).object();
                QByteArray memory; quint32 base=0, watchDomain=0; bool bigEndian=false;
                const int width=args.value("width").toInt(), comparison=args.value("comparison").toInt();
                const auto value=quint32(args.value("value").toDouble());
                bool ok=false;
                if (achievementHardcore || movie.active())
                    error=Localization::text(QStringLiteral("Поиск читов недоступен в текущем режиме."));
                else if (host.cheatMemory(memory,base,bigEndian,error,&watchDomain))
                    ok=cheatSearch.filter(memory,base,bigEndian,width,Cheats::Search::Comparison(comparison),value,
                        args.value("restart").toBool(),error);
                QJsonArray results;
                if (ok) for (const auto& match:cheatSearch.matches())
                    results.append(QJsonObject{{"address",double(match.address)},
                        {"previous",double(match.previous)},{"value",double(match.value)}});
                const QJsonObject result{{"error",error},{"count",double(cheatSearch.count())},{"width",width},
                    {"base",double(base)},{"bigEndian",bigEndian},{"watchDomain",double(watchDomain)},
                    {"results",results}};
                emit cheatSearchResults(command.requestId,QJsonDocument(result).toJson(QJsonDocument::Compact));
                break;
            }
            case Type::Cheats: {
                bool changed = false;
                const bool edited = host.cheats()!=command.cheats;
                if (!host.setCheats(command.cheats,error,&changed)) emit errorOccurred(error);
                else {
                    if (networkMode==1 && edited) networkDirty=true;
                    if (changed) { clearHistory(); clearAudio(); rewind_.store(false); rewindStatus(false); pacer.reset(nowNs()); }
                }
                cheatStatus();
                break;
            }
            case Type::Adapter:
                if (networkMode == 2) break;
                if (host.requestedControllerAdapter() == ControllerAdapter(command.value)) break;
                if (host.setControllerAdapter(ControllerAdapter(command.value),error)) {
                    clearHistory(); clearAudio(); releaseButtons(); rewind_.store(false); rewindStatus(false);
                    pacer.reset(nowNs()); if (networkMode == 1) networkDirty = true;
                } else emit actionNotice(error);
                break;
            case Type::ControllerKind:
                if (host.setControllerKind(unsigned(command.value & 7),ControllerType(command.value >> 3))) {
                    if (networkMode == 1) networkDirty = true;
                    clearHistory(); clearAudio(); rewind_.store(false); rewindStatus(false); pacer.reset(nowNs());
                }
                break;
            case Type::FlushBattery:
                if (host.loaded() && networkMode!=2 && !host.flushSaveRam(error))
                    emit notification(error);
                break;
            case Type::Pause:
                if (command.value && achievementHardcore && !achievements.canPause()) {
                    achievementStatusOverride = Localization::text(QStringLiteral("Частые паузы: Hardcore отключён для этой сессии."));
                    achievements.configure(achievementEnabled,false); achievements.refresh();
                }
                if (!command.value && movie.mode() == MovieSession::Finished) {
                    if (!movie.finish(false,error)) { emit errorOccurred(error); break; }
                    achievementSuppressed = false; achievements.reset(); achievements.refresh();
                    movieBoundary(); cheatStatus();
                }
                paused = command.value != 0;
                clearAudio();
                emit pausedChanged(paused);
                pacer.reset(nowNs());
                break;
            case Type::Reset:
                if (host.loaded()) {
                    host.reset(); achievements.reset(); clearHistory(); clearAudio(); resetMetrics();
                    ++scriptGeneration; scriptEvent(ScriptEvent::Reset);
                    emit actionCompleted(Localization::text(QStringLiteral("Сброс")));
                    pacer.reset(nowNs());
                }
                break;
            case Type::HardReset:
                if (host.loaded()) {
                    if (host.hardReset(error)) {
                        if (scripts.hasScripts() && !scripts.compatible(host))
                            stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                        ++scriptGeneration; scriptEvent(ScriptEvent::Reset);
                        achievements.reset();
                        clearHistory(); clearAudio(); rewindStatus(false); resetMetrics();
                        emit actionCompleted(Localization::text(QStringLiteral("Перезапуск питания")));
                        emit stateSlotsChanged(-1,host.occupiedStateSlots());
                        pacer.reset(nowNs());
                    } else emit errorOccurred(error);
                    loaded_.store(host.loaded()); discStatus();
                }
                break;
            case Type::Disc:
            case Type::DiscIndex:
            case Type::Eject: {
                bool timelineChanged = false;
                const bool ok = command.type == Type::Disc ? host.changeDisc(command.path,error,&timelineChanged) :
                    command.type == Type::DiscIndex ? host.selectDisc(command.value,error,&timelineChanged) :
                    host.setDiscEjected(command.value != 0,error,&timelineChanged);
                // Validation failures and repeated tray/disc requests leave the
                // timeline intact; attempted mounts can disturb it even on failure.
                if (timelineChanged) {
                    clearHistory(); clearAudio(); rewindStatus(false); pacer.reset(nowNs());
                    if (networkMode == 1) networkDirty = true;
                }
                discStatus(); cheatStatus(); emit stateSlotsChanged(-1,host.occupiedStateSlots());
                if (ok && timelineChanged && command.type != Type::Eject && !host.isMegaLd()) loadAchievements(true);
                if (ok) emit actionCompleted(command.type == Type::Eject ?
                    (command.value ? Localization::text(QStringLiteral("Привод открыт")) : Localization::text(QStringLiteral("Привод закрыт"))) :
                    (host.isMegaLd() ? Localization::text(QStringLiteral("Сторона %1")).arg(host.discIndex()+1) :
                     Localization::text(QStringLiteral("Диск: %1")).arg(QFileInfo(host.discPaths().value(host.discIndex())).completeBaseName())));
                else emit errorOccurred(error);
                break;
            }
            case Type::Port:
                if (host.setControllerConnected(unsigned(command.value & 7), (command.value & 8) != 0)) {
                    if (networkMode == 1) networkDirty = true;
                    clearHistory(); clearAudio(); rewind_.store(false); rewindStatus(false);
                    pacer.reset(nowNs());
                }
                break;
            case Type::ControllerType:
                if (host.setControllerSixButton(unsigned(command.value & 7), (command.value & 8) != 0)) {
                    if (networkMode == 1) networkDirty = true;
                    clearHistory(); clearAudio(); rewind_.store(false); rewindStatus(false);
                    pacer.reset(nowNs());
                }
                break;
            case Type::SpriteLimit: {
                bool changed = false;
                if (host.setRemoveSpriteLimit(command.value != 0,error,&changed)) {
                    if (changed) {
                        optionsPending = true; clearHistory();
                        if (networkMode == 1) networkDirty = true;
                    }
                } else emit errorOccurred(error);
                break;
            }
            case Type::CdLoading: {
                bool changed = false;
                if (host.setFastCdLoading(command.value != 0,error,&changed)) {
                    if (changed) {
                        if (host.isCd()) { optionsPending = true; clearHistory(); }
                        if (networkMode == 1) networkDirty = true;
                    }
                } else emit errorOccurred(error);
                break;
            }
            case Type::PerGameCdBackup:
                host.setPerGameCdBackup(command.value != 0);
                break;
            case Type::AutoPatches:
                // Only a new load reads sidecars; resets and replay reuse loaded content.
                host.setAutoApplyPatches(command.value != 0);
                break;
            case Type::Checksum:
                // Update the policy only. load() and an explicit hard reset
                // rebuild the in-memory ROM with this setting.
                if (!host.setAutoFixChecksum(command.value != 0,error))
                    emit errorOccurred(error);
                break;
            case Type::Region: {
                bool changed = false;
                if (host.setRegion(command.value,error,&changed)) {
                    if (changed) {
                        if (host.isCd()) {
                            if (!host.hardReset(error)) emit errorOccurred(error);
                            achievements.reset();
                            loaded_.store(host.loaded()); discStatus();
                        }
                        optionsPending = true; clearHistory(); clearAudio();
                        if (networkMode == 1) networkDirty = true;
                    }
                } else emit errorOccurred(error);
                break;
            }
            case Type::AudioLowPass:
                if (!host.setAudioLowPass(command.value != 0, error)) emit errorOccurred(error);
                break;
            case Type::GameGearLcd:
                if (!host.setGameGearLcd(command.value!=0,error)) emit errorOccurred(error);
                break;
            case Type::Filter:
                // Blargg changes presentation, not native execution. Replayed
                // local frames use the current filter; stored previews retain geometry.
                if (!host.setBlarggFilter(command.value,error)) emit errorOccurred(error);
                break;
            case Type::Save:
            case Type::SaveFile: {
                const bool named = command.type == Type::SaveFile;
                const bool saved = movie.active()
                    ? (named ? movie.saveFile(command.path,error) : movie.saveSlot(command.value,error))
                    : (named ? host.saveStateToFile(command.path,error) : host.saveState(command.value,error));
                if (saved) {
                    const auto previewPath=named?command.path:(movie.active()?movie.slotPaths():host.stateSlotPaths()).value(command.value);
                    const QFileInfo previewFile(previewPath);
                    emit statePreviewSaved(previewPath,host.frame(),host.aspectRatio(),previewFile.lastModified().toMSecsSinceEpoch(),previewFile.size());
                    if (!named) slotStatus();
                    emit actionCompleted(named ? Localization::text(QStringLiteral("Сохранено в файл: %1")).arg(QFileInfo(command.path).fileName())
                                               : Localization::text(QStringLiteral("Сохранено: слот %1")).arg(command.value));
                } else emit errorOccurred(error);
                break;
            }
            case Type::Restore:
            case Type::RestoreFile: {
                const bool named = command.type == Type::RestoreFile;
                if (movie.active()) {
                    bool missing = false; QImage frame; double aspect = host.aspectRatio();
                    const bool restored = named ? movie.loadFile(command.path,frame,aspect,missing,error)
                                                : movie.loadSlot(command.value,frame,aspect,missing,error);
                    if (restored) {
                        ++scriptGeneration; scriptEvent(ScriptEvent::LoadState);
                        if (inputDisplayEnabled) { frameInput = host.inputDisplay(false); publishInput(); }
                        achievements.reset();
                        clearHistory(); clearAudio(); resetMetrics();
                        if (!frame.isNull()) presentFrame(frame,aspect,{},host.inputViewport(),scriptOverlay);
                        movieStatus(true);
                        emit actionCompleted(named ? Localization::text(QStringLiteral("Загружено из файла: %1")).arg(QFileInfo(command.path).fileName())
                                                   : Localization::text(QStringLiteral("Загружено: слот %1")).arg(command.value));
                        pacer.reset(nowNs());
                    } else emit actionNotice(error);
                } else {
                    LibretroHost::StateLoadError failure;
                    const auto loadState = [&] {
                        return named ? host.loadStateFromFile(command.path,error,&failure)
                                     : host.loadState(command.value,error,&failure);
                    };
                    if (loadState()) {
                        ++scriptGeneration; scriptEvent(ScriptEvent::LoadState);
                        if (inputDisplayEnabled) { frameInput = host.inputDisplay(false); publishInput(); }
                        clearHistory(); clearAudio(); resetMetrics();
                        if (paused || backgroundPaused_.load() || networkMode == 1) {
                            networkRewindImage = {};
                            networkRewindLinkPreview.clear();
                            if (host.previewLoadedState()) {
                                // This is a predictive video preview: the core is restored
                                // to the pre-preview state. Keep its image free of Lua
                                // drawings until the next actually executed game frame.
                                scriptOverlay.reset();
                                presentHostFrame();
                            } else {
                                // A failed preview restore must not become the live timeline.
                                auto restoreScriptData = std::exchange(host.restoreScriptData, {});
                                const bool recovered = loadState();
                                host.restoreScriptData = std::move(restoreScriptData);
                                if (!recovered) { emit errorOccurred(error); break; }
                                emit actionNotice(Localization::text(QStringLiteral("Не удалось обновить изображение сохранения.")));
                            }
                        }
                        if (networkMode==1) networkDirty=true;
                        emit actionCompleted(named ? Localization::text(QStringLiteral("Загружено из файла: %1")).arg(QFileInfo(command.path).fileName())
                                                   : Localization::text(QStringLiteral("Загружено: слот %1")).arg(command.value));
                        pacer.reset(nowNs());
                    } else if (failure == LibretroHost::StateLoadError::Missing) emit actionNotice(error);
                    else emit errorOccurred(error);
                }
                slotStatus();
                break;
            }
            case Type::DebugMasks: {
                const auto previousAudio = host.debugAudioMask();
                host.setDebugMasks(achievementHardcore ? 0u : quint32(command.value),command.requestId);
                if (host.debugAudioMask() != previousAudio) clearAudio();
                break;
            }
            case Type::DebugBackdrop: host.setDebugBackdrop(quint32(command.value)); break;
            case Type::DebugGain: host.setDebugAudioGain(unsigned(command.value),unsigned(command.requestId)); break;
            case Type::Slots:
                if(command.requestId){
                    // Metadata only, on explicit UI request. Never read state payloads or guess another game's path.
                    QVector<qint64> modified(10,0);QStringList paths;unsigned occupied=networkMode==2?networkSlots:0;
                    if(networkMode!=2){
                        paths=movie.active()?movie.slotPaths():host.stateSlotPaths();
                        for(int slot=0;slot<std::min(10,int(paths.size()));++slot){
                            const QFileInfo file(paths[slot]);if(file.isFile()){
                                occupied|=1u<<slot;modified[slot]=file.lastModified().toMSecsSinceEpoch();
                            }
                        }
                    }
                    emit stateSlotDetailsReady(command.requestId,occupied,modified,paths);
                }else slotStatus(command.value);
                break;
            }
            if (scripts.hasScripts()) {
                switch (command.type) {
                case Type::NetMode: case Type::NetLinkCable: case Type::NetReceiveState:
                case Type::HardReset:
                case Type::MovieRecord: case Type::MoviePlay: case Type::MovieResume:
                case Type::MovieFork: case Type::MovieStop: case Type::Region:
                case Type::Disc: case Type::DiscIndex: case Type::Eject:
                    if (!scripts.compatible(host)) {
                        stopScripts(Localization::text(QStringLiteral("Скрипты остановлены: игра или оборудование изменились.")));
                    }
                    break;
                default: break;
                }
            }
            if (inputDisplayEnabled) {
                switch (command.type) {
                case Type::Load: case Type::Close: case Type::Reset: case Type::HardReset:
                case Type::NetMode: case Type::NetLinkCable:
                case Type::MovieRecord: case Type::MoviePlay:
                case Type::MovieResume: case Type::MovieFork: case Type::MovieStop:
                case Type::Port: case Type::Adapter: case Type::ControllerKind: case Type::ControllerType:
                case Type::Region:
                    frameInput = host.inputDisplay(false);
                    publishInput();
                    break;
                default: break;
                }
            }
            switch(command.type) {
            case Type::Load: case Type::Close: case Type::HardReset: case Type::NetMode:
            case Type::Region: case Type::NetLinkCable:
            case Type::NetReceiveState: case Type::MovieRecord: case Type::MoviePlay:
            case Type::MovieResume: case Type::MovieFork: case Type::MovieStop: case Type::MovieTakeOver: {
                const bool sms=host.isMasterSystem();
                if(sms!=masterSystem){masterSystem=sms;emit masterSystemChanged(sms);}
                const bool gg=host.isGameGear();
                if(gg!=gameGear){gameGear=gg;emit gameGearChanged(gg);}
                updateDebugControls();
                break;
            }
            default:break;
            }
        }
        if (!pending.empty()) {
            refreshMegaLdSide();
            publishClock();
            if (heartBeat_.exchange(host.hasHeartBeat()) != host.hasHeartBeat()) emit heartBeatChanged(host.hasHeartBeat());
            const bool jcart=host.hasJCart();
            if(jcart_.exchange(jcart)!=jcart)emit jcartChanged(jcart);
            const auto effectiveAdapter = int(host.controllerAdapter());
            const auto playerCount = host.controllerPlayerCount();
            if (controllerAdapter_.exchange(effectiveAdapter) != effectiveAdapter || controllerPlayerCount_.load() != playerCount) {
                controllerPlayerCount_.store(playerCount);
                emit controllerTopologyChanged(effectiveAdapter,playerCount);
            }
        }
        if (!pending.empty() && host.debuggerAttached()) publishDebugger();
        if (host.debuggerAttached() && (achievementHardcore || networkMode || videoExport)) {
            host.debuggerDetach();publishDebugger();
        }
        // Between complete frame executions, after all queued state changes.
        // An inactive inspector costs one atomic check; no timer or memory copy.
        if ((achievementHardcore || videoExport) && scripts.hasScripts()) {
            stopScripts(Localization::text(QStringLiteral("Lua недоступен в Hardcore и при экспорте видео.")));
            if (host.loaded() && !host.frame().isNull()) presentHostFrame();
        }
        processMovieFile();
        if(tas.active() || tas.busy()) {
            const bool wasActive=tas.active(),wasSeeking=tas.seeking();
            QString error;const bool changed=tas.tick(error);
            if(!error.isEmpty())tasError=error;
            if(tas.active()) {
                achievementSuppressed=true;
                if(!wasActive) {
                    paused=true;emit pausedChanged(true);movieStatus(true);emit movieHardwareChanged(movie.controllers());
                    clearHistory();rewind_.store(false);emit rewindingChanged(false);
                    clearAudio();presentHostFrame();publishClock(true);publishMovieTopology();scripts.invalidateTimeline(true);scripts.restoreTimeline({});
                    scriptOverlay.reset();++scriptGeneration;
                    if(!host.movieCompatibilityWarning().isEmpty())emit movieCompatibilityWarning(host.movieCompatibilityWarning());
                }
                const auto status=tas.playbackStatus();
                if(wasSeeking && !status.seeking && status.frameValid) {
                    presentTasBoundary();
                }
                if(wasSeeking && status.seeking && status.frameValid) {
                    if(nowNs()>=nextTasStatus) {presentHostFrame();publishClock();}
                }
                if(changed)publishTas(!status.seeking);
                if(status.seeking){std::this_thread::yield();continue;}
            } else if(changed)publishTas(true);
        }
        processScriptControls();
        bool scriptUiChanged=false;
        if (scriptUiEventsPending_.load() && !networkRemoteRewinding &&
            !(rewind_.load() && !paused) && !host.debuggerFramePending()) {
            const auto deadline=Clock::now()+std::chrono::milliseconds(2);
            scriptPolicy();
            for (int count=0;count<4;++count) {
                ScriptUiEvent event;
                {
                    std::lock_guard<std::mutex> lock(scriptMutex_);
                    if (scriptUiEvents_.empty()) {scriptUiEventsPending_.store(false);break;}
                    event=std::move(scriptUiEvents_.front());scriptUiEvents_.pop_front();
                    scriptUiEventsPending_.store(!scriptUiEvents_.empty());
                }
                if (host.loaded() && scripts.hasScripts() && !achievementHardcore && !videoExport)
                    scriptUiChanged=scripts.dispatchUi(event,host,scriptGeneration,
                        host.runClock().frames,int(host.inspectionPresentedInstance())) || scriptUiChanged;
                // Apply this handler's controls before accepting another click: a reset
                // or load invalidates events queued against the previous timeline.
                processScriptControls();
                if (Clock::now()>=deadline) break;
            }
        }
        if (scriptUiChanged && host.loaded() && !networkRemoteRewinding) {
            scriptEvent(ScriptEvent::Draw);
            if (!host.frame().isNull()) presentHostFrame();
        }
        processInspection();
        processTrace();
        processCoverage();
        if (videoPending && videoRecorder.completed()) {
            const auto result = videoRecorder.result();
            host.setRecordingVideoEnabled(false);
            if (videoExport) {
                paused = true; emit pausedChanged(true); clearAudio();
                movieStatus(true); pacer.reset(nowNs()); resetMetrics();
            }
            videoPending = false; videoExport = false;
            emit videoRecordingChanged(false,false,videoPath);
            if (result.paths.size() > 1) emit notification(Localization::text(QStringLiteral(
                "Размер кадра изменился: видео сохранено в %1 частях.")).arg(result.paths.size()));
            emit videoRecordingFinished(videoPath,result.error);
        }
        if (videoExport) {
            if (!videoRecorder.accepting()) {
                host.setRecordingVideoEnabled(false);
                std::this_thread::sleep_for(std::chrono::milliseconds(2)); continue;
            }
            if (!videoRecorder.capacityAvailable()) {
                // Backpressure only for offline export. Keep processing commands
                // each iteration so cancellation and shutdown remain responsive.
                std::this_thread::sleep_for(std::chrono::milliseconds(1)); continue;
            }
            QString error;
            if (!movie.beforeFrame({},error)) {
                if (!error.isEmpty()) videoRecorder.abort(error);
                else finishVideo();
                continue;
            }
            host.runFrame(true,true);
            captureVideo(); movie.afterFrame();
            const auto now = nowNs();
            if (now >= nextVideoProgressNs || movie.mode() == MovieSession::Finished) {
                emit videoExportProgress(movie.position(),movie.length());
                if (inputDisplayEnabled) frameInput = host.inputDisplay();
                presentHostFrame(); movieStatus();
                nextVideoProgressNs = now + 100000000;
            }
            if (movie.mode() == MovieSession::Finished) finishVideo();
            continue;
        }
        if (networkMode == 1 && networkDirty) for (int i=0;i<networkRoster.size();++i) {
            auto peer=networkRoster[i].toObject();
            if (peer.value("role").toInt() > int(host.controllerPlayerCount())) {
                peer.insert("role",0);networkRoster[i]=peer;networkDirty=true;
            }
        }
        if(networkDirty && networkMode==1 && host.loaded()) networkSnapshot();
        const bool networkRewindActive = rewind_.load() && !paused;
        const bool trackNetworkAchievements=networkMode && networkReady &&
            !achievementSuppressed && achievementNetworkRole>0 && achievementState.enabled &&
            achievementState.loggedIn && !achievementState.loading && achievementState.gameId &&
            achievementState.unlocked<achievementState.total && !networkRewindActive && !networkRemoteRewinding;
        if (trackNetworkAchievements!=networkAchievementTracking) {
            resetNetworkAchievements();
            networkAchievementTracking=trackNetworkAchievements;
        }
        networkTimeline.setAchievementsEnabled(trackNetworkAchievements);
        if(networkMode && networkTimeline.active()) {
            QString networkError;
            if(networkReady && !networkRewindActive && !networkRemoteRewinding && !networkTimeline.idle(networkError)) {
                networkReady=false;
#ifdef KEGA_NETPLAY_TEST_INPUTS
                qWarning("GGPO idle failure: %s",qPrintable(networkError));
#endif
                emit networkResyncRequested();
            }
        }
        if (networkMode && networkReady)
            networkTimeline.processConfirmedAchievements(evaluateConfirmedAchievements);
        if(networkMode && networkTimeline.active()) {
            QJsonObject quality;
            const bool realtime=networkReady && !paused && !networkWaiting_.load() &&
                !rewind_.load() && !networkRemoteRewinding && !fastForward_.load();
            if(networkTimeline.takeQuality(quality,realtime) && !networkQualityPending_.exchange(true)) {
                networkQualityVisible=true;emit networkQualityChanged(quality);
            }
        } else if(networkQualityVisible && !networkQualityPending_.exchange(true)) {
            networkQualityVisible=false;emit networkQualityChanged(QJsonObject{{"active",false}});
        }
        if(networkMode && (networkWaiting_.load() || (networkMode==2 && !networkReady))) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2)); continue;
        }
        if (Clock::now() >= nextAchievementIdle) {
            achievements.idle(); nextAchievementIdle = Clock::now() + std::chrono::milliseconds(100);
        }
        if (achievementPolicyRejected) {
            achievementPolicyRejected = false; achievementResetRequested = false;
            achievements.configure(achievementEnabled,false); achievements.refresh();
        }
        if (achievementResetRequested) {
            achievementResetRequested = false;
            QString resetError;
            const bool hadGame = host.loaded();
            if (hadGame && host.hardReset(resetError)) {
                achievements.reset(); clearHistory(); clearAudio(); pacer.reset(nowNs()); resetMetrics();
            } else if (hadGame) {
                achievementStatusOverride = resetError;
                achievements.configure(achievementEnabled,false); achievements.refresh();
                loaded_.store(host.loaded());
                if (!host.loaded()) { achievements.unloadGame(); emit gameClosed(); }
            }
        }
        const bool requestedHistoryEnabled = rewindEnabled_.load() && !achievementHardcore && networkMode!=2 && !tas.active();
        const int requestedHistoryMemoryMiB = rewindMemoryMiB_.load();
        if (historyEnabled != requestedHistoryEnabled) {
            historyEnabled = requestedHistoryEnabled;
            clearHistory();
        }
        if (historyMemoryMiB != requestedHistoryMemoryMiB) {
            historyMemoryMiB = requestedHistoryMemoryMiB;
            const auto checkpoints = history.buffer().size();
            history.buffer().setByteLimit(qsizetype(historyMemoryMiB) * 1024 * 1024);
            if (rewindLatched && history.buffer().size() < checkpoints) {
                const auto removedMs = qint64(std::llround(double(checkpoints-history.buffer().size()) * rewindStepMs));
                rewindLastProgressMs = rewindAvailableMs();
                rewindTotalMs = std::max(rewindLastProgressMs,rewindTotalMs-removedMs);
                emit rewindProgress(rewindLastProgressMs,rewindTotalMs);
            }
        }
        const bool background = !networkMode && backgroundPaused_.load();
        if (background && !lastAchievementBackground && achievementHardcore && !achievements.canPause()) {
            achievementStatusOverride = Localization::text(QStringLiteral("Частые паузы: Hardcore отключён для этой сессии."));
            achievements.configure(achievementEnabled,false); achievements.refresh();
        }
        lastAchievementBackground = background;
        // Achievement HTTP is asynchronous and must never gate gameplay.
        // Its completion callback publishes GameReady only when data is usable.
        const bool nowPaused = host.loaded() && (paused || background);
#ifdef Q_OS_ANDROID
        if (nowPaused || !host.loaded() || backgroundPaused_.load()) frameCpus.release();
#endif
        if (nowPaused != effectivePaused) {
            effectivePaused = nowPaused; emit effectivePauseChanged(nowPaused); clearAudio(); pacer.reset(nowNs());
        }
        // Keep holding the oldest checkpoint even after pausing and resuming.
        // A single remaining checkpoint must never restart forward execution.
        const bool canReverse = history.hasHistory();
        // Explicit pause stops automatic rewind, but the manual frame commands below
        // still execute while rewind/fast-forward remain requested.
        const bool reverse = rewind_.load() && historyEnabled && canReverse && host.loaded() && !nowPaused && !achievementHardcore && !optionsPending;
        const bool metricsRunning = emulationFpsEnabled && host.loaded() &&
            !nowPaused && !reverse && !networkRemoteRewinding;
        if (metricsRunning != metricsWindowRunning) {
            metricsWindowRunning = metricsRunning;
            resetMetrics();
        }
        if (metricsRunning) {
            double framesPerSecond = 0.0;
            if (metrics.takeSample(nowNs(), framesPerSecond))
                emit emulationFpsChanged(framesPerSecond);
        }
        if (reverse != rewindLatched) {
            rewindLatched = reverse; clearAudio(); pacer.reset(nowNs());
            if (reverse) {
                rewindStepMs = 1000.0 / host.fps();
                rewindTotalMs = rewindAvailableMs();
                rewindLastProgressMs = rewindTotalMs;
                rewindStartedNs = nowNs();
                nextRewindProgressNs = rewindStartedNs + 100000000;
                if (networkMode == 1) frameInput = host.inputDisplay();
                networkRewindImage=host.frame();networkRewindAspect=host.aspectRatio();networkRewindLinkPreview.clear();
                if(host.linkCableEnabled())networkRewindImage=combineLinkPreview(host.frameForLinkRole(1),host.aspectRatioForLinkRole(1),
                    host.frameForLinkRole(2),host.aspectRatioForLinkRole(2),networkRewindLinkPreview);
                nextNetworkRewind=0;lastNetworkRewindRemaining=-1;
                rewindStatus(true);
                emit rewindProgress(rewindTotalMs,rewindTotalMs);
            } else {rewindStatus(networkRemoteRewinding);networkRewindImage={};networkRewindLinkPreview.clear();}
        }
        if (reverse) {
            const bool requestedAudio = rewindAudioEnabled_.load();
            if (rewindAudioEnabled != requestedAudio) {
                rewindAudioEnabled = requestedAudio; clearAudio();
            }
            rewindStatus(true);
            int factor = rewindFactor_.load();
            if (factor == 0) {
                const auto doublings = std::min<qint64>((nowNs() - rewindStartedNs) / 2000000000LL,4);
                factor = 1 << doublings;
            }
            restorePreviousFrame(false,factor);
            const qint64 remainingMs = std::min(rewindTotalMs,rewindAvailableMs());
            const qint64 progressNow = nowNs();
            if (remainingMs != rewindLastProgressMs && progressNow >= nextRewindProgressNs) {
                rewindLastProgressMs = remainingMs;
                nextRewindProgressNs = progressNow + 100000000;
                emit rewindProgress(remainingMs,rewindTotalMs);
            }
            if(networkMode==1 && progressNow>=nextNetworkRewind) {
                if(remainingMs!=lastNetworkRewindRemaining && networkRewindPreview(remainingMs,rewindTotalMs))lastNetworkRewindRemaining=remainingMs;
                nextNetworkRewind=progressNow+100000000;
            }
            // Hold at the oldest checkpoint rather than inadvertently running forward.
            const auto deadline = pacer.next(nowNs(),qint64(rewindStepMs * 1000000.0));
            waiter.waitUntil(deadline);
            continue;
        }
        const auto batteryNow = Clock::now();
        if (host.loaded() && !reverse &&
            batteryNow - lastBatteryCheck >= std::chrono::seconds(1)) {
            QString error;
            const auto milliseconds = std::chrono::duration_cast<std::chrono::milliseconds>(
                batteryNow.time_since_epoch()).count();
            if (!host.pollSaveRam(milliseconds, error)) emit notification(error);
            lastBatteryCheck = batteryNow;
        }
        if(tas.active()) {
            const bool forwardHeld=frameAdvanceHeld_.load(),reverseHeld=frameBackHeld_.load();
            if(paused && !background && (forwardHeld || reverseHeld) && nowNs()>=nextHeldFrameNs) {
                TasCommand request;request.kind=TasCommand::Step;request.value=reverseHeld?-1:1;
                applyTasCommand(request);publishTas(true);nextHeldFrameNs=nowNs()+33333333;continue;
            }
            if(!forwardHeld && !reverseHeld)nextHeldFrameNs=nowNs()+350000000;
        }
        const bool backHeld = !tas.active() && frameBackHeld_.load() && !networkMode && paused && host.loaded() &&
            !background && !achievementHardcore && !optionsPending;
        if (backHeld && !backHeldLatched) nextBackFrameNs = nowNs() + 350000000;
        if (backHeld && backHeldLatched && nowNs() >= nextBackFrameNs) {
            restorePreviousFrame(true);
            nextBackFrameNs = nowNs() + 33333333;
        }
        backHeldLatched = backHeld;
        const bool stepHeld = !tas.active() && networkMode!=2 && frameAdvanceHeld_.load() && host.loaded() && paused && !background && !achievementHardcore;
        if (stepHeld && !stepHeldLatched) nextHeldFrameNs = nowNs() + 350000000;
        if (stepHeld && stepHeldLatched && nowNs() >= nextHeldFrameNs) {
            frameRequested = true; nextHeldFrameNs = nowNs() + 33333333;
        }
        stepHeldLatched = stepHeld;
        const bool scriptFrameRequested=std::any_of(scriptSteps.cbegin(),scriptSteps.cend(),
            [&](const ScriptControl& request) { return scripts.ownsControl(request) && !movieWaitsFor(request); });
        if ((frameRequested || scriptFrameRequested) && host.loaded() && paused && !background && !achievementHardcore && !networkRemoteRewinding) {
            if(networkMode==1 && !networkStepAnnounced) {
                networkStepAnnounced=true;emit networkStepRequested(networkEpoch);
            }
            networkTimeline.setHistoryEnabled(historyEnabled&&networkMode==1);
            if (!networkMode && !optionsPending) {
                manualHistory = !historyEnabled;
                seedHistory();
            }
            if (!beforeFrame()) continue;
            frameRequested=false;networkStepAnnounced=false;
            debugFrame={true,true,false,true,100,1};
            if (!host.runDebugFrame(true,videoPending && videoRecorder.accepting())) {
                stoppedInDebugger();continue;
            }
            finishFramePipeline();
            if (host.debuggerAttached()) publishDebugger();
            continue;
        }
        if (!host.loaded() || nowPaused || networkRemoteRewinding) {
#ifdef Q_OS_ANDROID
            // No frame deadlines while the local game is covered or unloaded.
            const int idleMs=(!networkMode && (background || !host.loaded())) ? 16 : 4;
#else
            constexpr int idleMs=4;
#endif
            std::this_thread::sleep_for(std::chrono::milliseconds(idleMs)); continue;
        }
        if (manualHistory) clearHistory();
        const bool fast = fastForward_.load();
        const int requestedPercent = gameSpeedPercent_.load();
        const int speedPercent = (fast || networkMode) ? 100 :
            std::max(achievementHardcore ? 100 : 5,requestedPercent);
        if (fast != fastLatched || speedPercent != previousSpeedPercent) {
            previousSpeedPercent = speedPercent;
            fastLatched = fast; clearAudio(); pacer.reset(nowNs()); nextPresentationNs = 0;
            resetMetrics();
        }
        // At 5% a PAL frame lasts 400 ms. Feed the device small chunks
        // throughout that interval and service commands between them.
        if (slowDeadlineNs) {
            const auto now = nowNs();
            if (now < slowDeadlineNs) {
                qint64 wake = slowDeadlineNs;
                if (slowOffset < slowAudio.size()) {
                    const auto chunkDue = [&] {
                        return slowStartNs + (slowDeadlineNs-slowStartNs)*slowOffset/slowAudio.size();
                    };
                    if (now >= chunkDue()) {
                        const auto bytes = std::min<qsizetype>(slowAudio.size()-slowOffset,
                                                               4 * std::max(1,host.sampleRate()/100));
                        emit audioSamples(slowAudio.mid(slowOffset,bytes),host.sampleRate());
                        slowOffset += bytes;
                    }
                    wake = chunkDue();
                }
                waiter.waitUntil(std::min<qint64>(wake,now+10000000));
                continue;
            }
            // A late frame still owns valid PCM. Drain its remaining tail
            // before the next frame replaces the single pending buffer.
            if (slowOffset < slowAudio.size())
                emit audioSamples(slowAudio.mid(slowOffset),host.sampleRate());
            slowAudio.clear();
            slowDeadlineNs = 0;
        }
        const int factor = fast ? fastForwardFactor_.load() : 1;
        const bool finalMovieFrame = movie.readOnly() && movie.position() + 1 >= movie.length();
        const bool present = !fast || finalMovieFrame || nowNs() >= nextPresentationNs;
        if (!networkMode && !fast && historyEnabled && !optionsPending) seedHistory();
        if (!beforeFrame()) continue;
        networkTimeline.setHistoryEnabled(historyEnabled&&networkMode==1&&!fast);
        // Only an executed fast frame creates a gap. Toggles while paused or
        // waiting for network input must preserve the existing timeline.
        if (fast && history.hasHistory()) clearHistory();
        // Fast-forward omits unseen rendering, PCM copies and rewind recording.
        // Emulated CPU/audio state still advances normally.
        const bool capture = videoPending && videoRecorder.accepting();
        debugFrame={true,false,fast,present,speedPercent,factor};
        if (!host.runDebugFrame(!fast || present || optionsPending || capture, !fast || capture)) {
            stoppedInDebugger();continue;
        }
        finishFramePipeline();
    }
    host.finishDebugFrame();finishFramePipeline();host.debuggerDetach();
    finishVideo();
    // Finish the pending file result before releasing its detached tape. A
    // prepared load is discarded during shutdown, even if it passed validation.
    if (movieFile) {
        movieFile->future.wait();
        if (movieFile->saving) processMovieFile();
        else movieFile.reset();
    }
    if (detachedMovie.tape && !scriptMovieError.isEmpty()) emit errorOccurred(scriptMovieError);
    // The encoder drains its bounded queue in its own destructor, after core shutdown.
    QString movieError;
    if(tas.active() || tas.busy())tas.close(movieError,true);
    if (movie.active()) {
        if (!movie.finish(true,movieError)) emit errorOccurred(movieError);
    }
    achievements.unloadGame();
    host.captureAchievementProgress = {}; host.restoreAchievementProgress = {};
    host.captureScriptData = {}; host.validateScriptData = {}; host.restoreScriptData = {};
    networkTimeline.stop();
    if(networkQualityVisible)emit networkQualityChanged(QJsonObject{{"active",false}});
    host.setDebugAccessObserver({},nullptr,nullptr);
    scripts.endAccessFrame();
    scripts.stopAll({});
    host.unload();
    loaded_.store(false);
}

void EmulationSession::setScKeys(const QByteArray& keys) {
    if(keys.size()!=ScKeyboard::Bytes)return;
    std::lock_guard<std::mutex> lock(picoMutex_);
    std::memcpy(scKeys_.data(),keys.constData(),scKeys_.size());
}

void EmulationSession::setPicoInput(const QByteArray& input) {
    if(input.size()!=32 || !kr_pico_input_valid(reinterpret_cast<const uint8_t*>(input.constData())))return;
    std::lock_guard<std::mutex> lock(picoMutex_);
    const auto previousPage=picoInput_[1],previousWord=picoInput_[19];
    std::memcpy(picoInput_.data(),input.constData(),32);
    if(picoInput_[1]==255)picoInput_[1]=previousPage;
    if(!picoInput_[19])picoInput_[19]=previousWord;
}
