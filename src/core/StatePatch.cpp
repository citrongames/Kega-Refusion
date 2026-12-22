#include "StatePatch.h"
#include "StateCompression.h"
#include <QtEndian>
#include <cstring>

namespace {
constexpr qsizetype maxBytes = 64 * 1024 * 1024;
void appendWord(QByteArray& out, quint32 value) {
    const auto word = qToLittleEndian(value);
    out.append(reinterpret_cast<const char*>(&word), 4);
}
void trimPatch(QByteArray& bytes) {
    const qsizetype slack = bytes.capacity() - bytes.size();
    if (slack >= 256 && slack >= bytes.size() / 8) bytes.squeeze();
}
// Read only complete words; memcpy avoids unaligned access and aliasing UB.
qsizetype sameBytes(const char* a, const char* b, qsizetype count) {
    qsizetype i = 0;
    // Most memory is identical between consecutive frames. Skip long
    // spans in bulk before locating the first differing word.
    while (count - i >= 256 && !std::memcmp(a+i, b+i, 256)) i += 256;
    while (i + 8 <= count) {
        quint64 x, y; std::memcpy(&x, a+i, 8); std::memcpy(&y, b+i, 8);
        if (x != y) break;
        i += 8;
    }
    while (i < count && a[i] == b[i]) ++i;
    return i;
}
}
StatePatch StatePatch::encode(const QByteArray& older, const QByteArray& newer) {
    StatePatch result;
    result.restoredSize = older.size();
    if (older.size() == newer.size()) {
        QByteArray changes;
        qsizetype pos = 0;
        while (pos < older.size()) {
            const qsizetype skip = sameBytes(older.constData()+pos, newer.constData()+pos, older.size()-pos);
            pos += skip;
            if (pos == older.size()) break;
            const qsizetype start = pos++;
            // Merge short equal gaps: an extra run header costs eight bytes.
            while (pos < older.size()) {
                if (older.size()-pos >= 8 &&
                    !std::memcmp(older.constData()+pos, newer.constData()+pos, 8)) break;
                ++pos;
            }
            if (changes.size() + 8 + pos-start >= older.size()) {
                result.bytes = qCompress(older, 1);
                trimPatch(result.bytes);
                return result;
            }
            appendWord(changes, quint32(skip)); appendWord(changes, quint32(pos-start));
            changes.append(older.constData()+start, pos-start);
        }
        // Empty change stream is valid; avoid qCompress's empty-input ambiguity.
        result.delta = true;
        result.bytes = changes.isEmpty() ? QByteArray(1, '\0') : QByteArray(1, '\1') + qCompress(changes, 1);
    } else result.bytes = qCompress(older, 1);
    // qCompress may retain far more capacity than its compressed size. The
    // rewind limit counts capacity, so discard that slack before storing a patch.
    trimPatch(result.bytes);
    return result;
}
QByteArray StatePatch::decode(const StatePatch& patch, QByteArray newer) {
    if (patch.restoredSize <= 0 || patch.restoredSize > maxBytes || patch.bytes.isEmpty()) return {};
    if (patch.delta && (patch.restoredSize != newer.size())) return {};
    if (patch.delta && patch.bytes == QByteArray(1, '\0')) return newer;
    const qsizetype prefix = patch.delta ? 1 : 0;
    if (patch.bytes.size() < prefix+4 || (patch.delta && patch.bytes[0] != '\1')) return {};
    const auto rawSize = qFromBigEndian<quint32>(patch.bytes.constData()+prefix);
    if (!rawSize || rawSize > patch.restoredSize || (!patch.delta && rawSize != patch.restoredSize)) return {};
    const auto raw = StateCompression::unpack(QByteArrayView(patch.bytes.constData()+prefix, patch.bytes.size()-prefix), patch.restoredSize);
    if (raw.size() != rawSize) return {};
    if (!patch.delta) return raw;
    qsizetype cursor = 0, position = 0;
    while (cursor < raw.size()) {
        if (raw.size()-cursor < 8) return {};
        const quint32 skip = qFromLittleEndian<quint32>(raw.constData()+cursor);
        const quint32 count = qFromLittleEndian<quint32>(raw.constData()+cursor+4);
        cursor += 8;
        if (!count || quint64(position)+skip+count > quint64(newer.size()) || count > quint64(raw.size()-cursor)) return {};
        position += skip;
        std::memcpy(newer.data()+position, raw.constData()+cursor, count);
        position += count; cursor += count;
    }
    return newer;
}
