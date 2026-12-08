#pragma once
#include <QEvent>
#include <QPainter>
#include <QVariantAnimation>
#include <QWidget>
#include <algorithm>

// One selected caption per surface. No animation for fitting, hidden or
// unselected text; only the clipped caption rectangle is invalidated.
class GamepadTextScroll final : public QObject {
public:
    explicit GamepadTextScroll(QWidget& owner) : QObject(&owner), owner_(owner) {
        animation_.setParent(this);
        animation_.setObjectName(QStringLiteral("gamepadTextScroll"));
        animation_.setLoopCount(-1);
        connect(&animation_, &QVariantAnimation::valueChanged, &owner_, [this] {
            if (owner_.isVisible()) owner_.update(rect_);
            else reset();
        });
        owner_.installEventFilter(this);
    }
    void resetIfDifferent(quintptr key) { if (key_ != key) reset(); }
    void beginPaint() { seen_ = false; }
    void endPaint() { if (!seen_) reset(); }
    void reset() {
        animation_.stop();
        text_.clear(); key_ = 0; seen_ = false;
    }
    bool draw(QPainter& painter, const QRect& rect, const QString& text,
              const QColor& color, bool selected, quintptr key) {
        if (!selected || text.isEmpty() || rect.width() <= 0 || !owner_.isVisible()) return false;
        const QFont font = painter.font();
        if (key_ != key || text_ != text || font_ != font || rect_.width() != rect.width()) {
            const int width = painter.fontMetrics().horizontalAdvance(text);
            if (width <= rect.width()) return false;
            animation_.stop();
            key_ = key; text_ = text; font_ = font; textWidth_ = width + 2;
            const int overflow = textWidth_ - rect.width();
            const qreal speed = 42.0 * std::max(1, painter.fontMetrics().height()) / 25.0;
            const int travel = int(std::clamp(1000.0 * overflow / speed, 1.0, 1800000.0));
            const int pause = 800, duration = 2 * (pause + travel);
            animation_.setDuration(duration);
            animation_.setKeyValues({{0.0,0.0}, {qreal(pause)/duration,0.0},
                {qreal(pause+travel)/duration,qreal(overflow)},
                {qreal(2*pause+travel)/duration,qreal(overflow)}, {1.0,0.0}});
            rect_ = rect;
            animation_.start();
        }
        rect_ = rect; seen_ = true;
        painter.save();
        painter.setClipRect(rect, Qt::IntersectClip);
        painter.setPen(color);
        const qreal offset = animation_.currentValue().toReal();
        painter.drawText(QRectF(rect.x()-offset, rect.y(), textWidth_, rect.height()),
                         Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine, text);
        painter.restore();
        return true;
    }
protected:
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::Hide) reset();
        return false;
    }
private:
    QWidget& owner_;
    QVariantAnimation animation_;
    QRect rect_;
    QString text_;
    QFont font_;
    quintptr key_ = 0;
    int textWidth_ = 0;
    bool seen_ = false;
};
