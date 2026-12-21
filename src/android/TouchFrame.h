#pragma once
#include <QPointF>
#include <array>

// Android positions are indexed by pointer index, which may change between
// events. Only the ID identifies the same finger throughout the gesture.
struct TouchFrame {
    std::array<float,32*3> points{};
    int count=0, changed=0, action=0;
    enum Action { Down=0, Up=1, Move=2, Cancel=3, PointerDown=5, PointerUp=6 };
    int id(int index) const { return int(points[index*3]); }
    bool pressed(int index) const { return index==changed && (action==Down || action==PointerDown); }
    bool released(int index) const { return index==changed && (action==Up || action==PointerUp); }
    QPointF position(int index,qreal dpr) const { return QPointF(points[index*3+1],points[index*3+2])/dpr; }
    template<class Hit>
    unsigned buttons(qreal dpr, Hit hit) const {
        if (action==Cancel) return 0;
        unsigned mask=0;
        for(int i=0;i<count;i++)
            if (!released(i)) mask |= hit(id(i),position(i,dpr),pressed(i));
        return mask;
    }
};
