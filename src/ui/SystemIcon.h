#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QString>
#include <algorithm>

// Monochrome console silhouettes in logical coordinates, independent of fonts
// and screen DPI. The browser supplies its existing catalog hint; never inspect
// files while painting. Unknown formats remain a generic file, not a guessed MD.
namespace SystemIcon {
inline void draw(QPainter& p, QRectF rect, const QString& system, QColor color,
                 bool directory = false, bool parent = false) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const qreal size = std::min(rect.width(), rect.height());
    p.translate(rect.center() - QPointF(size / 2, size / 2));
    p.scale(size / 40, size / 40);
    p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto line = [&](qreal x1, qreal y1, qreal x2, qreal y2) {
        p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
    };
    auto box = [&](qreal x, qreal y, qreal w, qreal h, qreal radius = 2) {
        p.drawRoundedRect(QRectF(x, y, w, h), radius, radius);
    };
    auto dot = [&](qreal x, qreal y, qreal radius = 1) {
        p.drawEllipse(QPointF(x, y), radius, radius);
    };
    if (directory) {
        QPainterPath path;
        path.moveTo(4, 31); path.lineTo(4, 11); path.lineTo(15, 11);
        path.lineTo(19, 15); path.lineTo(36, 15); path.lineTo(36, 31); path.closeSubpath();
        p.drawPath(path);
        if (parent) { line(20, 27, 20, 19); line(16, 23, 20, 19); line(24, 23, 20, 19); }
    } else if (system == QLatin1String("Mega Drive")) {
        box(3, 10, 34, 22, 4);
        p.drawEllipse(QRectF(13, 12, 19, 17));
        box(15, 16, 15, 3, 0.6);
        line(7, 15, 10, 15); line(7, 21, 10, 21);
        box(9, 29, 6, 3, 0.6); box(24, 29, 6, 3, 0.6);
    } else if (system == QLatin1String("Master System")) {
        QPolygonF outline{QPointF(8, 11), QPointF(32, 11), QPointF(37, 29), QPointF(3, 29)};
        p.drawPolygon(outline);
        line(7, 20, 34, 20); box(12, 14, 16, 3, 0.6);
        box(9, 24, 4, 2, 0.5); box(27, 24, 4, 2, 0.5);
    } else if (system == QLatin1String("Game Gear")) {
        box(2, 9, 36, 23, 6); box(12, 13, 16, 15, 1);
        line(5, 20, 9, 20); line(7, 18, 7, 22);
        dot(31, 23); dot(34, 19);
    } else if (system == QLatin1String("SG-1000")) {
        box(3, 11, 34, 20, 2); box(13, 14, 17, 4, 0.6);
        for (int x = 14; x <= 29; x += 3) line(x, 22, x, 26);
        dot(8, 25); line(5, 31, 5, 34); line(35, 31, 35, 34);
    } else if (system == QLatin1String("32X")) {
        QPainterPath path;
        path.moveTo(13, 33); path.lineTo(13, 25); path.cubicTo(1, 25, 2, 10, 11, 8);
        path.quadTo(20, 5, 29, 8); path.cubicTo(38, 10, 39, 25, 27, 25);
        path.lineTo(27, 33); path.closeSubpath(); p.drawPath(path);
        box(10, 12, 20, 4, 1); line(17, 29, 23, 29);
    } else if (system == QLatin1String("Sega CD")) {
        box(3, 7, 34, 21, 3); box(3, 28, 34, 7, 1);
        p.drawEllipse(QRectF(17, 11, 16, 13)); line(19, 17, 31, 17);
        box(6, 30, 19, 3, 0.6); dot(31, 31.5);
        line(7, 14, 11, 14); line(7, 20, 11, 20);
    } else if (system == QLatin1String("MegaLD")) {
        box(2, 11, 36, 20, 2); box(6, 15, 24, 8, 1);
        line(9, 19, 27, 19); dot(34, 18);
        box(6, 26, 13, 3, 0.6); line(24, 27, 28, 27); line(32, 27, 34, 27);
    } else if (system == QLatin1String("Sega Pico")) {
        QPainterPath book;
        book.moveTo(5, 17); book.lineTo(5, 5); book.quadTo(12, 3, 20, 6);
        book.quadTo(28, 3, 35, 5); book.lineTo(35, 17);
        book.quadTo(27, 15, 20, 18); book.quadTo(13, 15, 5, 17);
        p.drawPath(book); line(20, 6, 20, 18);
        box(3, 21, 34, 15, 3); box(13, 24, 17, 9, 1);
        dot(8, 28, 1.5); line(33, 25, 33, 32);
    } else if (system == QLatin1String("Firecore")) {
        QPainterPath pad;
        pad.moveTo(10, 11); pad.cubicTo(6, 11, 3, 18, 3, 27);
        pad.cubicTo(3, 35, 9, 32, 14, 26); pad.lineTo(26, 26);
        pad.cubicTo(31, 32, 37, 35, 37, 27); pad.cubicTo(37, 18, 34, 11, 30, 11);
        pad.closeSubpath(); p.drawPath(pad);
        line(8, 19, 14, 19); line(11, 16, 11, 22);
        dot(27, 20); dot(31, 17); line(18, 21, 21, 21);
    } else {
        QPainterPath file;
        file.moveTo(10, 4); file.lineTo(24, 4); file.lineTo(31, 11);
        file.lineTo(31, 36); file.lineTo(10, 36); file.closeSubpath();
        p.drawPath(file); line(24, 4, 24, 11); line(24, 11, 31, 11);
        if (system == QLatin1String("ZIP / 7z")) {
            for (int y = 15; y <= 27; y += 4) line(18, y, 22, y);
            box(18, 30, 4, 3, 0.5);
        } else { line(15, 20, 26, 20); line(15, 26, 26, 26); }
    }
    p.restore();
}
}
