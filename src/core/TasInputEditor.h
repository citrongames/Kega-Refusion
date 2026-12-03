#pragma once
#include "MovieTape.h"
#include <memory>
#include <vector>

// Emulation-thread-owned editing document. No host/core, GUI, timers or file I/O.
// A row is the input consumed between state N and state N+1, numbered from zero.
// Unmodified blocks are shared by undo snapshots; ordinary MovieSession is unchanged.
class TasInputEditor final {
public:
    struct Span { MovieInput input; quint64 frames = 0; };
    struct Change {
        quint64 revision = 0;
        quint64 firstFrame = 0; // states through this boundary remain valid
        quint64 removed = 0, inserted = 0;
    };
    explicit TasInputEditor(qsizetype memoryLimit = 96*1024*1024, size_t undoLimit = 256);
    ~TasInputEditor();
    TasInputEditor(const TasInputEditor&) = delete;
    TasInputEditor& operator=(const TasInputEditor&) = delete;

    bool importTape(const MovieTape& tape, QString& error);
    bool exportTape(MovieTape& tape, QString& error) const;
    void clear();
    bool valid() const;
    QJsonObject metadata() const;
    QByteArray initialState() const;
    quint64 size() const;
    bool inputAt(quint64 frame, MovieInput& input) const;
    bool copyRange(quint64 first, quint64 count, std::vector<Span>& spans, QString& error) const;
    // Atomic splice; preserve the untouched suffix. Explicit copied event spans
    // replay exactly, whereas button painting never changes reset/Pico events.
    bool splice(quint64 first, quint64 remove, const std::vector<Span>& insert, QString& error);
    // Shift only the selected button columns; overlap uses the original input.
    bool shiftButtons(quint64 first, quint64 count, qint64 delta, unsigned player,
                      quint16 mask, QString& error);
    bool undo();
    bool redo();
    bool canUndo() const;
    bool canRedo() const;
    Change lastChange() const;
    bool setInput(quint64 frame, const MovieInput& input, QString& error);
    bool setButtons(quint64 first, quint64 count, unsigned player, quint16 mask, bool pressed, QString& error);
    // Retained block/index storage, including undo/redo; conservative allowance
    // for shared_ptr allocations. Metadata/initial state are reported separately.
    qsizetype inputBytesUsed() const;
    qsizetype initialBytesUsed() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
