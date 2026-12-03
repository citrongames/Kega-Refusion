#pragma once
#include <QByteArray>

// Shared bounded snapshot codec. An empty base produces an independent compressed
// checkpoint; equal-sized bases allow sparse deltas for sequential rewind.
struct StatePatch {
    QByteArray bytes;
    qsizetype restoredSize = 0;
    bool delta = false;
    static StatePatch encode(const QByteArray& older, const QByteArray& newer);
    static QByteArray decode(const StatePatch& patch, QByteArray newer = {});
};
