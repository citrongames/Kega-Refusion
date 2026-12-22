#pragma once
#include "InputDisplay.h"
#include "MovieTape.h"
#include "StatePatch.h"
#include <optional>
#include <memory>
#include <QByteArray>
#include <QImage>
#include <deque>
#include <utility>

// Worker-owned reverse deltas. The current raw checkpoint anchors the chain.
class RewindBuffer final {
public:
    explicit RewindBuffer(qsizetype byteLimit = 128 * 1024 * 1024) : byteLimit_(byteLimit) {}
    void configure(bool enabled);
    // Keep the newest checkpoints that fit the new budget.
    void setByteLimit(qsizetype byteLimit);
    void clear();
    bool capture(const QByteArray& state, const QImage& frame, double aspect,
                 const InputDisplayState* input = nullptr, const QByteArray& auxiliary = {});
    // The caller can regenerate this picture from the preceding checkpoint and exact frame input.
    struct ReplayFrame {
        QByteArray previousState;
        MovieInput controls;
        std::optional<MovieInput> firstFieldControls;
        bool singleFieldFallback = false;
    };
    bool captureForReplay(const QByteArray& state, double aspect, const MovieInput& controls,
                          const InputDisplayState* input = nullptr, bool twoFields = false, const QByteArray& auxiliary = {});
    bool stepBack(QByteArray& state, QImage& frame, double& aspect, int steps = 1,
                  InputDisplayState* input = nullptr, ReplayFrame* replay = nullptr,
                  QByteArray* auxiliary = nullptr);
    size_t size() const;
    // Counts retained byte-array capacities, raw anchors, live Entry metadata,
    // input-run metadata when snapshots are supplied, and sparse auxiliary changes.
    // Transient encode/decode/image work, Qt control blocks, deque storage and
    // allocator overhead are outside this retained-storage budget.
    qsizetype bytesUsed() const { return bytesUsed_; }
private:
    using Patch = StatePatch;
    struct Entry { Patch state, pixels; QSize size, nativeSize; double aspect; std::optional<MovieInput> controls; bool twoFields; };
    struct InputRun { InputDisplayState state; size_t count; };
    struct AuxiliaryChange { Patch patch; size_t checkpoint; };
    static Patch encode(const QByteArray& older, const QByteArray& newer) { return Patch::encode(older,newer); }
    static QByteArray decode(const Patch& patch, QByteArray newer) { return Patch::decode(patch,std::move(newer)); }
    static qsizetype entryBytes(const Entry& entry);
    bool append(const QByteArray& state, const QByteArray& pixels, QSize size, QSize nativeSize,
                double aspect, std::optional<MovieInput> controls, const InputDisplayState* input,
                bool twoFields, const QByteArray& auxiliary);
    void trimToBudget();
    void appendInput(const InputDisplayState& input);
    void dropOldestInput();
    void dropNewestInput();
    bool rewindAuxiliary(size_t checkpoint);
    std::deque<Entry> entries_;
    std::deque<InputRun> inputRuns_;
    // Only transitions between distinct values need an auxiliary reverse patch.
    // Absolute checkpoint IDs keep the sparse history aligned during front eviction.
    std::optional<std::deque<AuxiliaryChange>> auxiliaryChanges_;
    size_t firstCheckpoint_ = 0;
    QByteArray currentState_, currentPixels_, currentAuxiliary_;
    std::optional<MovieInput> currentControls_;
    QSize currentSize_, currentNativeSize_;
    double currentAspect_ = 4.0 / 3.0;
    bool enabled_ = false;
    bool currentTwoFields_ = false;
    qsizetype byteLimit_, bytesUsed_ = 0;
};

// The session can hand off one immutable checkpoint at a time. All access to
// the chain (including a rewind immediately after capture) joins that job.
class RewindRecorder final {
public:
    RewindRecorder();
    ~RewindRecorder();
    RewindBuffer& buffer();
    bool hasHistory() const;
    void clear();
    bool queueReplay(const QByteArray& state, double aspect, const MovieInput& controls,
                     const InputDisplayState* input, bool twoFields, const QByteArray& auxiliary);
private:
    struct Worker;
    RewindBuffer buffer_;
    std::unique_ptr<Worker> worker_;
};
