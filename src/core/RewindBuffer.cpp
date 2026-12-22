#include "RewindBuffer.h"
#include "VideoFrameGeometry.h"
#include <QtEndian>
#include <QSemaphore>
#include <thread>
#include <new>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr qsizetype maxBytes = 64 * 1024 * 1024;
constexpr qsizetype maxAuxiliaryBytes = 256 * 1024;
}
qsizetype RewindBuffer::entryBytes(const Entry& e) { return e.state.bytes.capacity()+e.pixels.bytes.capacity()+sizeof(Entry); }
void RewindBuffer::appendInput(const InputDisplayState& input) {
    if (!inputRuns_.empty() && inputRuns_.back().state == input) {
        ++inputRuns_.back().count;
    } else {
        inputRuns_.push_back({input,1});
        bytesUsed_ += sizeof(InputRun);
    }
}
void RewindBuffer::dropOldestInput() {
    if (inputRuns_.empty()) return;
    if (--inputRuns_.front().count == 0) {
        inputRuns_.pop_front();
        bytesUsed_ -= sizeof(InputRun);
    }
}
void RewindBuffer::dropNewestInput() {
    if (inputRuns_.empty()) return;
    if (--inputRuns_.back().count == 0) {
        inputRuns_.pop_back();
        bytesUsed_ -= sizeof(InputRun);
    }
}
size_t RewindBuffer::size() const {
    if (currentState_.isEmpty()) return 0;
    // After eviction, a replay-only oldest entry is a rendering prerequisite,
    // not another frame the user can land on.
    if (!entries_.empty() && entries_.front().controls) return entries_.size();
    return entries_.size() + 1;
}
void RewindBuffer::configure(bool enabled) {
    if (enabled_ == enabled) return;
    clear();
    enabled_ = enabled;
}
void RewindBuffer::setByteLimit(qsizetype byteLimit) {
    byteLimit = std::max<qsizetype>(0,byteLimit);
    if (byteLimit_ == byteLimit) return;
    byteLimit_ = byteLimit;
    trimToBudget();
}
void RewindBuffer::trimToBudget() {
    while (!entries_.empty() && bytesUsed_ > byteLimit_) {
        if (auxiliaryChanges_ && auxiliaryChanges_->front().checkpoint == firstCheckpoint_) {
            bytesUsed_ -= sizeof(AuxiliaryChange) + auxiliaryChanges_->front().patch.bytes.capacity();
            auxiliaryChanges_->pop_front();
            if (auxiliaryChanges_->empty()) auxiliaryChanges_.reset();
        }
        ++firstCheckpoint_;
        bytesUsed_ -= entryBytes(entries_.front());
        entries_.pop_front();
        dropOldestInput();
    }
    if (bytesUsed_ > byteLimit_) clear();
}
void RewindBuffer::clear() {
    entries_.clear(); inputRuns_.clear(); currentState_.clear(); currentPixels_.clear(); currentSize_ = {}; currentNativeSize_ = {};
    currentControls_.reset();
    auxiliaryChanges_.reset();
    currentAuxiliary_.clear();
    firstCheckpoint_ = 0;
    currentTwoFields_ = false;
    bytesUsed_ = 0;
}
bool RewindBuffer::capture(const QByteArray& state, const QImage& frame, double aspect,
                           const InputDisplayState* input, const QByteArray& auxiliary) {
    if (!enabled_) return true;
    if (state.isEmpty() || state.size()>maxBytes || frame.isNull() || frame.sizeInBytes()>maxBytes ||
        !std::isfinite(aspect) || aspect<=0 || quint64(frame.width())*frame.height()*4>maxBytes ||
        auxiliary.size() > maxAuxiliaryBytes) return false;
    const QImage rgb = frame.convertToFormat(QImage::Format_RGB32);
    if (rgb.isNull() || rgb.sizeInBytes()>maxBytes) return false;
    const QByteArray pixels(reinterpret_cast<const char*>(rgb.constBits()),rgb.sizeInBytes());
    return append(state, pixels, rgb.size(), VideoFrameGeometry::nativeSize(frame), aspect, std::nullopt, input,
                  false, auxiliary);
}
bool RewindBuffer::captureForReplay(const QByteArray& state, double aspect, const MovieInput& controls,
                                    const InputDisplayState* input, bool twoFields, const QByteArray& auxiliary) {
    if (!enabled_) return true;
    if (state.isEmpty() || state.size() > maxBytes || !std::isfinite(aspect) || aspect <= 0 ||
        auxiliary.size() > maxAuxiliaryBytes) return false;
    return append(state, {}, {}, {}, aspect, controls, input, twoFields, auxiliary);
}
bool RewindBuffer::append(const QByteArray& state, const QByteArray& pixels, QSize size, QSize nativeSize,
                          double aspect, std::optional<MovieInput> controls, const InputDisplayState* input,
                          bool twoFields, const QByteArray& auxiliary) {
    const bool auxiliaryChanged = currentAuxiliary_ != auxiliary;
    const auto& nextAuxiliary = auxiliaryChanged ? auxiliary : currentAuxiliary_;
    const qsizetype anchorBytes = state.capacity() + pixels.capacity() +
        (nextAuxiliary.isEmpty() ? 0 : nextAuxiliary.capacity());
    if (anchorBytes>byteLimit_) { clear(); return false; }
    const size_t previousCount = currentState_.isEmpty() ? 0 : entries_.size() + 1;
    if (!currentState_.isEmpty()) {
        Entry previous{encode(currentState_,state), {}, currentSize_, currentNativeSize_, currentAspect_, currentControls_, currentTwoFields_};
        if (!currentControls_) previous.pixels = encode(currentPixels_,pixels);
        if (previous.state.bytes.isEmpty() || (!currentControls_ && previous.pixels.bytes.isEmpty())) { clear(); return false; }
        if (auxiliaryChanged) {
            // An empty old value has no payload and needs no compression.
            Patch reverse;
            if (!currentAuxiliary_.isEmpty()) {
                reverse = encode(currentAuxiliary_, auxiliary);
                if (reverse.bytes.isEmpty()) { clear(); return false; }
            }
            if (!auxiliaryChanges_) auxiliaryChanges_.emplace();
            bytesUsed_ += sizeof(AuxiliaryChange) + reverse.bytes.capacity();
            auxiliaryChanges_->push_back({std::move(reverse), firstCheckpoint_ + entries_.size()});
        }
        bytesUsed_ += entryBytes(previous);
        entries_.push_back(std::move(previous));
    }
    bytesUsed_ += anchorBytes - currentState_.capacity() - currentPixels_.capacity() - currentAuxiliary_.capacity();
    if (auxiliaryChanged) currentAuxiliary_ = auxiliary.isEmpty() ? QByteArray{} : auxiliary;
    currentState_ = state; currentPixels_ = pixels; currentSize_ = size; currentNativeSize_ = nativeSize;
    currentAspect_ = aspect; currentControls_ = controls; currentTwoFields_ = twoFields;
    // A history captured before input tracking began has neutral input. Runs
    // keep long holds to one snapshot rather than copying it every frame.
    if (input && inputRuns_.empty() && previousCount) {
        inputRuns_.push_back({{}, previousCount});
        bytesUsed_ += sizeof(InputRun);
    }
    if (input || !inputRuns_.empty()) appendInput(input ? *input : InputDisplayState{});
    trimToBudget();
    return !currentState_.isEmpty();
}
bool RewindBuffer::rewindAuxiliary(size_t checkpoint) {
    if (!auxiliaryChanges_ || auxiliaryChanges_->back().checkpoint != checkpoint) return true;
    const auto& patch = auxiliaryChanges_->back().patch;
    if (!patch.restoredSize) {
        if (!patch.bytes.isEmpty() || patch.delta) return false;
        currentAuxiliary_.clear();
    } else {
        if (patch.restoredSize > maxAuxiliaryBytes) return false;
        currentAuxiliary_ = decode(patch, std::move(currentAuxiliary_));
        if (currentAuxiliary_.isEmpty()) return false;
    }
    bytesUsed_ -= sizeof(AuxiliaryChange) + patch.bytes.capacity();
    auxiliaryChanges_->pop_back();
    if (auxiliaryChanges_->empty()) auxiliaryChanges_.reset();
    return true;
}

bool RewindBuffer::stepBack(QByteArray& state, QImage& frame, double& aspect, int steps,
                            InputDisplayState* input, ReplayFrame* replay, QByteArray* auxiliary) {
    if (input) *input = {};
    if (replay) *replay = {};
    if (auxiliary) auxiliary->clear();
    if (steps < 1 || size() < 2) return false;
    const size_t count = std::min(size_t(steps), size() - 1);
    if (!replay && entries_[entries_.size() - count].controls) return false;
    // Apply the reverse deltas in order. Only the landing frame needs an image
    // and a core restore, even when one display tick spans several checkpoints.
    for (size_t i = 0; i < count; ++i) {
        const auto& target = entries_.back();
        const auto oldBytes = currentState_.capacity() + currentPixels_.capacity() + currentAuxiliary_.capacity();
        currentState_ = decode(target.state,std::move(currentState_));
        currentPixels_ = target.controls ? QByteArray() : decode(target.pixels,std::move(currentPixels_));
        if (!rewindAuxiliary(firstCheckpoint_ + entries_.size() - 1)) { clear(); return false; }
        const auto newBytes = currentState_.capacity() + currentPixels_.capacity() + currentAuxiliary_.capacity();
        if (currentState_.isEmpty() || newBytes > byteLimit_ ||
            (!target.controls && (currentPixels_.isEmpty() ||
             quint64(target.size.width()) * target.size.height() * 4 != quint64(currentPixels_.size())))) {
            clear(); return false;
        }
        bytesUsed_ += newBytes - oldBytes - entryBytes(target);
        currentSize_ = target.size; currentNativeSize_ = target.nativeSize; currentAspect_ = target.aspect;
        currentControls_ = target.controls; currentTwoFields_ = target.twoFields;
        entries_.pop_back();
        dropNewestInput();
    }
    if (currentControls_) {
        // Read the preceding state without moving the cursor a second time.
        replay->previousState = decode(entries_.back().state,currentState_);
        if (replay->previousState.isEmpty()) { clear(); return false; }
        replay->controls = *currentControls_;
        if (currentTwoFields_) {
            // The preceding field has its own inputs. If eviction or the seed
            // removed its predecessor, display the available field on both rows.
            const auto& preceding = entries_.back();
            if (entries_.size() >= 2 && preceding.controls) {
                replay->firstFieldControls = preceding.controls;
                replay->previousState = decode(entries_[entries_.size()-2].state, std::move(replay->previousState));
                if (replay->previousState.isEmpty()) { clear(); return false; }
            } else {
                replay->singleFieldFallback = true;
            }
        }
        frame = {};
    } else {
        QImage image(currentSize_,QImage::Format_RGB32);
        if (image.isNull() || image.sizeInBytes()!=currentPixels_.size()) { clear(); return false; }
        std::memcpy(image.bits(),currentPixels_.constData(),size_t(currentPixels_.size()));
        if (currentNativeSize_ != image.size()) VideoFrameGeometry::setNativeSize(image,currentNativeSize_);
        frame = std::move(image);
    }
    // A size-changing older anchor can be larger than the newer one.
    trimToBudget();
    if (currentState_.isEmpty()) return false;
    state = currentState_; aspect = currentAspect_;
    if (input && !inputRuns_.empty()) *input = inputRuns_.back().state;
    if (auxiliary) *auxiliary = currentAuxiliary_;
    return true;
}

struct RewindRecorder::Worker {
    RewindBuffer& history;
    QSemaphore ready, done;
    QByteArray state, auxiliary;
    MovieInput controls;
    std::optional<InputDisplayState> display;
    double aspect = 0;
    bool twoFields = false, stop = false, success = true;
    bool pending = false; // Accessed only by the emulation thread.
    std::thread thread;

    explicit Worker(RewindBuffer& buffer) : history(buffer), thread([this] {
        for (;;) {
            ready.acquire();
            if (stop) return;
            try {
                success = history.captureForReplay(state, aspect, controls,
                                                   display ? &*display : nullptr, twoFields, auxiliary);
            } catch (const std::bad_alloc&) {
                success = false;
            }
            // A failed job must not expose the preceding frame as the newest
            // checkpoint when a rewind arrives before the next submission.
            if (!success) history.clear();
            state.clear();
            auxiliary.clear();
            done.release();
        }
    }) {}
    void finish() {
        if (!pending) return;
        done.acquire();
        pending = false;
    }
    ~Worker() {
        finish();
        stop = true;
        ready.release();
        thread.join();
    }
};

RewindRecorder::RewindRecorder() = default;
RewindRecorder::~RewindRecorder() = default;

RewindBuffer& RewindRecorder::buffer() {
    if (worker_) worker_->finish();
    return buffer_;
}

bool RewindRecorder::hasHistory() const {
    return (worker_ && worker_->pending) || buffer_.size() != 0;
}

void RewindRecorder::clear() {
    worker_.reset();
    buffer_.clear();
}

bool RewindRecorder::queueReplay(const QByteArray& state, double aspect, const MovieInput& controls,
                                 const InputDisplayState* input, bool twoFields, const QByteArray& auxiliary) {
    if (!worker_) {
        try {
            worker_ = std::make_unique<Worker>(buffer_);
        } catch (const std::system_error&) {
            return buffer_.captureForReplay(state, aspect, controls, input, twoFields, auxiliary);
        }
    }
    auto& w = *worker_;
    w.finish();
    if (!w.success || state.isEmpty()) return false;
    w.state = state;
    w.aspect = aspect;
    w.controls = controls;
    w.display = input ? std::optional<InputDisplayState>(*input) : std::nullopt;
    w.twoFields = twoFields;
    w.auxiliary = auxiliary;
    w.pending = true;
    w.ready.release();
    return true;
}
