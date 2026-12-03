#pragma once
#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QTableWidgetItem>
#include <algorithm>

// UI symbols are geometry, never font glyphs. Paint in logical coordinates so
// the existing widget painter handles monitor DPI without bitmap caches.
namespace UiSymbol {
enum Shape { None, Play, Dot, Ring, Check, Minus, Plus, Up, Down, Left, Right, Bookmark };
constexpr int Role = Qt::UserRole + 73;
inline void draw(QPainter* painter, QRectF rect, Shape shape, QColor color) {
    if(shape==None)return;
    painter->save();painter->setRenderHint(QPainter::Antialiasing);
    const qreal size=std::min(rect.width(),rect.height());
    painter->translate(rect.center());painter->scale(size/16,size/16);
    painter->setPen(QPen(color,1.8,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));painter->setBrush(Qt::NoBrush);
    switch(shape) {
    case Play:painter->setPen(Qt::NoPen);painter->setBrush(color);painter->drawPolygon(QPolygonF{QPointF(-4,-6),QPointF(6,0),QPointF(-4,6)});break;
    case Dot:case Ring:painter->setBrush(shape==Dot?QBrush(color):QBrush(Qt::NoBrush));painter->drawEllipse(QPointF(0,0),4,4);break;
    case Check:painter->drawPolyline(QPolygonF{QPointF(-5,0),QPointF(-1,4),QPointF(6,-4)});break;
    case Plus:painter->drawLine(QPointF(0,-5),QPointF(0,5));[[fallthrough]];
    case Minus:painter->drawLine(QPointF(-5,0),QPointF(5,0));break;
    case Up:case Down:case Left:case Right:
        painter->rotate(shape==Up?-90:shape==Down?90:shape==Left?180:0);
        painter->drawLine(QPointF(-5,0),QPointF(5,0));
        painter->drawPolyline(QPolygonF{QPointF(1,-4),QPointF(5,0),QPointF(1,4)});break;
    case Bookmark:painter->setBrush(color);painter->drawPolygon(QPolygonF{QPointF(-4,-6),QPointF(4,-6),QPointF(4,6),QPointF(0,3),QPointF(-4,6)});break;
    default:break;
    }
    painter->restore();
}
class Engine final : public QIconEngine {
public:
    explicit Engine(Shape shape):shape_(shape){}
    QIconEngine* clone() const override {return new Engine(shape_);}
    void paint(QPainter* painter,const QRect& rect,QIcon::Mode mode,QIcon::State) override {
        const auto palette=QApplication::palette();
        draw(painter,rect,shape_,palette.color(mode==QIcon::Disabled?QPalette::Disabled:QPalette::Active,
            mode==QIcon::Selected?QPalette::HighlightedText:QPalette::WindowText));
    }
    QPixmap pixmap(const QSize& size,QIcon::Mode mode,QIcon::State state) override {
        QPixmap result(size);result.fill(Qt::transparent);QPainter painter(&result);paint(&painter,QRect(QPoint(),size),mode,state);return result;
    }
private:Shape shape_;
};
inline QIcon icon(Shape shape) {return QIcon(new Engine(shape));}
inline void set(QTableWidgetItem* item,Shape shape) {
    if(item->data(Role).toInt()!=int(shape))item->setData(Role,int(shape));
}
inline void setDecoration(QTableWidgetItem* item,Shape shape) {
    if(item->data(Role+1).toInt()!=int(shape)) {
        item->setData(Role+1,int(shape));item->setIcon(shape==None?QIcon():icon(shape));
    }
}
class Delegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index) const override {
        QStyledItemDelegate::paint(painter,option,index);
        const auto shape=Shape(index.data(Role).toInt());if(shape==None)return;
        const int size=std::min(16,option.rect.height()-4);
        QRect rect(0,0,size,size);rect.moveCenter(option.rect.center());
        draw(painter,rect,shape,option.palette.color(option.state.testFlag(QStyle::State_Enabled)?QPalette::Active:QPalette::Disabled,
            option.state.testFlag(QStyle::State_Selected)?QPalette::HighlightedText:QPalette::Text));
    }
};
}
