#include "TasController.h"
#include "LibretroHost.h"
#include "MovieSession.h"
#include "MovieFileTask.h"
#include "i18n/Localization.h"
#include <algorithm>
#include <chrono>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QSaveFile>

namespace {
bool fail(QString& error,const char* s){error=Localization::text(QString::fromUtf8(s));return false;}
}
TasController::TasController(LibretroHost& host,MovieSession& movie,const QString& directory)
    :host_(host),movie_(movie),playback_(host,movie,input_),directory_(directory) {pool_.setMaxThreadCount(1);pool_.setExpiryTimeout(-1);}
TasController::~TasController(){QString ignored;close(ignored);pool_.waitForDone();}
void TasController::stopTransport(){playing_=recording_=false;input_.endEditGroup();}
bool TasController::close(QString& error,bool unload) {
    stopTransport();
    if(!playback_.close(error,unload))return false;
    input_.clear();clipboard_.clear();clipboard_.shrink_to_fit();path_.clear();dirty_=false;
    // File jobs are detached from the core and may finish safely after close.
    if(file_)file_->revision=0;
    return true;
}
bool TasController::start(QString& error) {
    if(!playback_.open(error)) {
        input_.clear();path_.clear();dirty_=false;stopTransport();return false;
    }
    dirty_=true;++changes_;autoRevision_=0;nextAutosave_=std::chrono::steady_clock::now()+std::chrono::minutes(2);first_=0;stopTransport();return true;
}
bool TasController::edited(QString& error) {
    dirty_=true;++changes_;
    const quint64 target=std::min(playback_.status().seeking?playback_.status().target:movie_.position(),input_.size());
    return playback_.seek(target,error);
}
bool TasController::command(const TasCommand& c,QString& error) {
    error.clear();
    if(c.kind==TasCommand::Rows) {first_=c.first;rows_=unsigned(std::clamp<quint64>(c.count,1,512));viewRequest_=c.request;return true;}
    if(c.kind==TasCommand::Close)return close(error);
    if(c.kind==TasCommand::Import || c.kind==TasCommand::LoadProject) {
        if(active() || movie_.active() || busy())return fail(error,"Сначала закройте текущий проект TAS.");
        file_.emplace(FileJob{submitMovieFileTask(pool_,[path=c.path,kind=c.kind]{FileResult result;
            if(kind==TasCommand::Import)result.tape.load(path,result.error);
            else {result.project=std::make_unique<TasInputEditor>();result.project->loadProject(path,result.cursor,result.error);}
            return result;}),c.kind,c.path,1});return true;
    }
    if(c.kind==TasCommand::New) {
        if(active() || movie_.active() || busy())return fail(error,"Сначала закройте текущий проект TAS.");
        if(!movie_.startRecording({},error,false))return false;
        MovieTape tape;
        if(!movie_.detachRecording(tape,error))return false;
        // A short blank work area is editable immediately; recording extends it.
        if(!tape.appendRepeated({},300,error) || !input_.importTape(tape,error))return false;
        return start(error);
    }
    if(!active())return fail(error,"Нет активного редактора TAS.");
    if(c.kind==TasCommand::Seek) {stopTransport();return playback_.seek(c.first,error);}
    if(c.kind==TasCommand::Cancel) {stopTransport();return playback_.cancel(error);}
    if(c.kind==TasCommand::Play || c.kind==TasCommand::Record) {
        if(!c.value) {
            if(c.kind==TasCommand::Record)stopTransport();
            else {playing_=false;input_.endEditGroup();}
            return playback_.cancel(error);
        }
        if(seeking())return fail(error,"Дождитесь завершения перехода TAS.");
        if(busy() && c.kind==TasCommand::Record)return fail(error,"Дождитесь завершения текущей операции с записью.");
        if(c.kind==TasCommand::Record) {
            if(!c.mask || (unsigned(c.mask)>>MaxControllerPlayers))return fail(error,"Некорректный игрок TAS.");
            stopTransport();recording_=true;recordPlayers_=unsigned(c.mask);
        }
        playing_=true;
        if(recording_)input_.beginEditGroup();
        return true;
    }
    if(c.kind==TasCommand::Step) {
        stopTransport();const auto pos=movie_.position();
        const quint64 target=c.value<0?(pos?pos-1:0):std::min(pos+1,input_.size());
        return playback_.seek(target,error);
    }
    if(c.kind==TasCommand::Export || c.kind==TasCommand::SaveProject || c.kind==TasCommand::AutoSave) {
        if(busy())return fail(error,"Дождитесь завершения текущей операции с записью.");
        const auto frozen=input_.freeze(movie_.position());
        file_.emplace(FileJob{submitMovieFileTask(pool_,[frozen,path=c.path,kind=c.kind]{
            FileResult result;
            if(!QDir().mkpath(QFileInfo(path).absolutePath())) {result.error=Localization::text(QStringLiteral("Не удалось создать папку проекта TAS."));return result;}
            if(kind==TasCommand::Export)TasInputEditor::exportFrozen(frozen,path,result.error);
            else {
                if(kind==TasCommand::AutoSave && QFileInfo::exists(path)) {
                    QFile previous(path);QSaveFile backup(path+QStringLiteral(".bak"));
                    if(!previous.open(QIODevice::ReadOnly) || !backup.open(QIODevice::WriteOnly)) {result.error=Localization::text(QStringLiteral("Не удалось сохранить резервную копию TAS."));return result;}
                    while(!previous.atEnd()) {const auto chunk=previous.read(65536);if(chunk.isEmpty() || backup.write(chunk)!=chunk.size()){result.error=previous.errorString();return result;}}
                    if(!backup.commit()){result.error=backup.errorString();return result;}
                }
                TasInputEditor::saveProject(frozen,path,result.error);
            }
            return result;}),c.kind,c.path,changes_});return true;
    }
    if(busy())return fail(error,"Дождитесь завершения текущей операции с записью.");
    if(playing_ || recording_)stopTransport();
    if(c.kind==TasCommand::BeginGroup){input_.beginEditGroup();return true;}
    if(c.kind==TasCommand::EndGroup){input_.endEditGroup();return true;}
    const auto revision=input_.lastChange().revision;
    bool changed=false;
    switch(c.kind) {
    case TasCommand::Buttons:
        changed=input_.setButtons(c.first,c.count,c.player,c.mask,c.value!=0,error);break;
    case TasCommand::Value: {
        const bool repeatable=c.field==0 || c.field==1 || c.field==2 || c.field==3 || c.field==16 || c.field==36 || c.field==48 || (c.field>=40 && c.field<=47);
        if(c.count>1 && !repeatable)return fail(error,"Событие TAS редактируется только в одном кадре.");
        auto update=[&](MovieInput& row)->bool {
        auto invalid=[&]{return fail(error,"Некорректное значение ввода TAS.");};
        if(c.field==0 && c.player<MaxControllerPlayers) {
            if(c.value<0 || c.value>65535)return invalid();
            row.buttons[c.player]=quint16(c.value);
        } else if(c.field>=1 && c.field<=3 && c.player<MaxGunPlayers) {
            if(c.field!=3 && (c.value<-32768 || c.value>32767))return invalid();
            if(c.field==3 && (c.value<0 || c.value>1))return invalid();
            auto& aim=row.aim[c.player];
            if(c.field==1)aim=(aim&~quint64(0xffff))|quint16(c.value);
            if(c.field==2)aim=(aim&~(quint64(0xffff)<<16))|(quint64(quint16(c.value))<<16);
            if(c.field==3)aim=(aim&~(quint64(1)<<32))|(quint64(c.value)<<32);
        } else if(c.field==4) {
            if(c.value<0 || c.value>1)return invalid();
            row.commands=c.value?MovieTape::SoftReset:0;
        } else {
            if (c.field==48 && host_.isSC3000()) {
                if(!ScKeyboard::known(c.player) || c.value<0 || c.value>1)return invalid();
                ScKeyboard::set(row.pico.data(),c.player,c.value!=0);
                return true;
            }
            if(!host_.isPico())return invalid();
            if(!row.pico[0]){row.pico[0]=1;row.pico[1]=255;}
            if(c.field==16) {
                if(c.value<0 || c.value>1)return invalid();
                if(!c.value)row.pico={};
            } else if(c.field==17 || (c.field>=33 && c.field<=36)) {
                if(c.value<0 || c.value>255)return invalid();
                row.pico[c.field-16]=quint8(c.value);
            } else if(c.field>=40 && c.field<=43) {
                const bool relative=c.field>=42;
                if(c.value<(relative?-32768:0) || c.value>(relative?32767:1023))return invalid();
                const unsigned offset=relative?12+(c.field-42)*2:4+(c.field-40)*2;
                row.pico[offset]=quint8(c.value);row.pico[offset+1]=quint8(quint16(c.value)>>8);
            } else if(c.field>=44 && c.field<=47) {
                const unsigned limit=c.field==44?5:c.field==45?4:c.field==46?21:3;
                if(c.player>=limit || c.value<0 || c.value>1)return invalid();
                const unsigned offset=c.field==44?2:c.field==45?3:c.field==46?8+c.player/8:16;
                const unsigned mask=1u<<(c.field==46?c.player%8:c.player);
                row.pico[offset]=quint8(c.value?(row.pico[offset]|mask):(row.pico[offset]&~mask));
            } else return invalid();
            if(!kr_pico_input_valid(row.pico.data()))return invalid();
        }
        return true;
        };
        if(c.count==1) {
            MovieInput row;if(!input_.inputAt(c.first,row))return fail(error,"Некорректный диапазон кадров TAS.");
            if(!update(row))return false;
            changed=input_.setInput(c.first,row,error);
        } else {
            std::vector<TasInputEditor::Span> range;if(!input_.copyRange(c.first,c.count,range,error))return false;
            for(auto& span:range)if(!update(span.input))return false;
            changed=input_.splice(c.first,c.count,range,error);
        }
        break;
    }
    case TasCommand::AddMarker:changed=input_.setMarker(c.first,c.path,error);break;
    case TasCommand::RemoveMarker:changed=input_.removeMarker(c.first,error);break;
    case TasCommand::SaveBranch:
        if(!input_.saveBranch(c.path,movie_.position(),error))return false;
        dirty_=true;++changes_;return true;
    case TasCommand::RemoveBranch:
        if(input_.removeBranch(c.first)){dirty_=true;++changes_;}return true;
    case TasCommand::LoadBranch: {
        quint64 frame=0;if(!input_.loadBranch(c.first,frame,error))return false;
        dirty_=true;++changes_;return playback_.seek(frame,error);
    }
    case TasCommand::Truncate:changed=input_.splice(c.first,input_.size()-std::min(c.first,input_.size()),{},error);break;
    case TasCommand::Repeat: {
        if(c.value<1 || c.value>10000 || !c.count || c.count>MovieTape::MaxFrames/quint64(c.value))return fail(error,"Некорректный диапазон кадров TAS.");
        std::vector<TasInputEditor::Span> range;
        if(!input_.copyRange(c.first,c.count,range,error))return false;
        if(range.size()>size_t(MovieTape::maxInputRuns())/size_t(c.value))return fail(error,"Достигнут предел памяти ввода TAS.");
        const auto single=range;range.reserve(range.size()*size_t(c.value));
        for(qint64 i=1;i<c.value;++i)range.insert(range.end(),single.begin(),single.end());
        changed=input_.splice(c.first+c.count,0,range,error);break;
    }
    case TasCommand::Insert:changed=input_.splice(c.first,0,{{{},c.count}},error);break;
    case TasCommand::Delete:changed=input_.splice(c.first,c.count,{},error);break;
    case TasCommand::Clear:changed=input_.splice(c.first,c.count,{{{},c.count}},error);break;
    case TasCommand::Copy: {
        // A clipboard is user-requested and bounded separately from undo/cache.
        std::vector<TasInputEditor::Span> copy;
        if(!input_.copyRange(c.first,c.count,copy,error))return false;
        if(copy.capacity()*sizeof(TasInputEditor::Span)>8*1024*1024)return fail(error,"Буфер обмена TAS превышает 8 МиБ.");
        clipboard_=std::move(copy);return true;
    }
    case TasCommand::Paste:changed=input_.splice(c.first,0,clipboard_,error);break;
    case TasCommand::Shift:changed=input_.shiftButtons(c.first,c.count,c.value,c.player,c.mask,error);break;
    case TasCommand::Undo:changed=input_.undo();break;
    case TasCommand::Redo:changed=input_.redo();break;
    default:return fail(error,"Неизвестная команда TAS.");
    }
    if(!changed)return error.isEmpty();
    // Successful no-op edits do not change the document or require replay.
    if(input_.lastChange().revision==revision)return true;
    return edited(error);
}
bool TasController::tick(QString& error) {
    error.clear();bool changed=false;
    if(file_ && file_->result.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        FileResult result;
        try {result=file_->result.get();}
        catch(const std::exception& e){result.error=QString::fromUtf8(e.what());}
        auto job=std::move(*file_);file_.reset();changed=true;
        if(job.revision) {
            error=result.error;
            if(error.isEmpty() && (job.kind==TasCommand::Import || job.kind==TasCommand::LoadProject)) {
                if(job.kind==TasCommand::Import){if(!input_.importTape(result.tape,error))return true;path_.clear();}
                else {input_.swap(*result.project);path_=job.path;}
                if(!start(error))return true;
                if(job.kind==TasCommand::LoadProject){dirty_=false;playback_.seek(result.cursor,error);}
            } else if(error.isEmpty() && job.kind==TasCommand::SaveProject) {
                path_=job.path;if(job.revision==changes_)dirty_=false;
            } else if(error.isEmpty() && job.kind==TasCommand::AutoSave)autoRevision_=job.revision;
        }
    }
    if(active() && !busy() && dirty_ && changes_!=autoRevision_ && !directory_.isEmpty() && std::chrono::steady_clock::now()>=nextAutosave_) {
        nextAutosave_=std::chrono::steady_clock::now()+std::chrono::minutes(2);
        TasCommand save;save.kind=TasCommand::AutoSave;
        save.path=path_.isEmpty()?QDir(directory_).filePath(QFileInfo(host_.gamePath()).completeBaseName()+QStringLiteral(".autosave.krtas"))
                                  :path_.left(path_.size()-6)+QStringLiteral(".autosave.krtas");
        command(save,error);changed=true;
    }
    if(seeking()) {
        const auto result=playback_.advance(error);
        if(result==TasPlayback::Result::Failed)stopTransport();
        changed=true;
    }
    return changed;
}
bool TasController::beforeFrame(const MovieInput& live,QString& error,MovieInput* applied) {
    if(!playing_ || seeking())return false;
    if(recording_) {
        const auto position=movie_.position();MovieInput next;
        if(position<input_.size())input_.inputAt(position,next);
        for(unsigned p=0;p<MaxControllerPlayers;++p)if(recordPlayers_&(1u<<p))next.buttons[p]=live.buttons[p];
        for(unsigned p=0;p<MaxGunPlayers;++p)if(recordPlayers_&(1u<<p))next.aim[p]=live.aim[p];
        if(recordPlayers_&1u)next.pico=live.pico;
        // Preserve recorded reset events; live reset is an explicit table action.
        const bool ok=position<input_.size()?input_.setInput(position,next,error):input_.splice(position,0,{{next,1}},error);
        if(!ok){stopTransport();return false;}
        dirty_=true;++changes_;
        // Only state after this boundary is invalid; no replay or future trimming.
        if(!playback_.seek(position,error)){stopTransport();return false;}
    }
    if(movie_.position()>=input_.size()){stopTransport();return false;}
    if(!movie_.beforeFrame({},error,applied)){stopTransport();return false;}
    return true;
}
void TasController::afterFrame() {movie_.afterFrame();playback_.observeFrame();if(!recording_ && movie_.position()>=input_.size())stopTransport();}
TasSnapshot TasController::snapshot() const {
    TasSnapshot result;const auto state=playback_.status();
    result.active=active();result.busy=busy();result.playing=playing_;result.recording=recording_;
    result.seeking=state.seeking;result.frameValid=state.frameValid;result.dirty=dirty_;
    result.frames=input_.size();result.position=state.position;result.target=state.target;
    result.revision=input_.lastChange().revision;result.first=first_;result.viewRequest=viewRequest_;
    result.canUndo=input_.canUndo();result.canRedo=input_.canRedo();result.clipboard=!clipboard_.empty();
    result.calculatedThrough=state.calculatedThrough;
    result.cacheBytes=state.cacheBytes;result.inputBytes=input_.inputBytesUsed();
    result.topology=host_.inputDisplay(false);
    result.markers=input_.markers();result.branches=input_.branches();
    result.gameName=QFileInfo(host_.gamePath()).completeBaseName();
    result.path=path_;result.metadata=input_.metadata();result.fps=movie_.frameRate();
    if(first_<input_.size()) {
        const auto count=std::min<quint64>(rows_,input_.size()-first_);result.rows.reserve(int(count));
        for(quint64 i=0;i<count;++i){MovieInput input;input_.inputAt(first_+i,input);result.rows.push_back(input);}
    }
    return result;
}
