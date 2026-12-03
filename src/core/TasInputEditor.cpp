#include "TasInputEditor.h"
#include "i18n/Localization.h"
#include <algorithm>
#include <deque>
#include <utility>
#include <atomic>
#include <unordered_set>
#include <unordered_map>
#include <QDataStream>
#include <QFile>
#include <QSaveFile>
#include <QJsonDocument>
#include <QCryptographicHash>

namespace {
constexpr size_t BlockRuns = 128;
constexpr qsizetype AllocationOverhead = 32; // conservative shared allocation accounting
struct Accounting { std::atomic<qsizetype> bytes{0}; };
using Span = TasInputEditor::Span;
struct Block {
    explicit Block(std::shared_ptr<Accounting> a) : account(std::move(a)) {
        account->bytes += sizeof(Block)+AllocationOverhead;
    }
    ~Block() { account->bytes -= sizeof(Block)+AllocationOverhead; }
    std::shared_ptr<Accounting> account;
    std::array<Span,BlockRuns> spans{};
    size_t count = 0;
    quint64 frames = 0;
};
struct Reference { std::shared_ptr<const Block> block; quint64 end = 0; };
struct Snapshot {
    explicit Snapshot(std::shared_ptr<Accounting> a) : account(std::move(a)) {}
    ~Snapshot() { account->bytes -= charged; }
    void seal() {
        for (auto& ref : blocks) {
            frames += ref.block->frames;
            runs += ref.block->count;
            ref.end = frames;
        }
        charged = sizeof(Snapshot)+AllocationOverhead+qsizetype(blocks.capacity()*sizeof(Reference))+qsizetype(markers.capacity()*sizeof(TasInputEditor::Marker));
        for(const auto& marker:markers)charged+=marker.name.capacity()*sizeof(QChar);
        account->bytes += charged;
    }
    std::shared_ptr<Accounting> account;
    std::vector<Reference> blocks;
    quint64 frames = 0;
    size_t runs = 0;
    qsizetype charged = 0;
    std::vector<TasInputEditor::Marker> markers;
};
using State = std::shared_ptr<const Snapshot>;
struct Builder {
    explicit Builder(std::shared_ptr<Accounting> a) : account(std::move(a)) {}
    std::shared_ptr<Accounting> account;
    std::vector<Reference> blocks;
    std::shared_ptr<Block> pending;
    void flush() {
        if (pending) { blocks.push_back({std::move(pending),0}); pending.reset(); }
    }
    void append(const MovieInput& input, quint64 count) {
        if (!count) return;
        if (pending && pending->count && pending->spans[pending->count-1].input==input) {
            pending->spans[pending->count-1].frames+=count; pending->frames+=count; return;
        }
        if (pending && pending->count==BlockRuns) flush();
        if (!pending) pending=std::make_shared<Block>(account);
        pending->spans[pending->count++]={input,count}; pending->frames+=count;
    }
    void share(const std::shared_ptr<const Block>& block) {
        // Compact small adjacent boundary blocks; leave full unchanged blocks shared.
        if (!pending && !blocks.empty() && blocks.back().block->count+block->count<=BlockRuns) {
            auto previous=blocks.back().block; blocks.pop_back();
            for (size_t i=0;i<previous->count;++i) append(previous->spans[i].input,previous->spans[i].frames);
        }
        if (pending && pending->count+block->count<=BlockRuns) {
            for (size_t i=0;i<block->count;++i) append(block->spans[i].input,block->spans[i].frames);
        } else { flush(); blocks.push_back({block,0}); }
    }
    State finish() {
        flush(); auto state=std::make_shared<Snapshot>(account);
        state->blocks=std::move(blocks); state->seal(); return state;
    }
};
auto locate(const Snapshot& state, quint64 frame) {
    return std::lower_bound(state.blocks.begin(),state.blocks.end(),frame+1,
        [](const Reference& ref,quint64 n){return ref.end<n;});
}
// Two cursors merge run boundaries during shifts without materializing either
// the source interval or its destination as per-frame arrays.
class Cursor {
public:
    Cursor(const Snapshot& state,quint64 frame) : state_(state) { seek(frame); }
    void seek(quint64 frame) {
        block_=size_t(locate(state_,frame)-state_.blocks.begin());run_=0;remaining_=0;
        if(block_==state_.blocks.size())return;
        const auto& ref=state_.blocks[block_];
        quint64 offset=frame-(ref.end-ref.block->frames);
        while(offset>=ref.block->spans[run_].frames)offset-=ref.block->spans[run_++].frames;
        remaining_=ref.block->spans[run_].frames-offset;
    }
    const MovieInput& input() const { return state_.blocks[block_].block->spans[run_].input; }
    quint64 remaining() const { return remaining_; }
    void advance(quint64 n) {
        remaining_-=n;
        if(!remaining_) {
            if(++run_==state_.blocks[block_].block->count){++block_;run_=0;}
            if(block_<state_.blocks.size())remaining_=state_.blocks[block_].block->spans[run_].frames;
        }
    }
private:
    const Snapshot& state_;
    size_t block_=0,run_=0;
    quint64 remaining_=0;
};
template<class Visitor>
void visit(const Snapshot& state, quint64 first, quint64 count, Visitor visitor) {
    const quint64 end=first+count;
    auto it=locate(state,first);
    while (first<end) {
        quint64 at=it->end-it->block->frames;
        for (size_t i=0;i<it->block->count && at<end;++i) {
            const auto& span=it->block->spans[i];
            const quint64 next=at+span.frames;
            if (next>first) visitor(span.input,std::min(next,end)-std::max(at,first));
            at=next;
        }
        first=std::min(end,it->end); ++it;
    }
}
void appendRange(Builder& out,const Snapshot& state,quint64 first,quint64 count) {
    const quint64 end=first+count;
    auto it=locate(state,first);
    while (first<end) {
        const quint64 start=it->end-it->block->frames;
        const quint64 next=std::min(end,it->end);
        if (first==start && next==it->end) out.share(it->block);
        else visit(state,first,next-first,[&](const MovieInput& input,quint64 n){out.append(input,n);});
        first=next; ++it;
    }
}
bool fail(QString& error,const char* text) {
    error=Localization::text(QString::fromUtf8(text)); return false;
}
qsizetype standaloneBytes(const State& state) {
    return state->charged+qsizetype(state->blocks.size())*(sizeof(Block)+AllocationOverhead);
}
bool equalRange(const Snapshot& state,quint64 first,quint64 count,const std::vector<Span>& spans) {
    size_t index=0; quint64 offset=0; bool equal=true;
    visit(state,first,count,[&](const MovieInput& input,quint64 n){
        while(n && equal) {
            if(index==spans.size() || spans[index].input!=input) {equal=false;break;}
            const auto take=std::min(n,spans[index].frames-offset);
            n-=take;offset+=take;
            if(offset==spans[index].frames) {++index;offset=0;}
        }
    });
    return equal && index==spans.size() && offset==0;
}
}

struct TasInputEditor::Frozen {
    struct SavedBranch { quint64 id,frame; QString name; State state; };
    QJsonObject metadata;
    QByteArray initial;
    State state;
    std::vector<SavedBranch> branches;
    quint64 cursor=0;
};

struct TasInputEditor::Impl {
    struct Edit { State before,after; Change change; };
    explicit Impl(qsizetype limit,size_t steps) : memoryLimit(std::max(qsizetype(0),limit)),undoLimit(steps) {}
    std::shared_ptr<Accounting> account=std::make_shared<Accounting>();
    State state;
    using SavedBranch=Frozen::SavedBranch;
    std::vector<SavedBranch> branches;
    quint64 nextBranch=1;
    mutable std::vector<std::weak_ptr<const Frozen>> pins;
    QJsonObject metadata;
    QByteArray initial;
    std::deque<Edit> undo,redo;
    Change change;
    qsizetype memoryLimit;
    size_t undoLimit;
    bool grouping=false,groupHasEdit=false;
    bool range(quint64 first,quint64 count,QString& error) const {
        if(!state || first>state->frames || count>state->frames-first)
            return fail(error,"Некорректный диапазон кадров TAS.");
        return true;
    }
    qsizetype bytes() const { return account->bytes.load()+qsizetype(undo.size()+redo.size())*(sizeof(Edit)+16); }
    bool commit(State candidate,quint64 first,quint64 removed,quint64 inserted,QString& error,bool explicitMarkers=false) {
        if(!explicitMarkers && !state->markers.empty()) {
            auto marked=std::make_shared<Snapshot>(account);marked->blocks=candidate->blocks;marked->markers=state->markers;
            if(removed!=inserted)for(auto& marker:marked->markers) {
                if(marker.frame>=first+removed)marker.frame=marker.frame-removed+inserted;
                else if(marker.frame>=first)marker.frame=first;
            }
            // Deletion can collapse marks onto the same boundary. Keep each label.
            marked->seal();candidate=std::move(marked);
        }
        if(candidate->runs>size_t(MovieTape::maxInputRuns()) || standaloneBytes(candidate)>MovieTape::MaxRunBytes)
            return fail(error,"Достигнут предел памяти ввода TAS.");
        // The newest operation must remain undoable. Count shared blocks only once.
        const State before=grouping && groupHasEdit ? undo.back().before : state;
        qsizetype pair=0;
        if(bytes()+qsizetype(sizeof(Edit)+16)<=memoryLimit)pair=bytes();
        else if(branches.empty() && pins.empty()) {
            pair=standaloneBytes(candidate)+before->charged;
            std::vector<const Block*> shared;shared.reserve(candidate->blocks.size());
            for(const auto& ref:candidate->blocks)shared.push_back(ref.block.get());
            std::sort(shared.begin(),shared.end(),std::less<const Block*>());
            for(const auto& old:before->blocks)
                if(!std::binary_search(shared.begin(),shared.end(),old.block.get(),std::less<const Block*>()))pair+=sizeof(Block)+AllocationOverhead;
        } else {
            std::unordered_set<const Snapshot*> states;std::unordered_set<const Block*> blocks;
            auto count=[&](const State& root) {
                if(!states.insert(root.get()).second)return;
                pair+=root->charged;
                for(const auto& ref:root->blocks)if(blocks.insert(ref.block.get()).second)pair+=sizeof(Block)+AllocationOverhead;
            };
            count(candidate);count(before);for(const auto& branch:branches)count(branch.state);
            for(auto it=pins.begin();it!=pins.end();) {
                if(auto frozen=it->lock()) {
                    count(frozen->state);
                    for(const auto& branch:frozen->branches)count(branch.state);
                    ++it;
                } else it=pins.erase(it);
            }
        }
        if(!undoLimit || pair+qsizetype(sizeof(Edit)+16)>memoryLimit)
            return fail(error,"Недостаточно памяти для правки TAS и её отмены.");
        Change next{change.revision+1,first,removed,inserted};
        redo.clear();
        if(grouping && groupHasEdit) {
            auto& edit=undo.back();const auto begin=std::min(first,edit.change.firstFrame);
            edit.after=candidate;edit.change={next.revision,begin,before->frames-begin,candidate->frames-begin};
        } else {
            undo.push_back({state,candidate,next});
            groupHasEdit=grouping;
        }
        state=std::move(candidate); change=next;
        while(undo.size()>1 && (undo.size()>undoLimit || bytes()>memoryLimit)) undo.pop_front();
        return true;
    }
};
TasInputEditor::TasInputEditor(qsizetype limit,size_t steps) : impl_(std::make_unique<Impl>(limit,steps)) {}
TasInputEditor::~TasInputEditor()=default;
QJsonObject TasInputEditor::metadata() const { return impl_->metadata; }
QByteArray TasInputEditor::initialState() const { return impl_->initial; }
bool TasInputEditor::valid() const { return bool(impl_->state); }
quint64 TasInputEditor::size() const { return valid()?impl_->state->frames:0; }
void TasInputEditor::clear() {
    const auto revision=impl_->change.revision+1;
    impl_=std::make_unique<Impl>(impl_->memoryLimit,impl_->undoLimit);
    impl_->change.revision=revision;
}
bool TasInputEditor::importTape(const MovieTape& tape,QString& error) {
    error.clear();
    if(!tape.isValid()) return fail(error,"Нет записи ввода для редактирования.");
    auto candidate=std::make_unique<Impl>(impl_->memoryLimit,impl_->undoLimit);
    Builder build(candidate->account);
    if(!tape.visitRuns(0,tape.size(),[&](const MovieInput& input,quint64 n){build.append(input,n);return true;}))
        return fail(error,"Не удалось прочитать ввод записи.");
    candidate->state=build.finish();
    if(candidate->bytes()>candidate->memoryLimit || standaloneBytes(candidate->state)>MovieTape::MaxRunBytes)
        return fail(error,"Достигнут предел памяти ввода TAS.");
    candidate->metadata=tape.metadata(); candidate->initial=tape.initialState();
    candidate->change={impl_->change.revision+1,0,size(),tape.size()};
    impl_=std::move(candidate); return true;
}
bool TasInputEditor::exportTape(MovieTape& tape,QString& error) const {
    error.clear();
    if(!valid()) return fail(error,"Нет записи ввода для редактирования.");
    MovieTape candidate;
    if(!candidate.create(impl_->metadata,impl_->initial,error)) return false;
    bool ok=true;
    visit(*impl_->state,0,size(),[&](const MovieInput& input,quint64 n){
        if(ok) ok=candidate.appendRepeated(input,n,error);
    });
    if(!ok)return false;
    tape=std::move(candidate);return true;
}
bool TasInputEditor::inputAt(quint64 frame,MovieInput& input) const {
    if(!valid() || frame>=size())return false;
    visit(*impl_->state,frame,1,[&](const MovieInput& value,quint64){input=value;});return true;
}
bool TasInputEditor::copyRange(quint64 first,quint64 count,std::vector<Span>& spans,QString& error) const {
    error.clear();if(!impl_->range(first,count,error))return false;
    std::vector<Span> candidate;
    visit(*impl_->state,first,count,[&](const MovieInput& input,quint64 n){
        if(!candidate.empty() && candidate.back().input==input)candidate.back().frames+=n;
        else candidate.push_back({input,n});
    });
    spans=std::move(candidate);return true;
}
bool TasInputEditor::splice(quint64 first,quint64 remove,const std::vector<Span>& insert,QString& error) {
    error.clear();if(!impl_->range(first,remove,error))return false;
    if(insert.size()>size_t(MovieTape::maxInputRuns()))return fail(error,"Достигнут предел памяти ввода TAS.");
    quint64 count=0;
    for(const auto& span:insert) {
        if(!span.frames || span.frames>MovieTape::MaxFrames-(size()-remove)-count || !MovieTape::validInput(span.input))
            return fail(error,"Некорректный ввод или длина участка TAS.");
        count+=span.frames;
    }
    if(remove==count && equalRange(*impl_->state,first,remove,insert))return true;
    Builder build(impl_->account);
    appendRange(build,*impl_->state,0,first);
    for(const auto& span:insert)build.append(span.input,span.frames);
    appendRange(build,*impl_->state,first+remove,size()-first-remove);
    return impl_->commit(build.finish(),first,remove,count,error);
}
bool TasInputEditor::setInput(quint64 frame,const MovieInput& input,QString& error) {
    return splice(frame,1,{{input,1}},error);
}
bool TasInputEditor::setButtons(quint64 first,quint64 count,unsigned player,quint16 mask,bool pressed,QString& error) {
    error.clear();
    if(player>=MaxControllerPlayers)return fail(error,"Некорректный игрок TAS.");
    if(!impl_->range(first,count,error))return false;
    if(!count || !mask)return true;
    Builder build(impl_->account);bool changed=false;
    appendRange(build,*impl_->state,0,first);
    visit(*impl_->state,first,count,[&](MovieInput input,quint64 n){
        auto& value=input.buttons[player];const auto previous=value;
        value=pressed?quint16(value|mask):quint16(value&~mask);
        changed|=value!=previous;build.append(input,n);
    });
    if(!changed)return true;
    appendRange(build,*impl_->state,first+count,size()-first-count);
    return impl_->commit(build.finish(),first,count,count,error);
}

qsizetype TasInputEditor::inputBytesUsed() const { return impl_->bytes(); }
qsizetype TasInputEditor::initialBytesUsed() const { return impl_->initial.capacity(); }

bool TasInputEditor::canUndo() const { return !impl_->undo.empty(); }
bool TasInputEditor::canRedo() const { return !impl_->redo.empty(); }
TasInputEditor::Change TasInputEditor::lastChange() const { return impl_->change; }
void TasInputEditor::beginEditGroup() { if(!impl_->grouping){impl_->grouping=true;impl_->groupHasEdit=false;} }
void TasInputEditor::endEditGroup() { impl_->grouping=impl_->groupHasEdit=false; }
bool TasInputEditor::undo() {
    endEditGroup();
    if(!canUndo())return false;
    auto edit=std::move(impl_->undo.back());impl_->undo.pop_back();
    impl_->state=edit.before;
    impl_->change={impl_->change.revision+1,edit.change.firstFrame,edit.change.inserted,edit.change.removed};
    impl_->redo.push_back(std::move(edit));return true;
}
bool TasInputEditor::redo() {
    endEditGroup();
    if(!canRedo())return false;
    auto edit=std::move(impl_->redo.back());impl_->redo.pop_back();
    impl_->state=edit.after;
    impl_->change={impl_->change.revision+1,edit.change.firstFrame,edit.change.removed,edit.change.inserted};
    impl_->undo.push_back(std::move(edit));return true;
}
bool TasInputEditor::shiftButtons(quint64 first,quint64 count,qint64 delta,unsigned player,
                                  quint16 mask,QString& error) {
    error.clear();if(!impl_->range(first,count,error))return false;
    if(player>=MaxControllerPlayers)return fail(error,"Некорректный игрок TAS.");
    if(!count || !delta || !mask)return true;
    // Avoid negating INT64_MIN or wrapping frame positions on malformed requests.
    if((delta<0 && delta < -qint64(first)) || (delta>0 && quint64(delta)>size()-first-count))
        return fail(error,"Сдвиг выходит за пределы записи TAS.");
    const quint64 target=quint64(qint64(first)+delta);
    const quint64 begin=std::min(first,target),end=std::max(first,target)+count;
    Builder build(impl_->account);bool changed=false;
    appendRange(build,*impl_->state,0,begin);
    Cursor original(*impl_->state,begin),source(*impl_->state,first);
    quint64 at=begin;
    while(at<end) {
        quint64 next=end;
        for(const auto boundary:{first,first+count,target,target+count})
            if(boundary>at)next=std::min(next,boundary);
        const bool from=at>=first && at<first+count,to=at>=target && at<target+count;
        if(!from && !to) {
            appendRange(build,*impl_->state,at,next-at);original.seek(next);at=next;continue;
        }
        quint64 n=std::min(next-at,original.remaining());
        MovieInput input=original.input();
        const quint16 previous=input.buttons[player];
        if(from)input.buttons[player]&=quint16(~mask);
        if(to) {
            n=std::min(n,source.remaining());
            input.buttons[player]=quint16((input.buttons[player]&~mask)|(source.input().buttons[player]&mask));
            source.advance(n);
        }
        changed|=input.buttons[player]!=previous;
        build.append(input,n);original.advance(n);at+=n;
    }
    if(!changed)return true;
    appendRange(build,*impl_->state,end,size()-end);
    return impl_->commit(build.finish(),begin,end-begin,end-begin,error);
}


TasInputEditor::FrozenPtr TasInputEditor::freeze(quint64 cursor) const {
    if(!valid())return {};
    auto frozen=std::make_shared<Frozen>();frozen->metadata=impl_->metadata;frozen->initial=impl_->initial;
    frozen->state=impl_->state;frozen->branches=impl_->branches;frozen->cursor=std::min(cursor,size());
    auto& pins=impl_->pins;pins.erase(std::remove_if(pins.begin(),pins.end(),[](const auto& pin){return pin.expired();}),pins.end());
    // Reserve only snapshots held by an in-flight save, not old states that
    // happen to remain alive in undo history after that save has completed.
    pins.push_back(frozen);
    return frozen;
}
void TasInputEditor::swap(TasInputEditor& other){endEditGroup();other.endEditGroup();impl_.swap(other.impl_);}
std::vector<TasInputEditor::Marker> TasInputEditor::markers() const {return valid()?impl_->state->markers:std::vector<Marker>{};}
std::vector<TasInputEditor::Branch> TasInputEditor::branches() const {
    std::vector<Branch> result;result.reserve(impl_->branches.size());
    for(const auto& branch:impl_->branches)result.push_back({branch.id,branch.frame,branch.state->frames,branch.name});
    return result;
}
bool TasInputEditor::setMarker(quint64 frame,const QString& name,QString& error) {
    error.clear();if(!valid() || frame>size() || name.trimmed().isEmpty() || name.size()>128)return fail(error,"Некорректная отметка TAS.");
    auto marked=std::make_shared<Snapshot>(impl_->account);marked->blocks=impl_->state->blocks;marked->markers=impl_->state->markers;
    auto at=std::find_if(marked->markers.begin(),marked->markers.end(),[frame](const Marker& m){return m.frame==frame;});
    if(at!=marked->markers.end())at->name=name.trimmed();
    else {if(marked->markers.size()>=2048)return fail(error,"Достигнут предел отметок TAS.");marked->markers.push_back({frame,name.trimmed()});}
    std::stable_sort(marked->markers.begin(),marked->markers.end(),[](const Marker& a,const Marker& b){return a.frame<b.frame;});
    marked->seal();endEditGroup();return impl_->commit(std::move(marked),size(),0,0,error,true);
}
bool TasInputEditor::removeMarker(quint64 frame,QString& error) {
    error.clear();if(!valid())return false;
    auto marked=std::make_shared<Snapshot>(impl_->account);marked->blocks=impl_->state->blocks;marked->markers=impl_->state->markers;
    marked->markers.erase(std::remove_if(marked->markers.begin(),marked->markers.end(),[frame](const Marker& m){return m.frame==frame;}),marked->markers.end());
    if(marked->markers.size()==impl_->state->markers.size())return true;
    marked->seal();endEditGroup();return impl_->commit(std::move(marked),size(),0,0,error,true);
}
bool TasInputEditor::saveBranch(const QString& name,quint64 frame,QString& error) {
    error.clear();endEditGroup();
    if(!valid() || frame>size() || name.trimmed().isEmpty() || name.size()>128)return fail(error,"Некорректный вариант TAS.");
    if(impl_->branches.size()>=32)return fail(error,"Достигнут предел вариантов TAS (32).");
    impl_->branches.push_back({impl_->nextBranch++,frame,name.trimmed(),impl_->state});return true;
}
bool TasInputEditor::loadBranch(quint64 id,quint64& frame,QString& error) {
    error.clear();endEditGroup();
    for(const auto& branch:impl_->branches)if(branch.id==id) {
        if(!impl_->commit(branch.state,0,size(),branch.state->frames,error,true))return false;
        frame=branch.frame;return true;
    }
    return fail(error,"Вариант TAS не найден.");
}
bool TasInputEditor::removeBranch(quint64 id) {
    auto& branches=impl_->branches;const auto count=branches.size();
    branches.erase(std::remove_if(branches.begin(),branches.end(),[id](const Impl::SavedBranch& b){return b.id==id;}),branches.end());return count!=branches.size();
}
bool TasInputEditor::exportFrozen(const FrozenPtr& frozen,const QString& path,QString& error) {
    if(!frozen)return fail(error,"Нет записи ввода для редактирования.");
    MovieTape tape;if(!tape.create(frozen->metadata,frozen->initial,error))return false;
    bool ok=true;visit(*frozen->state,0,frozen->state->frames,[&](const MovieInput& input,quint64 count){if(ok)ok=tape.appendRepeated(input,count,error);});
    return ok && tape.save(path,error,false,true);
}
namespace {
// Hash as the file is streamed. Project loading never allocates a whole file or
// expands runs into frames; all lengths are checked before allocation.
class ProjectStream final : public QIODevice {
public:
    ProjectStream(QIODevice& file,bool writing):file_(file){open((writing?WriteOnly:ReadOnly)|Unbuffered);}
    QByteArray digest(){return hash_.result();}
    bool isSequential() const override{return true;}
protected:
    qint64 readData(char* data,qint64 size) override {
        const auto n=file_.read(data,size);if(n>0)hash_.addData(QByteArrayView(data,n));return n;
    }
    qint64 writeData(const char* data,qint64 size) override {
        const auto n=file_.write(data,size);if(n>0)hash_.addData(QByteArrayView(data,n));return n;
    }
private:
    QIODevice& file_;QCryptographicHash hash_{QCryptographicHash::Sha256};
};
void writeBytes(QDataStream& out,const QByteArray& bytes){out<<quint32(bytes.size());if(!bytes.isEmpty())out.writeRawData(bytes.constData(),int(bytes.size()));}
bool readBytes(QDataStream& in,QByteArray& bytes,quint32 limit) {
    quint32 size=0;in>>size;if(in.status()!=QDataStream::Ok || size>limit)return false;
    bytes.resize(size);return !size || in.readRawData(bytes.data(),int(size))==int(size);
}
void writeInput(QDataStream& out,const Span& span) {
    out<<span.frames;for(auto b:span.input.buttons)out<<b;for(auto a:span.input.aim)out<<a;
    for(auto b:span.input.pico)out<<quint8(b);
    out<<span.input.commands;
}
bool readInput(QDataStream& in,Span& span) {
    in>>span.frames;for(auto& b:span.input.buttons)in>>b;for(auto& a:span.input.aim)in>>a;
    for(auto& b:span.input.pico)in>>b;
    in>>span.input.commands;
    return in.status()==QDataStream::Ok && span.frames && span.frames<=MovieTape::MaxFrames && MovieTape::validInput(span.input);
}
}
bool TasInputEditor::saveProject(const FrozenPtr& frozen,const QString& path,QString& error) {
    error.clear();if(!frozen || !path.endsWith(".krtas",Qt::CaseInsensitive))return fail(error,"Для проекта нужен файл .krtas.");
    QSaveFile file(path);if(!file.open(QIODevice::WriteOnly))return fail(error,"Не удалось сохранить проект TAS.");
    ProjectStream stream(file,true);QDataStream out(&stream);out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("KRTAS001",8);writeBytes(out,QJsonDocument(frozen->metadata).toJson(QJsonDocument::Compact));writeBytes(out,frozen->initial);
    std::vector<State> roots{frozen->state};for(const auto& branch:frozen->branches)roots.push_back(branch.state);
    std::unordered_map<const Block*,quint32> ids;std::vector<std::shared_ptr<const Block>> blocks;
    for(const auto& root:roots)for(const auto& ref:root->blocks)if(!ids.count(ref.block.get())){ids[ref.block.get()]=quint32(blocks.size());blocks.push_back(ref.block);}
    out<<quint32(blocks.size());
    for(const auto& block:blocks){out<<quint32(block->count);for(size_t i=0;i<block->count;++i)writeInput(out,block->spans[i]);}
    out<<quint32(roots.size());
    for(size_t n=0;n<roots.size();++n) {
        const auto& root=roots[n];out<<(n?frozen->branches[n-1].frame:frozen->cursor);
        writeBytes(out,n?frozen->branches[n-1].name.toUtf8():QByteArray());out<<quint32(root->blocks.size());
        for(const auto& ref:root->blocks)out<<ids.at(ref.block.get());
        out<<quint32(root->markers.size());for(const auto& marker:root->markers){out<<marker.frame;writeBytes(out,marker.name.toUtf8());}
    }
    if(out.status()!=QDataStream::Ok || file.write(stream.digest())!=32 || !file.commit())return fail(error,"Не удалось сохранить проект TAS.");
    return true;
}
bool TasInputEditor::loadProject(const QString& path,quint64& cursor,QString& error) {
    error.clear();QFile file(path);
    auto bad=[&]{return fail(error,"Повреждённый или слишком большой проект TAS.");};
    if(!file.open(QIODevice::ReadOnly) || file.size()<52 || file.size()>160*1024*1024)return bad();
    ProjectStream stream(file,false);QDataStream in(&stream);in.setByteOrder(QDataStream::LittleEndian);
    char magic[8];if(in.readRawData(magic,8)!=8 || QByteArray(magic,8)!="KRTAS001")return bad();
    QByteArray metadata,initial;
    if(!readBytes(in,metadata,MovieTape::MaxMetadataBytes) || !readBytes(in,initial,MovieTape::MaxInitialBytes) || initial.isEmpty())return bad();
    const auto json=QJsonDocument::fromJson(metadata);if(!json.isObject())return bad();
    auto candidate=std::make_unique<Impl>(impl_->memoryLimit,impl_->undoLimit);candidate->metadata=json.object();candidate->initial=initial;
    quint32 count=0;in>>count;
    if(count>quint32(candidate->memoryLimit/(sizeof(Block)+AllocationOverhead)))return bad();
    std::vector<std::shared_ptr<const Block>> blocks;blocks.reserve(count);
    for(quint32 n=0;n<count;++n) {
        auto block=std::make_shared<Block>(candidate->account);quint32 runs=0;in>>runs;
        if(!runs || runs>BlockRuns)return bad();
        block->count=runs;
        for(quint32 i=0;i<runs;++i){auto& span=block->spans[i];if(!readInput(in,span) || span.frames>MovieTape::MaxFrames-block->frames)return bad();block->frames+=span.frames;}
        blocks.push_back(std::move(block));
    }
    quint32 roots=0;in>>roots;if(!roots || roots>33)return bad();quint64 savedCursor=0;
    for(quint32 n=0;n<roots;++n) {
        quint64 position=0;in>>position;QByteArray name;if(!readBytes(in,name,512))return bad();
        quint32 references=0;in>>references;
        if(references>quint32(MovieTape::MaxRunBytes/(sizeof(Block)+AllocationOverhead))+1)return bad();
        auto root=std::make_shared<Snapshot>(candidate->account);root->blocks.reserve(references);
        quint64 frames=0;size_t runs=0;
        for(quint32 i=0;i<references;++i){quint32 id=0;in>>id;if(id>=blocks.size() || blocks[id]->frames>MovieTape::MaxFrames-frames)return bad();frames+=blocks[id]->frames;runs+=blocks[id]->count;root->blocks.push_back({blocks[id],0});}
        if(position>frames || runs>size_t(MovieTape::maxInputRuns()))return bad();
        quint32 marks=0;in>>marks;if(marks>2048)return bad();root->markers.reserve(marks);
        for(quint32 i=0;i<marks;++i){quint64 frame=0;QByteArray label;in>>frame;if(frame>frames || !readBytes(in,label,512))return bad();const auto text=QString::fromUtf8(label);if(text.isEmpty() || text.size()>128 || (!root->markers.empty() && frame<root->markers.back().frame))return bad();root->markers.push_back({frame,text});}
        root->seal();if(standaloneBytes(root)>MovieTape::MaxRunBytes || candidate->bytes()>candidate->memoryLimit)return bad();
        if(!n){candidate->state=std::move(root);savedCursor=position;}
        else {const auto title=QString::fromUtf8(name);if(title.trimmed().isEmpty() || title.size()>128)return bad();candidate->branches.push_back({candidate->nextBranch++,position,title,std::move(root)});}
    }
    // QIODevice read-ahead would include the trailer in the hash; unbuffered mode
    // below keeps stream reads exactly aligned to the requested fields.
    if(in.status()!=QDataStream::Ok || file.pos()!=file.size()-32)return bad();
    const auto digest=stream.digest();if(file.read(32)!=digest)return bad();
    candidate->change={impl_->change.revision+1,0,size(),candidate->state->frames};
    impl_=std::move(candidate);cursor=savedCursor;return true;
}
