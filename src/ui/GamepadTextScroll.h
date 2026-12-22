#pragma once
#include <QEvent>
#include <QPainter>
#include <QStaticText>
#include <QTextOption>
#include <QVariantAnimation>
#include <QWidget>
#include <algorithm>
#include <cmath>

// One selected text block per instance. No animation for fitting, hidden or
// unselected text; only its clipped rectangle is invalidated. Wrapped text
// retains its layout rather than laying out the paragraph on every tick.
class GamepadTextScroll final : public QObject {
public:
    enum class Flow { Horizontal, Vertical };
    template<class Page>
    explicit GamepadTextScroll(Page& owner) : QObject(&owner), owner_(owner) {
        animation_.setParent(this);
        animation_.setObjectName(QStringLiteral("gamepadTextScroll"));
        animation_.setLoopCount(-1);
        connect(&animation_, &QVariantAnimation::valueChanged, &owner_, [this,&owner] {
            if (!owner.isVisible()) { reset(); return; }
#ifdef Q_OS_ANDROID
            owner.update();
#else
            owner.update(rect_);
#endif
        });
        owner_.installEventFilter(this);
    }
    void resetIfDifferent(quintptr key) { if (key_ != key) reset(); }
    void beginPaint() { seen_ = false; }
    void endPaint() { if (!seen_) reset(); }
    void reset() {
        animation_.stop();
        text_.clear(); wrappedText_ = QStaticText(); key_ = 0; seen_ = false;
    }
    bool draw(QPainter& painter, const QRect& rect, const QString& text,
              const QColor& color, bool selected, quintptr key, Flow flow = Flow::Horizontal) {
        if (!selected || text.isEmpty() || rect.width() <= 0 || rect.height() <= 0 || !owner_.isVisible()) return false;
        const QFont font = painter.font();
        const bool vertical = flow == Flow::Vertical;
        if (key_ != key || text_ != text || font_ != font || flow_ != flow ||
            rect_.width() != rect.width() || (vertical && rect_.height() != rect.height())) {
            animation_.stop();
            int overflow;
            if (vertical) {
                wrappedText_ = QStaticText(text);
                wrappedText_.setTextFormat(Qt::PlainText);
                QTextOption option(Qt::AlignLeft);option.setWrapMode(QTextOption::WordWrap);
                wrappedText_.setTextOption(option);
                wrappedText_.setTextWidth(rect.width());
                wrappedText_.prepare(QTransform(), font);
                overflow = int(std::ceil(wrappedText_.size().height())) - rect.height();
            } else {
                const int width = painter.fontMetrics().horizontalAdvance(text);
                if (width <= rect.width()) return false;
                textWidth_ = width + 2;
                overflow = textWidth_ - rect.width();
            }
            if (overflow <= 0) return false;
            key_ = key; text_ = text; font_ = font; flow_ = flow;
            const qreal speed = (vertical ? 24.0 : 42.0) * std::max(1, painter.fontMetrics().height()) / 25.0;
            const int travel = int(std::clamp(1000.0 * overflow / speed, 1.0, 1800000.0));
            const int pause = vertical ? 1200 : 800, duration = 2 * (pause + travel);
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
        if (vertical) painter.drawStaticText(QPointF(rect.x(), rect.y()-offset), wrappedText_);
        else painter.drawText(QRectF(rect.x()-offset, rect.y(), textWidth_, rect.height()),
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
    QStaticText wrappedText_;
    Flow flow_ = Flow::Horizontal;
    QFont font_;
    quintptr key_ = 0;
    int textWidth_ = 0;
    bool seen_ = false;
};
