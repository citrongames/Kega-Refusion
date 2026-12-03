#include "TasPlayback.h"
#include "TasInputEditor.h"
#include "MovieSession.h"
#include "LibretroHost.h"
#include "i18n/Localization.h"
#include <QElapsedTimer>
#include <algorithm>

namespace {
constexpr qsizetype MaximumState = 32*1024*1024;
constexpr size_t MaximumCheckpoints = 4096;
// Includes map linkage/allocator allowance, in addition to QByteArray capacity.
constexpr qsizetype EntryOverhead = sizeof(StatePatch)+sizeof(QByteArray)+sizeof(quint64)+64;
struct PreviewScope {
    LibretroHost& host;
    explicit PreviewScope(LibretroHost& h):host(h) { host.beginRewindPreview(); }
    ~PreviewScope() { host.endRewindPreview(); }
};
bool fail(QString& error,const char* text) {
    error=Localization::text(QString::fromUtf8(text)); return false;
}
}
TasPlayback::TasPlayback(LibretroHost& host,MovieSession& movie,TasInputEditor& input,
                         qsizetype limit,quint64 interval)
    :host_(host),movie_(movie),input_(input),limit_(std::max(qsizetype(0),limit)),
     interval_(std::max(quint64(1),interval)) {}
TasPlayback::~TasPlayback() {
    if(active_) { QString ignored; close(ignored); }
}
bool TasPlayback::open(QString& error) {
    error.clear();
    if(active_ || !input_.valid() || movie_.active() || !host_.loaded())
        return fail(error,"Сначала откройте игру и закончите текущую запись.");
    if(host_.debuggerFramePending())
        return fail(error,"Завершите текущий кадр отладчика перед открытием TAS.");
    if(!movie_.beginEditing(input_,error)) return false;
    initial_=input_.initialState();metadata_=input_.metadata();
    revision_=input_.lastChange().revision;
    target_=calculatedThrough_=0; ++request_; active_=true; seeking_=false; frameValid_=true;
    // Initial recordings start at power-on, before the first rendered frame.
    QImage blank(1,1,QImage::Format_RGB32);blank.fill(Qt::black);
    host_.restoreFramePreview(blank,host_.aspectRatio());
    return true;
}
bool TasPlayback::close(QString& error,bool unload) {
    error.clear();
    if(active_ && !movie_.finish(unload,error))return false;
    active_=seeking_=frameValid_=false;calculatedThrough_=0;initial_.clear();metadata_={};clearCache();++request_;
    return true;
}
void TasPlayback::erase(std::map<quint64,Checkpoint>::iterator it) {
    bytes_-=it->second.state.bytes.capacity()+it->second.timeline.capacity()+EntryOverhead;cache_.erase(it);
}
void TasPlayback::clearCache() { cache_.clear();bytes_=0; }
void TasPlayback::setCacheLimit(qsizetype bytes) {
    limit_=std::max(qsizetype(0),bytes);trimCache(target_);
}
void TasPlayback::trimCache(quint64 focus) {
    // Retain dense nearby checkpoints and geometrically sparser distant ones.
    for(auto it=cache_.begin();it!=cache_.end();) {
        quint64 distance=it->first>focus?it->first-focus:focus-it->first;
        quint64 stride=1;
        for(distance/=interval_;distance>8;distance/=2)stride*=2;
        if((it->first/interval_)%stride) {auto old=it++;erase(old);} else ++it;
    }
    while(!cache_.empty() && (bytes_>limit_ || cache_.size()>MaximumCheckpoints)) {
        auto first=cache_.begin(),last=std::prev(cache_.end());
        const auto distance=[&](quint64 frame){return frame>focus?frame-focus:focus-frame;};
        erase(distance(first->first)>distance(last->first)?first:last);
    }
}
void TasPlayback::captureCheckpoint() {
    const auto frame=movie_.position();
    if(!limit_ || !frame || frame%interval_ || cache_.find(frame)!=cache_.end())return;
    const auto raw=host_.captureMovieState(false);
    if(raw.isEmpty() || raw.size()>MaximumState)return;
    auto state=StatePatch::encode(raw,{});
    const auto cost=state.bytes.capacity()+EntryOverhead;
    if(cost>limit_)return;
    bytes_+=cost;cache_.emplace(frame,Checkpoint{std::move(state),{}});
    trimCache(target_);
}
bool TasPlayback::restoreAtOrBefore(quint64 frame,QString& error) {
    auto it=cache_.upper_bound(frame);
    QByteArray state=initial_;quint64 at=0;
    if(it!=cache_.begin()) {
        --it;state=StatePatch::decode(it->second.state);at=it->first;
        if(state.isEmpty())return fail(error,"Не удалось восстановить кэш TAS.");
    }
    frameValid_=false;
    if(!movie_.restoreEditingState(state,at,error,at!=0))return false;
    frameValid_=at==0;
    if(!at) { QImage blank(1,1,QImage::Format_RGB32);blank.fill(Qt::black);
        host_.restoreFramePreview(blank,host_.aspectRatio()); }
    return true;
}
bool TasPlayback::synchronize(QString& error) {
    if(!active_ || !movie_.editing() || !host_.loaded())
        return fail(error,"Нет активного редактора TAS.");
    const auto change=input_.lastChange();
    if(change.revision==revision_)return true;
    // Replacing a document's origin requires an explicit close/open. Never use
    // cached states from another ROM/configuration after a document import.
    if(!input_.valid() || input_.initialState()!=initial_ || input_.metadata()!=metadata_) {
        seeking_=frameValid_=false;clearCache();
        return fail(error,"Начало записи TAS изменилось. Откройте её заново.");
    }
    const quint64 boundary=change.revision==revision_+1?change.firstFrame:0;
    calculatedThrough_=std::min({calculatedThrough_,boundary,input_.size()});
    for(auto it=cache_.upper_bound(boundary);it!=cache_.end();) {auto old=it++;erase(old);}
    seeking_=false;++request_;revision_=change.revision;
    if(movie_.position()>boundary) {
        if(!restoreAtOrBefore(boundary>2?boundary-2:0,error))return false;
        if(!frameValid_) {
            for(unsigned i=0;i<2;++i) {
                if(!movie_.beforeFrame({},error))return false;
                host_.runRewindPreviewFrame(true,false,i==1,false);movie_.afterFrame();
            }
            frameValid_=true;
        }
    }
    target_=movie_.position();
    return true;
}
bool TasPlayback::seek(quint64 frame,QString& error) {
    error.clear();
    PreviewScope preview(host_);
    if(!synchronize(error))return false;
    if(frame>input_.size())return fail(error,"Некорректный диапазон кадров TAS.");
    ++request_;target_=frame;seeking_=false;trimCache(frame);
    // Restored snapshots do not contain pixels. Start at least two fields back
    // to regenerate the target image, including interlace, without image caches.
    const quint64 lastAnchor=frame>2?frame-2:0;
    auto it=cache_.upper_bound(lastAnchor);
    const quint64 cached=it==cache_.begin()?0:std::prev(it)->first;
    const bool needsPreviousField=frame>1 && frame==movie_.position()+1 && host_.rewindPreviewNeedsPair();
    const bool currentUsable=movie_.position()<=frame && !needsPreviousField &&
        (frameValid_ || movie_.position()<=lastAnchor);
    if(!currentUsable || cached>movie_.position())
        if(!restoreAtOrBefore(lastAnchor,error))return false;
    seeking_=movie_.position()!=target_ || !frameValid_;
    return true;
}
TasPlayback::Result TasPlayback::advance(QString& error,unsigned frameBudget,qint64 timeBudgetMs) {
    error.clear();if(!active_)return Result::Idle;
    PreviewScope preview(host_);
    const auto revision=revision_;
    if(!synchronize(error))return Result::Failed;
    if(revision!=revision_)return Result::Cancelled;
    if(!seeking_)return Result::Idle;
    if(!frameBudget || timeBudgetMs<=0)return Result::Working;
    QElapsedTimer timer;timer.start();unsigned executed=0;
    // Always return after a fully rendered chunk (two final fields). This makes
    // cancel responsive without retaining a raw recovery snapshot every frame.
    while(movie_.position()<target_ && executed<frameBudget) {
        const quint64 remaining=target_-movie_.position();
        const qint64 chunkStart=timer.nsecsElapsed();
        const double timeLeft=std::max(0.0,double(timeBudgetMs)-chunkStart/1e6);
        const unsigned estimated=millisecondsPerFrame_>0
            ? unsigned(std::clamp(timeLeft/millisecondsPerFrame_,1.0,8.0)) : 2;
        unsigned count=unsigned(std::min({remaining,quint64(frameBudget-executed),quint64(estimated)}));
        // Each preview scope needs two newly rendered fields for weave. Avoid
        // leaving a lone final field for the next slice, even with budget=1.
        if(host_.rewindPreviewNeedsPair() && remaining>=2) {
            count=std::max(2u,count);
            if(remaining-count==1 && count>2)--count;
            else if(remaining==3 && count==2)count=3;
        } else if(!frameValid_ && remaining>=2 && count<2)count=2;
        for(unsigned i=0;i<count;++i) {
            if(!movie_.beforeFrame({},error)) {seeking_=false;return Result::Failed;}
            const bool render=i+2>=count;
            host_.runRewindPreviewFrame(render,false,i+1==count,false);
            movie_.afterFrame();++executed;
            calculatedThrough_=std::max(calculatedThrough_,movie_.position());
            captureCheckpoint();
        }
        frameValid_=true;
        const double measured=(timer.nsecsElapsed()-chunkStart)/1e6/count;
        millisecondsPerFrame_=std::max(measured,millisecondsPerFrame_*0.75);
        if(timer.elapsed()>=timeBudgetMs)break;
    }
    if(movie_.position()==target_) {seeking_=false;return Result::Complete;}
    return Result::Working;
}
bool TasPlayback::cancel(QString& error) {
    error.clear();PreviewScope preview(host_);
    if(!synchronize(error))return false;
    if(!frameValid_ && seeking_) {
        target_=std::min(input_.size(),movie_.position()+2);
        if(advance(error,2,1)==Result::Failed)return false;
    }
    ++request_;seeking_=false;target_=movie_.position();return true;
}
void TasPlayback::observeFrame() {
    if(!active_ || seeking_ || input_.lastChange().revision!=revision_)return;
    frameValid_=true;target_=movie_.position();
    calculatedThrough_=std::max(calculatedThrough_,movie_.position());captureCheckpoint();
}
bool TasPlayback::wantsTimeline() const {
    return active_ && !seeking_ && movie_.position()%interval_==0 && cache_.find(movie_.position())!=cache_.end();
}
void TasPlayback::rememberTimeline(const QByteArray& data) {
    if(!wantsTimeline())return;
    auto& checkpoint=cache_.find(movie_.position())->second;
    bytes_-=checkpoint.timeline.capacity();checkpoint.timeline=data;bytes_+=checkpoint.timeline.capacity();trimCache(target_);
}
QByteArray TasPlayback::timelineAtCursor() const {
    if(!active_ || seeking_ || input_.lastChange().revision!=revision_)return {};
    const auto at=cache_.find(movie_.position());return at==cache_.end()?QByteArray():at->second.timeline;
}
TasPlayback::Status TasPlayback::status() const {
    const bool current=active_ && input_.lastChange().revision==revision_;
    return {active_,current && seeking_,current && frameValid_,movie_.position(),target_,
            revision_,request_,bytes_,cache_.size(),current?calculatedThrough_:0};
}
