#pragma once
#include <QPointF>
#include <cmath>

struct MenuGesture {
    enum Direction { Pending, Vertical, Horizontal };
    QPointF origin, previous;
    Direction direction=Pending;
    void start(QPointF p) { origin=previous=p; direction=Pending; }
    void move(QPointF p) {
        const auto d=p-origin;
        if (direction==Pending && std::max(std::abs(d.x()),std::abs(d.y()))>=10)
            direction=std::abs(d.x())>std::abs(d.y())?Horizontal:Vertical;
    }
    bool back(QPointF end) const {
        const auto d=end-origin;
        return direction==Horizontal && d.x()>=56 && d.x()>std::abs(d.y())*1.35;
    }
};
