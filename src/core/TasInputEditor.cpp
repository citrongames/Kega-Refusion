#include "TasInputEditor.h"
#include "i18n/Localization.h"
#include <algorithm>
#include <deque>
#include <utility>

namespace {
constexpr size_t BlockRuns = 128;
constexpr qsizetype AllocationOverhead = 32; // conservative shared allocation accounting
struct Accounting { qsizetype bytes = 0; };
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
        charged = sizeof(Snapshot)+AllocationOverhead+qsizetype(blocks.capacity()*sizeof(Reference));
        account->bytes += charged;
    }
    std::shared_ptr<Accounting> account;
    std::vector<Reference> blocks;
    quint64 frames = 0;
    size_t runs = 0;
    qsizetype charged = 0;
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

struct TasInputEditor::Impl {
    struct Edit { State before,after; Change change; };
    explicit Impl(qsizetype limit,size_t steps) : memoryLimit(std::max(qsizetype(0),limit)),undoLimit(steps) {}
    std::shared_ptr<Accounting> account=std::make_shared<Accounting>();
    State state;
    QJsonObject metadata;
    QByteArray initial;
    std::deque<Edit> undo,redo;
    Change change;
    qsizetype memoryLimit;
    size_t undoLimit;
    bool range(quint64 first,quint64 count,QString& error) const {
        if(!state || first>state->frames || count>state->frames-first)
            return fail(error,"Некорректный диапазон кадров TAS.");
        return true;
    }
    qsizetype bytes() const { return account->bytes+qsizetype(undo.size()+redo.size())*(sizeof(Edit)+16); }
    bool commit(State candidate,quint64 first,quint64 removed,quint64 inserted,QString& error) {
        if(candidate->runs>size_t(MovieTape::maxInputRuns()) || standaloneBytes(candidate)>MovieTape::MaxRunBytes)
            return fail(error,"Достигнут предел памяти ввода TAS.");
        // The newest operation must remain undoable. Count shared blocks only once.
        qsizetype pair=standaloneBytes(candidate)+state->charged;
        std::vector<const Block*> shared;
        shared.reserve(candidate->blocks.size());
        for(const auto& ref:candidate->blocks) shared.push_back(ref.block.get());
        std::sort(shared.begin(),shared.end(),std::less<const Block*>());
        for(const auto& old:state->blocks)
            if(!std::binary_search(shared.begin(),shared.end(),old.block.get(),std::less<const Block*>()))
                pair+=sizeof(Block)+AllocationOverhead;
        if(!undoLimit || pair+qsizetype(sizeof(Edit)+16)>memoryLimit)
            return fail(error,"Недостаточно памяти для правки TAS и её отмены.");
        Change next{change.revision+1,first,removed,inserted};
        redo.clear();
        undo.push_back({state,candidate,next});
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
bool TasInputEditor::undo() {
    if(!canUndo())return false;
    auto edit=std::move(impl_->undo.back());impl_->undo.pop_back();
    impl_->state=edit.before;
    impl_->change={impl_->change.revision+1,edit.change.firstFrame,edit.change.inserted,edit.change.removed};
    impl_->redo.push_back(std::move(edit));return true;
}
bool TasInputEditor::redo() {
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
