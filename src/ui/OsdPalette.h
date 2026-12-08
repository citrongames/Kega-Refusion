#pragma once
#include <QColor>
// Shared visual identity for game OSD and the gamepad interface.
namespace OsdPalette {
inline QColor accent() { return QColor(126,224,233); }
inline QColor lightAccent() { return QColor(24,111,122); }
inline QColor border() { return QColor(129,142,159); }
inline QColor text() { return QColor(244,249,250); }
inline QColor secondaryText() { return QColor(195,207,219); }
inline QColor panel() { return QColor(17,23,30,245); }
}
