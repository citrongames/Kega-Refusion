#pragma once

#include <QFontMetricsF>
#include <QPainter>
#include <QPixmap>
#include <QtMath>
#include "ui/OsdPalette.h"

namespace AndroidVideo {
// Keep the numeric OSD in one GL texture. Caching complete timer strings
// would require rasterization and a texture upload on every frame.
class CounterAtlas {
public:
    bool draw(QPainter& painter, const QRect& box, const QPoint& baseline, const QString& text) {
        const auto transform = painter.deviceTransform();
        const qreal scale = transform.m11();
        if (transform.type() > QTransform::TxScale || scale != transform.m22() ||
            scale <= 0 || scale > 8 || text.isEmpty() || text.size() > MaxDigits)
            return false;
        for (const auto c : text)
            if (!Characters.contains(c)) return false;

        if (font_ != painter.font() || scale_ != scale) build(painter.font(), scale);
        if (atlas_.isNull()) return false;
        const auto bounds = transform.mapRect(QRectF(box));
        const QRectF pixels(bounds.topLeft().toPoint(), bounds.bottomRight().toPoint());
        const int edge = qMax(1, qRound(scale));
        if (pixels.width() <= 2 * edge || pixels.height() <= 2 * edge) return false;

        QPainter::PixmapFragment parts[5 + MaxDigits];
        int count = 0;
        const auto inverse = transform.inverted();
        auto add = [&](const QRectF& dest, const QRectF& source) {
            const auto target = inverse.mapRect(dest);
            parts[count++] = QPainter::PixmapFragment::create(target.center(), source,
                target.width() / source.width(), target.height() / source.height());
        };
        // Use the same device-pixel edge snapping as drawOsdBorder.
        const QRectF border(1, 1, 1, 1);
        const auto inside = pixels.adjusted(edge, edge, -edge, -edge);
        add(inside, QRectF(1, 5, 1, 1));
        add({pixels.left(), pixels.top(), pixels.width(), qreal(edge)}, border);
        add({pixels.left(), inside.bottom(), pixels.width(), qreal(edge)}, border);
        add({pixels.left(), inside.top(), qreal(edge), inside.height()}, border);
        add({inside.right(), inside.top(), qreal(edge), inside.height()}, border);
        QPointF pen = transform.map(QPointF(baseline));
        for (const auto c : text) {
            const auto& glyph = glyphs_[Characters.indexOf(c)];
            add(QRectF(pen.toPoint() - origin_, glyph.source.size()), glyph.source);
            pen.rx() += glyph.advance;
        }
        painter.drawPixmapFragments(parts, count, atlas_);
        return true;
    }

private:
    void build(const QFont& font, qreal scale) {
        font_ = font;
        scale_ = scale;
        const QFontMetricsF metrics(font);
        const int inset = qCeil(2 * scale);
        const int width = qMax(4, qCeil(metrics.maxWidth() * scale) + 2 * inset);
        const int height = qMax(8, qCeil(metrics.height() * scale) + 2 * inset);
        origin_ = {inset, inset + qCeil(metrics.ascent() * scale)};
        // Cell zero supplies two solid swatches for the frame and background.
        constexpr int columns = 4;
        const int rows = 1 + Characters.size() / columns;
        atlas_ = QPixmap(width * columns, height * rows);
        if (atlas_.isNull()) return;
        atlas_.fill(Qt::transparent);
        QPainter p(&atlas_);
        p.fillRect(0, 0, 4, 4, OsdPalette::accent());
        p.fillRect(0, 4, 4, 4, QColor(0, 0, 0, 218));
        p.setFont(font);
        p.setRenderHint(QPainter::TextAntialiasing, false);
        for (int i = 0; i < Characters.size(); ++i) {
            const QChar c = Characters.at(i);
            const QRect cell(((i + 1) % columns) * width, ((i + 1) / columns) * height, width, height);
            glyphs_[i] = {cell, metrics.horizontalAdvance(c) * scale};
            p.resetTransform();
            p.translate(cell.topLeft() + origin_);
            p.scale(scale, scale);
            p.setPen(Qt::black);
            p.drawText(1, 1, QString(c));
            p.setPen(OsdPalette::text());
            p.drawText(0, 0, QString(c));
        }
    }

    static constexpr int MaxDigits = 24;
    struct Glyph { QRect source; qreal advance; };
    static constexpr QStringView Characters = u"0123456789.:";
    Glyph glyphs_[Characters.size()]{};
    QFont font_;
    qreal scale_ = 0;
    QPoint origin_;
    QPixmap atlas_;
};
} // namespace AndroidVideo
