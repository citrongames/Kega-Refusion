#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QString>
#include <algorithm>

// Original monochrome hardware silhouettes. Use catalog hints, never file IO
// or font glyphs, while painting. Logical coordinates keep the strokes crisp
// on every monitor and allow the same drawings in rows, filters and previews.
namespace SystemIcon {
inline void draw(QPainter& p, QRectF rect, const QString& system, QColor color,
                 bool directory = false, bool parent = false) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    const qreal size = std::min(rect.width(), rect.height());
    p.translate(rect.center() - QPointF(size / 2, size / 2));
    p.scale(size / 64, size / 64);
    p.setPen(QPen(color, 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    auto line = [&](qreal x1, qreal y1, qreal x2, qreal y2) {
        p.drawLine(QPointF(x1, y1), QPointF(x2, y2));
    };
    auto box = [&](qreal x, qreal y, qreal w, qreal h, qreal radius = 2) {
        p.drawRoundedRect(QRectF(x, y, w, h), radius, radius);
    };
    auto dot = [&](qreal x, qreal y, qreal radius = 1.6) {
        p.drawEllipse(QPointF(x, y), radius, radius);
    };
    if (directory) {
        QPainterPath path;
        path.moveTo(6, 50); path.lineTo(6, 18); path.lineTo(24, 18);
        path.lineTo(30, 24); path.lineTo(58, 24); path.lineTo(58, 50); path.closeSubpath();
        p.drawPath(path);
        if (parent) { line(32, 44, 32, 30); line(25, 37, 32, 30); line(39, 37, 32, 30); }
    } else if (system.isEmpty()) {
        // All systems, distinct from an unknown file or an archive.
        for (int y : {11, 36}) for (int x : {11, 36}) box(x, y, 17, 17, 3);
    } else if (system == QLatin1String("Mega Drive")) {
        // Model 1: asymmetric case, circular cartridge housing, left controls.
        QPainterPath shell;
        shell.moveTo(8, 10); shell.lineTo(45, 10); shell.quadTo(59, 10, 59, 24);
        shell.lineTo(59, 48); shell.quadTo(59, 53, 54, 53); shell.lineTo(10, 53);
        shell.quadTo(5, 53, 5, 48); shell.lineTo(5, 14); shell.quadTo(5, 10, 8, 10);
        p.drawPath(shell);
        p.drawEllipse(QRectF(22, 12, 32, 31));
        box(26, 22, 24, 5, 1);
        for (int y : {16, 21, 26}) line(9, y, 16, y);
        line(12, 33, 12, 43); line(9, 36, 15, 36);
        box(20, 44, 6, 4, 1); line(7, 49, 56, 49);
    } else if (system == QLatin1String("Master System")) {
        // Model 1: angular two-level wedge, rear slot and recessed front panel.
        QPainterPath shell;
        shell.moveTo(10, 12); shell.lineTo(54, 12); shell.lineTo(60, 39);
        shell.lineTo(58, 51); shell.lineTo(6, 51); shell.lineTo(4, 39); shell.closeSubpath();
        p.drawPath(shell); line(5, 39, 59, 39);
        box(20, 17, 25, 5, 0.6); line(14, 29, 49, 29);
        box(10, 42, 7, 4, 0.6); box(23, 42, 7, 4, 0.6); box(40, 42, 13, 5, 0.6);
    } else if (system == QLatin1String("Game Gear")) {
        QPainterPath shell;
        shell.moveTo(14, 13); shell.lineTo(50, 13); shell.cubicTo(58, 13, 61, 20, 61, 33);
        shell.cubicTo(61, 46, 57, 51, 49, 51); shell.lineTo(15, 51);
        shell.cubicTo(7, 51, 3, 46, 3, 33); shell.cubicTo(3, 20, 6, 13, 14, 13);
        p.drawPath(shell); box(19, 18, 27, 26, 2); box(23, 22, 19, 18, 1);
        line(7, 30, 15, 30); line(11, 26, 11, 34);
        dot(51, 33, 2.1); dot(56, 27, 2.1); line(51, 20, 54, 20);
        line(49, 43, 53, 39); line(53, 45, 57, 41);
    } else if (system == QLatin1String("SC-3000")) {
        // Keyboard case, cartridge slot, recessed key bed and cursor cluster.
        box(3, 11, 58, 42, 3);
        box(9, 23, 46, 25, 1);
        line(10, 17, 26, 17); line(36, 17, 53, 17);
        for (int y : {29, 35, 41})
            for (int x = 14; x < (y == 41 ? 20 : 39); x += 6)
                line(x, y, x + 1, y);
        line(22, 41, 36, 41);
        line(47, 33, 47, 41); line(43, 37, 51, 37);
    } else if (system == QLatin1String("SG-1000")) {
        // Broad white case with the inset dark cartridge/ventilation panel.
        box(5, 12, 54, 40, 3); box(15, 16, 35, 29, 1);
        box(20, 20, 25, 5, 0.6);
        for (int x = 20; x <= 45; x += 5) line(x, 32, x, 40);
        line(9, 22, 9, 30); dot(10, 44); line(9, 52, 9, 55); line(55, 52, 55, 55);
    } else if (system == QLatin1String("32X")) {
        QPainterPath shell;
        shell.moveTo(21, 55); shell.lineTo(21, 43); shell.cubicTo(10, 41, 5, 33, 7, 22);
        shell.cubicTo(8, 12, 18, 8, 32, 8); shell.cubicTo(46, 8, 56, 12, 57, 22);
        shell.cubicTo(59, 33, 54, 41, 43, 43); shell.lineTo(43, 55); shell.closeSubpath();
        p.drawPath(shell); box(16, 16, 32, 7, 2);
        p.drawArc(QRectF(10, 12, 44, 27), 185 * 16, 170 * 16);
        line(26, 48, 38, 48); line(26, 52, 38, 52);
    } else if (system == QLatin1String("Sega CD")) {
        // Model 2: tray on the right, matching small MD deck on the left.
        QPainterPath shell;
        shell.moveTo(5, 10); shell.lineTo(31, 10); shell.lineTo(31, 20);
        shell.lineTo(51, 20); shell.quadTo(59, 20, 59, 28); shell.lineTo(59, 49);
        shell.quadTo(59, 53, 55, 53); shell.lineTo(5, 53); shell.closeSubpath();
        p.drawPath(shell); box(9, 15, 18, 5, 1); line(5, 41, 31, 41);
        p.drawEllipse(QRectF(33, 24, 22, 21)); dot(44, 34.5, 2);
        box(10, 44, 6, 4, 1); box(22, 44, 6, 4, 1); line(40, 49, 49, 49);
    } else if (system == QLatin1String("MegaLD")) {
        // LaserActive face: wide LD tray above PAC bay and display/transport.
        box(3, 15, 58, 35, 2); box(8, 20, 39, 11, 1);
        line(12, 25, 42, 25); dot(54, 25, 2);
        box(8, 36, 22, 9, 1); box(36, 35, 20, 5, 0.6);
        for (int x : {38, 45, 52}) line(x, 45, x + 3, 45);
        line(9, 50, 9, 53); line(55, 50, 55, 53);
    } else if (system == QLatin1String("Sega Pico")) {
        // Open Storyware book, hinge, tablet, directional pad and tethered pen.
        QPainterPath book;
        book.moveTo(8, 26); book.lineTo(8, 6); book.quadTo(19, 3, 32, 7);
        book.quadTo(45, 3, 56, 6); book.lineTo(56, 26);
        book.quadTo(44, 23, 32, 27); book.quadTo(20, 23, 8, 26);
        p.drawPath(book); line(32, 7, 32, 27);
        box(4, 31, 53, 28, 4); box(22, 36, 28, 18, 2);
        line(9, 40, 17, 40); line(13, 36, 13, 44); dot(13, 51, 3);
        line(60, 35, 60, 49); line(58, 52, 60, 49);
    } else if (system == QLatin1String("Firecore")) {
        // AtGames Classic console: a compact rectangular deck, not a gamepad.
        QPainterPath shell;
        shell.moveTo(15, 14); shell.lineTo(49, 14); shell.quadTo(57, 14, 59, 25);
        shell.lineTo(60, 46); shell.quadTo(60, 52, 53, 52); shell.lineTo(11, 52);
        shell.quadTo(4, 52, 4, 46); shell.lineTo(5, 25); shell.quadTo(7, 14, 15, 14);
        p.drawPath(shell); box(14, 21, 36, 6, 2); line(9, 40, 55, 40);
        dot(14, 33, 2); dot(50, 33, 2); box(14, 44, 10, 5, 1); box(40, 44, 10, 5, 1);
    } else {
        QPainterPath file;
        file.moveTo(16, 6); file.lineTo(38, 6); file.lineTo(49, 17);
        file.lineTo(49, 58); file.lineTo(16, 58); file.closeSubpath();
        p.drawPath(file); line(38, 6, 38, 17); line(38, 17, 49, 17);
        if (system == QLatin1String("ZIP / 7z")) {
            for (int y = 24; y <= 42; y += 6) line(29, y, 35, y);
            box(29, 47, 6, 5, 0.6);
        } else { line(24, 31, 42, 31); line(24, 41, 42, 41); }
    }
    p.restore();
}
}
