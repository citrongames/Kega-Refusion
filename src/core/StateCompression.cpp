#include "StateCompression.h"
#include <QtEndian>
#include <limits>
#include <zlib.h>

QByteArray StateCompression::unpack(QByteArrayView packed, qsizetype maximumBytes) {
    if (packed.size() < 5 || maximumBytes <= 0 ||
        quint64(packed.size() - 4) > std::numeric_limits<uLong>::max()) return {};
    const auto length = qFromBigEndian<quint32>(packed.data());
    if (!length || quint64(length) > quint64(maximumBytes)) return {};
    QByteArray result(qsizetype(length), Qt::Uninitialized);
    uLongf actual = length;
    // qUncompress can grow beyond the advertised length before the caller gets
    // to validate the result. A fixed zlib destination enforces the memory bound.
    if (::uncompress(reinterpret_cast<Bytef*>(result.data()), &actual,
            reinterpret_cast<const Bytef*>(packed.data() + 4), uLong(packed.size() - 4)) != Z_OK ||
        actual != length) return {};
    return result;
}
