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
    struct Marker { quint64 frame=0; QString name; };
    struct Branch { quint64 id=0,frame=0,frames=0; QString name; };
    struct Frozen;
    using FrozenPtr=std::shared_ptr<const Frozen>;
    // Immutable shared blocks for background I/O; no core access.
    FrozenPtr freeze(quint64 cursor=0) const;
    static bool saveProject(const FrozenPtr&,const QString& path,QString& error);
    static bool exportFrozen(const FrozenPtr&,const QString& path,QString& error);
    bool loadProject(const QString& path,quint64& cursor,QString& error);
    void swap(TasInputEditor& other);
    std::vector<Marker> markers() const;
    std::vector<Branch> branches() const;
    bool setMarker(quint64 frame,const QString& name,QString& error);
    bool removeMarker(quint64 frame,QString& error);
    bool saveBranch(const QString& name,quint64 frame,QString& error);
    bool loadBranch(quint64 id,quint64& frame,QString& error);
    bool removeBranch(quint64 id);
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
    void beginEditGroup();
    void endEditGroup();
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
