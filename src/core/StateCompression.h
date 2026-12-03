#pragma once
#include <QByteArray>
#include <QByteArrayView>

namespace StateCompression {
// Decode the existing qCompress format without allowing its size prefix to act
// merely as an allocation hint. Empty/invalid streams return an empty array.
QByteArray unpack(QByteArrayView packed, qsizetype maximumBytes);
}
