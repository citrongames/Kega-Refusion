#include "LibretroHost.h"
#include "LibretroHostApi.h"
#include "DebugTraceBuffer.h"
#include "i18n/Localization.h"
#include <algorithm>
#include <array>

namespace {
QString tr(const char* text) { return Localization::text(QString::fromUtf8(text)); }
}

struct LibretroHost::TraceExecution {
    struct Endpoint { TraceExecution* trace; unsigned instance; };
    LibretroHost& host;
    DebugTraceBuffer buffer;
    DebugTraceConfig config;
    std::array<Endpoint,2> endpoints{{{this,0},{this,1}}};
    quint64 sequence=0, frame=0;
    quint32 epoch=0;
    bool bound=false, needsBind=false;
    struct ExceptionHistory {
        struct Ring {
            std::array<DebugTraceRecord,128> records{};
            unsigned next=0, count=0;
        };
        std::array<kr_trace_recent,4> recent{}; // main/sub 68000 on each console
        Ring frozen;
        bool armed=false, notify=false, valid=false;
        quint64 id=0, faultSequence=0;
        quint32 cpu=0, vector=0, address=0, handler=0;
    };
    std::unique_ptr<ExceptionHistory> exceptions;
    QString game, capturedPath, failure;
    QByteArray capturedHash;
    bool capturedLink=false;
    quint64 captureId=0;
    QVector<kr_debug_target> capturedTargets;
    mutable QVector<DebugTraceRow> decodedRows;
    mutable quint64 decodedSequence=~quint64(0), decodedTotal=~quint64(0), decodedException=0;
    explicit TraceExecution(LibretroHost& owner):host(owner) {}
    LibretroHost* console(unsigned side) const { return side?host.linkPeer_.get():&host; }
    static void capture(void* opaque,const kr_trace_record* native) {
        auto& endpoint=*static_cast<Endpoint*>(opaque);
        auto& t=*endpoint.trace;
        // Reconstructed rewind pictures are not executed game history.
        if (!native || t.host.rewindPreview_) return;
        if (!t.buffer.active()) return;
        if (native->kind==KR_TRACE_EXEC && (!(t.config.filters&KR_TRACE_INSTRUCTION) ||
            (t.config.cpu && t.config.cpu!=((endpoint.instance<<8)|native->cpu)))) return;
        DebugTraceRecord record;
        record.sequence=++t.sequence;record.frame=t.frame;
        record.instance=endpoint.instance;record.epoch=t.epoch;record.native=*native;
        t.buffer.append(record);
    }
    void detach() {
        for(unsigned side=0;side<endpoints.size();++side) {
            auto* core=console(side);
            if(core && core->api_->trace_bind) {
                Activation active(core);
                core->api_->trace_bind(KR_TRACE_VERSION,0,0,nullptr,nullptr);
                if (core->api_->trace_recent)
                    for (unsigned cpu:{KR_DEBUG_M68K,KR_DEBUG_SUB68K})
                        core->api_->trace_recent(KR_TRACE_VERSION,cpu,nullptr,0);
            }
        }
        bound=false;
    }
    bool bind() {
        detach();
        if (!buffer.active() && !host.traceExceptionsEnabled()) {needsBind=false;return true;}
        bool any=false, selected=!config.cpu;
        for(unsigned side=0;side<endpoints.size();++side) {
            auto* core=console(side);
            if(!core || !core->loaded_ || !core->api_->trace_bind || !core->api_->trace_capabilities) continue;
            Activation active(core);
            std::array<kr_debug_target,KR_DEBUG_MAX_CPUS> targets{};
            unsigned available=0;
            if(core->api_->debug_targets) {
                const auto count=std::min(targets.size(),
                    core->api_->debug_targets(KR_DEBUG_VERSION,targets.data(),targets.size()));
                for(size_t i=0;i<count;++i)available|=targets[i].cpu;
            }
            unsigned cpuMask=buffer.active() ?
                (config.cpu ? (config.cpu>>8==side?config.cpu&available:0u) : available) : 0u;
            if (host.traceExceptionsEnabled() && core->api_->trace_recent)
                for (unsigned cpu:{KR_DEBUG_M68K,KR_DEBUG_SUB68K})
                    if (available&cpu) {
                        auto& ring=exceptions->recent[side*2+(cpu==KR_DEBUG_SUB68K)];
                        if (!core->api_->trace_recent(KR_TRACE_VERSION,cpu,&ring,sizeof(ring))) {
                            detach();return false;
                        }
                        any=selected=true;
                    }
            if(cpuMask)selected=true;
            unsigned filters=buffer.active()?config.filters&core->api_->trace_capabilities():0;
            if(!cpuMask)filters&=~KR_TRACE_INSTRUCTION;
            if(!filters)continue;
            if(!core->api_->trace_bind(KR_TRACE_VERSION,cpuMask,filters,capture,&endpoints[side])) {
                detach();buffer.stop();needsBind=false;return false;
            }
            any=true;
        }
        bound=any;needsBind=false;
        if(!any || !selected) {detach();buffer.stop();return false;}
        return true;
    }
};

void LibretroHost::TraceExecutionDeleter::operator()(TraceExecution* p) const { delete p; }

bool LibretroHost::traceActive() const { return tracer_ && tracer_->buffer.active(); }
void LibretroHost::traceStop() {
    if(!tracer_)return;
    tracer_->detach();
    tracer_->needsBind=false;
    tracer_->buffer.stop();
    if (traceExceptionsEnabled()) tracer_->bind();
}
void LibretroHost::traceDisconnectPeer() {
    if(!tracer_ || !linkPeer_ || !linkPeer_->api_->trace_bind)return;
    Activation active(linkPeer_.get());
    linkPeer_->api_->trace_bind(KR_TRACE_VERSION,0,0,nullptr,nullptr);
    if (linkPeer_->api_->trace_recent)
        for (unsigned cpu:{KR_DEBUG_M68K,KR_DEBUG_SUB68K})
            linkPeer_->api_->trace_recent(KR_TRACE_VERSION,cpu,nullptr,0);
    tracer_->needsBind=true;
}
void LibretroHost::traceBeforeFrame() {
    auto& t=*tracer_;
    if (rewindPreview_) {
        if (t.bound) t.detach();
        t.needsBind=true;
        return;
    }
    if(!t.buffer.active() && !traceExceptionsEnabled()) {
        if(t.bound)t.detach();
        return;
    }
    if(t.needsBind && !t.bind()) {
        t.failure=tr("Трассировка остановлена: выбранное устройство больше недоступно.");
        return;
    }
    t.frame=runClock_.frames+1;
    if (traceExceptionsEnabled())
        for (auto& ring:t.exceptions->recent) ring.frame=t.frame;
}
void LibretroHost::traceBoundary(unsigned reason) {
    if (!tracer_ || rewindPreview_) return;
    if (tracer_->exceptions) {
        for (auto& ring:tracer_->exceptions->recent) ring.next=ring.count=0;
        if (tracer_->exceptions->armed) tracer_->needsBind=true;
    }
    if(!traceActive())return;
    auto& t=*tracer_;
    DebugTraceRecord record{};
    record.sequence=++t.sequence;
    record.frame=runClock_.frames+(debuggerFramePending()?1:0);
    record.epoch=++t.epoch;
    record.native.kind=KR_TRACE_DISCONTINUITY;
    record.native.value=reason;
    t.buffer.append(record);
    t.needsBind=true;
}
bool LibretroHost::traceCommand(const DebugTraceCommand& command,QString& error) {
    error.clear();
    if(command.kind==DebugTraceCommand::Refresh)return true;
    if(command.kind==DebugTraceCommand::Stop) {traceStop();return true;}
    if(!tracer_)tracer_.reset(new TraceExecution(*this));
    auto& t=*tracer_;
    if(command.kind==DebugTraceCommand::Exceptions) {
        if (!command.exceptionsEnabled) {
            traceDisableExceptions();
            return true;
        }
        const auto snapshot=traceSnapshot();
        if (!snapshot.exceptionsAvailable) {
            error=tr("Остановка при исключении 68000 недоступна для текущего ядра.");return false;
        }
        if (!t.exceptions) t.exceptions=std::make_unique<TraceExecution::ExceptionHistory>();
        t.exceptions->armed=true;
        t.exceptions->valid=false;t.exceptions->notify=false;
        t.decodedSequence=~quint64(0);
        for (auto& ring:t.exceptions->recent) {
            ring.next=ring.count=0;
            ring.frame=runClock_.frames+(debuggerFramePending()?1:0);
        }
        t.capturedTargets=snapshot.targets;
        t.capturedPath=gamePath_;t.capturedHash=romHash_;t.capturedLink=bool(linkPeer_);
        t.game=gameKey_;
        if (!debuggerAttach(error) || !t.bind()) {
            traceDisableExceptions();
            if (error.isEmpty()) error=tr("Ядро не смогло включить трассировку.");
            return false;
        }
        return true;
    }
    if(command.kind==DebugTraceCommand::Clear) {
        if (t.exceptions) {
            t.exceptions->valid=false;t.exceptions->notify=false;
            for (auto& ring:t.exceptions->recent) ring.next=ring.count=0;
        }
        t.decodedSequence=~quint64(0);
        if(!t.buffer.clear(error))return false;
        return true;
    }
    if(command.kind==DebugTraceCommand::Export)return t.buffer.exportRecent(command.path,error);
    if(command.kind!=DebugTraceCommand::Start)return false;
    const auto snapshot=traceSnapshot();
    if(!snapshot.available) {
        error=tr("Трассировка недоступна для текущего ядра или игры.");return false;
    }
    if(command.config.cpu && std::none_of(snapshot.targets.cbegin(),snapshot.targets.cend(),
        [&](const auto& target){return target.cpu==command.config.cpu;})) {
        error=tr("Выбранный процессор недоступен.");return false;
    }
    auto config=command.config;
    config.filters&=snapshot.filters;
    if(!config.filters) {error=tr("Выберите события для трассировки.");return false;}
    if(t.buffer.writing()) {
        error=tr("Дождитесь окончания записи файла трассы.");return false;
    }
    if(config.memoryMiB<1 || config.memoryMiB>64) {
        error=tr("Выберите размер истории от 1 до 64 МиБ.");return false;
    }
    traceStop();
    if (t.exceptions) {
        t.exceptions->valid=false;
        for (auto& ring:t.exceptions->recent) ring.next=ring.count=0;
    }
    if(!t.buffer.start(config,gameKey_,error))return false;
    t.game=gameKey_;t.sequence=0;t.epoch=0;t.failure.clear();
    t.capturedTargets=snapshot.targets;
    t.capturedPath=gamePath_;t.capturedHash=romHash_;t.capturedLink=bool(linkPeer_);
    ++t.captureId;t.decodedRows.clear();
    t.decodedSequence=t.decodedTotal=~quint64(0);
    t.frame=runClock_.frames+(debuggerFramePending()?1:0);
    t.config=config;
    if(!t.bind()) {t.buffer.stop();error=tr("Ядро не смогло включить трассировку.");return false;}
    return true;
}
DebugTraceSnapshot LibretroHost::traceSnapshot() const {
    DebugTraceSnapshot out;
    for(unsigned side=0;side<2;++side) {
        auto* core=side?linkPeer_.get():this;
        if(!core || !core->loaded_ || !core->api_->trace_bind ||
           !core->api_->trace_capabilities || !core->api_->debug_targets)continue;
        Activation active(const_cast<LibretroHost*>(core));
        out.filters|=core->api_->trace_capabilities();
        std::array<kr_debug_target,KR_DEBUG_MAX_CPUS> targets{};
        const auto count=std::min(targets.size(),
            core->api_->debug_targets(KR_DEBUG_VERSION,targets.data(),targets.size()));
        for(size_t i=0;i<count;++i) {
            auto target=targets[i];
            if(!target.cpu || target.cpu>=64 || (target.cpu&(target.cpu-1)))continue;
            target.cpu|=side<<8;target.name[sizeof(target.name)-1]=0;
            out.targets.push_back(target);
            if ((target.capabilities & KR_DEBUG_CAP_EXCEPTION) && core->api_->trace_recent) out.exceptionsAvailable=true;
        }
    }
    out.available=!out.targets.isEmpty() && out.filters;
    if(!tracer_)return out;
    const auto& t=*tracer_;
    out.active=t.buffer.active();out.writing=t.buffer.writing();
    out.exceptionsEnabled=traceExceptionsEnabled();
    if (t.exceptions && t.exceptions->valid) {
        const auto& e=*t.exceptions;
        out.exceptionId=e.id;out.faultSequence=e.faultSequence;
        out.exceptionCpu=e.cpu;out.exceptionVector=e.vector;
        out.faultAddress=e.address;out.handlerAddress=e.handler;
    }
    out.captureId=t.captureId;out.recordTargets=t.capturedTargets;
    out.canNavigate=loaded_ && t.capturedPath==gamePath_ && t.capturedHash==romHash_ &&
                    t.capturedLink==bool(linkPeer_);
    out.total=t.buffer.total();out.overwritten=t.buffer.overwritten();
    out.capacity=t.buffer.capacity();out.epoch=t.epoch;
    out.status=t.buffer.status();
    if(out.status.isEmpty())out.status=t.failure;
    out.filePath=t.buffer.filePath();out.game=t.game;
    if (!out.exceptionId && t.decodedSequence==t.sequence && t.decodedTotal==t.buffer.total()) {
        out.rows=t.decodedRows;
        return out;
    }
    if (out.exceptionId && t.decodedException==out.exceptionId) {
        out.rows=t.decodedRows;out.total=out.rows.size();out.capacity=128;out.overwritten=0;
        return out;
    }
    auto records=t.buffer.latest(256);
    if (out.exceptionId) {
        const auto& ring=t.exceptions->frozen;
        records.clear();records.reserve(ring.count);
        for (unsigned i=0;i<ring.count;++i)
            records.push_back(ring.records[(ring.next+ring.records.size()-ring.count+i)%ring.records.size()]);
        out.total=ring.count;out.capacity=128;out.overwritten=0;
    }
    out.rows.reserve(records.size());
    // The decoder consumes the captured bytes, never the current mutable ROM
    // bank. It shares native disassembler scratch state with the debugger, so
    // run here on the same worker, not in the asynchronous file writer.
    for(const auto& record:records) {
        DebugTraceRow row;row.record=record;
        if(record.native.kind==KR_TRACE_EXEC && api_->trace_decode) {
            kr_debug_instruction instruction{};
            Activation active(const_cast<LibretroHost*>(this));
            if(api_->trace_decode(record.native.cpu,record.native.address,record.native.bytes,
                std::min<unsigned>(record.native.valid_bytes,16),&instruction,sizeof(instruction))) {
                instruction.text[sizeof(instruction.text)-1]=0;
                row.instruction=QString::fromLatin1(instruction.text);
                row.instructionBytes=instruction.length;
            }
        }
        out.rows.push_back(std::move(row));
    }
    t.decodedException=out.exceptionId;
    t.decodedRows=out.rows;
    t.decodedSequence=t.sequence;t.decodedTotal=t.buffer.total();
    return out;
}

bool LibretroHost::traceExceptionsEnabled() const {
    return tracer_ && tracer_->exceptions && tracer_->exceptions->armed;
}
void LibretroHost::traceDisableExceptions() {
    if (!traceExceptionsEnabled()) return;
    tracer_->exceptions->armed=false;
    for (auto& ring:tracer_->exceptions->recent) ring.next=ring.count=0;
    tracer_->bind();
    if (debugger_) { QString ignored; debuggerAttach(ignored); }
}
bool LibretroHost::takeExceptionNotification() {
    if (!tracer_ || !tracer_->exceptions || !tracer_->exceptions->notify) return false;
    tracer_->exceptions->notify=false;return true;
}
void LibretroHost::traceException(unsigned side,unsigned cpu,quint32 address,quint32 handler,unsigned vector) {
    if (!traceExceptionsEnabled() || side>1 ||
        (cpu!=KR_DEBUG_M68K && cpu!=KR_DEBUG_SUB68K)) return;
    auto& t=*tracer_;auto& e=*t.exceptions;
    const auto& recent=e.recent[side*2+(cpu==KR_DEBUG_SUB68K)];
    e.frozen.next=recent.next;e.frozen.count=recent.count;
    for (unsigned i=0;i<recent.count;++i) {
        const auto index=(recent.next+KR_TRACE_RECENT_CAPACITY-recent.count+i)%KR_TRACE_RECENT_CAPACITY;
        auto& record=e.frozen.records[index];
        record.sequence=++t.sequence;record.frame=recent.records[index].frame;
        record.epoch=t.epoch;record.instance=side;record.native=recent.records[index].native;
    }
    e.cpu=(side<<8)|cpu;e.vector=vector;e.address=address;e.handler=handler;
    e.faultSequence=0;
    if (e.frozen.count) {
        const auto& last=e.frozen.records[(e.frozen.next+127)%128];
        if (last.native.address==address) e.faultSequence=last.sequence;
    }
    e.valid=e.notify=true;++e.id;
}
