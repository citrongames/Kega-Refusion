#pragma once
#include "input/ControllerType.h"
#include <QPointF>
#include <QRectF>
#include <algorithm>
#include <cmath>

namespace TouchPointer {
constexpr int defaultButton(ControllerType device) {
    return isLightgun(device) || device==ControllerType::Mouse ? 1 : -1;
}
constexpr unsigned buttonMask(int button) {
    return button<0 || button>=16 ? 0u : 1u<<button;
}
inline QPointF relativeMotion(QPointF delta,QRectF screen) {
    return {delta.x()*320/screen.width(),delta.y()*224/screen.height()};
}
inline int paddle(double x) {
    return std::clamp(int(std::lround(x*65535.0-32768.0)),-32768,32767);
}
}
