#pragma once
#include <QPointF>
#include <algorithm>
#include <cmath>

struct MenuGesture {
    enum Direction { Pending, Vertical, Horizontal };
    QPointF origin, previous;
    Direction direction=Pending;
    int scrollSign=0;
    qreal velocity=0;
    void start(QPointF p) { origin=previous=p; direction=Pending; scrollSign=0; velocity=0; }
    void move(QPointF p) {
        const auto d=p-origin;
        if (direction==Pending && std::max(std::abs(d.x()),std::abs(d.y()))>=10)
            direction=std::abs(d.x())>std::abs(d.y())?Horizontal:Vertical;
    }
    // Keep the last accepted coordinate as the turning point. A small lift-off
    // wobble must not launch a new fling, especially after hitting a boundary.
    int scrollDelta(QPointF p, bool released) {
        if (direction==Pending) return 0;
        const int delta=direction==Horizontal ? qRound(previous.x())-qRound(p.x())
                                              : qRound(previous.y())-qRound(p.y());
        if (!delta) return 0;
        const int sign=delta>0 ? 1 : -1;
        if (scrollSign && sign!=scrollSign) {
            if (released || std::abs(delta)<10) return 0;
            velocity=0;
        }
        scrollSign=sign;
        previous=p;
        return delta;
    }
    void sample(int pixels, int ms, bool moved) {
        if (!moved) { velocity=0; return; }
        // Events can arrive in a batch. Do not turn a single pixel into a
        // full-speed fling or carry momentum across a pause in the drag.
        if (ms>=70) velocity=0;
        const qreal speed=std::clamp(pixels/double(std::max(5,ms)),-3.,3.);
        velocity=velocity==0 ? speed : .6*velocity+.4*speed;
    }
    bool back(QPointF end) const {
        const auto d=end-origin;
        return direction==Horizontal && d.x()>=56 && d.x()>std::abs(d.y())*1.35;
    }
};
