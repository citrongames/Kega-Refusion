#include "GamepadMenu.h"
#include "i18n/Localization.h"
#include <QAction>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

GamepadMenu::GamepadMenu(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("gamepadMenu"));
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_StyledBackground, false);
}
void GamepadMenu::setBackground(const QImage& image, double aspect, bool stretch) {
    clearBackground();
    if (image.isNull()) return;
    backgroundAspect_ = aspect > 0 ? aspect : 4.0/3.0;
    backgroundStretch_ = stretch;
    // One bounded snapshot when opening, never a per-frame GPU readback or a
    // window-sized blur. Three separable box passes approximate a soft Gaussian.
    QImage source = image.scaled(image.size().boundedTo(QSize(480,270)),
        Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    QImage target(source.size(), QImage::Format_RGB32);
    if (target.isNull()) return;
    constexpr int radius=2, count=2*radius+1;
    for (int pass=0; pass<6; ++pass) {
        const bool horizontal=(pass%2)==0;
        const int length=horizontal?source.width():source.height();
        const int lines=horizontal?source.height():source.width();
        for (int line=0; line<lines; ++line) {
            auto pixel = [&](int position) {
                position=std::clamp(position,0,length-1);
                return reinterpret_cast<const QRgb*>(source.constScanLine(horizontal?line:position))[horizontal?position:line];
            };
            int red=0,green=0,blue=0;
            for(int k=-radius;k<=radius;++k) {const auto v=pixel(k);red+=qRed(v);green+=qGreen(v);blue+=qBlue(v);}
            for(int n=0;n<length;++n) {
                reinterpret_cast<QRgb*>(target.scanLine(horizontal?line:n))[horizontal?n:line]=qRgb(red/count,green/count,blue/count);
                const auto old=pixel(n-radius), next=pixel(n+radius+1);
                red+=qRed(next)-qRed(old);green+=qGreen(next)-qGreen(old);blue+=qBlue(next)-qBlue(old);
            }
        }
        source.swap(target);
    }
    background_=std::move(source);
    if(isVisible()) update();
}
void GamepadMenu::clearBackground() { background_=QImage(); if(isVisible()) update(); }
void GamepadMenu::addEntry(QAction* action, int section, bool adjustable) {
    entries_.push_back({action, section, adjustable});
    connect(action, &QAction::changed, this, [this] { if (isVisible()) { ensureSelection(); update(); } });
    connect(action, &QObject::destroyed, this, [this] { if (isVisible()) { ensureSelection(); update(); } });
}
void GamepadMenu::setGameTitle(const QString& title) { if (title_ != title) { title_ = title; if (isVisible()) update(); } }
void GamepadMenu::setDeviceHints(const QString& name, const QString& confirm, const QString& back) {
    device_ = name; confirm_ = confirm; back_ = back; if (isVisible()) update();
}
qreal GamepadMenu::scale() const { return std::clamp(std::min(height()/720.0, width()/1100.0), 0.72, 2.5); }
QRect GamepadMenu::panelRect() const { return QRect(0, 0, std::min(width(), int(540*scale())), height()); }
int GamepadMenu::rowHeight() const { return int(52*scale()); }
QRect GamepadMenu::rowsRect() const { const int m = int(26*scale()); return panelRect().adjusted(m, int(172*scale()), -m, -int(114*scale())); }
QVector<int> GamepadMenu::visibleEntries() const {
    QVector<int> rows;
    for (int i=0; i<entries_.size(); ++i)
        if (entries_[i].section == section_ && entries_[i].action && entries_[i].action->isVisible()) rows.push_back(i);
    return rows;
}
void GamepadMenu::ensureSelection() {
    const auto rows = visibleEntries();
    selected_ = std::clamp(selected_, 0, std::max(0, int(rows.size())-1));
    const int count = std::max(1, rowsRect().height()/rowHeight());
    first_ = std::clamp(first_, 0, std::max(0, int(rows.size())-count));
    if (selected_ < first_) first_ = selected_;
    if (selected_ >= first_+count) first_ = selected_-count+1;
}
QAction* GamepadMenu::selectedAction() const {
    const auto rows=visibleEntries(); return selected_ < rows.size() ? entries_[rows[selected_]].action.data() : nullptr;
}
void GamepadMenu::resetSelection() { section_=title_.isEmpty()?1:0; selected_=title_.isEmpty()?3:0; first_=0; ensureSelection(); update(); }
void GamepadMenu::selectSection(int section) { section_=section; selected_=first_=0; ensureSelection(); update(); }
void GamepadMenu::navigate(MenuNavigation navigation) {
    if (!isVisible() || !isEnabled()) return;
    const auto rows = visibleEntries();
    if (navigation == MenuNavigation::Back) { if (section_ && !title_.isEmpty()) selectSection(0); else emit backRequested(); return; }
    if (navigation == MenuNavigation::Previous || navigation == MenuNavigation::Next) { selectSection(1-section_); return; }
    if (rows.isEmpty()) return;
    if (navigation == MenuNavigation::Up || navigation == MenuNavigation::Down) {
        selected_ = (selected_ + (navigation == MenuNavigation::Up ? -1 : 1) + rows.size()) % rows.size();
        ensureSelection(); update(); return;
    }
    auto entry = entries_[rows[selected_]];
    if (navigation == MenuNavigation::Left || navigation == MenuNavigation::Right) {
        if (entry.adjustable && entry.action->isEnabled()) emit adjusted(entry.action, navigation == MenuNavigation::Left ? -1 : 1);
        else selectSection(1-section_);
    } else if (navigation == MenuNavigation::Confirm && entry.action->isEnabled()) emit activated(entry.action);
}
bool GamepadMenu::handleKey(QKeyEvent* event) {
    if (event->type() != QEvent::KeyPress) return true;
    MenuNavigation nav;
    switch (event->key()) {
    case Qt::Key_Up: nav=MenuNavigation::Up; break;
    case Qt::Key_Down: nav=MenuNavigation::Down; break;
    case Qt::Key_Left: nav=MenuNavigation::Left; break;
    case Qt::Key_Right: nav=MenuNavigation::Right; break;
    case Qt::Key_Return: case Qt::Key_Enter: case Qt::Key_Space:
        if (event->isAutoRepeat()) return true; nav=MenuNavigation::Confirm; break;
    case Qt::Key_Escape: case Qt::Key_Backspace:
        if (event->isAutoRepeat()) return true; nav=MenuNavigation::Back; break;
    case Qt::Key_Tab: if (event->isAutoRepeat()) return true; nav=MenuNavigation::Next; break;
    default: return true;
    }
    navigate(nav); return true;
}
void GamepadMenu::resizeEvent(QResizeEvent*) { ensureSelection(); }
void GamepadMenu::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const auto p=event->position().toPoint();
    if (p.y() >= int(118*scale()) && p.y() < int(160*scale()) && panelRect().contains(p)) {
        selectSection(p.x() >= panelRect().width()/2 ? 1 : 0); return;
    }
    if (!rowsRect().contains(p)) return;
    const int row = first_ + (p.y()-rowsRect().top())/rowHeight();
    if (row >= visibleEntries().size()) return;
    selected_=row; update(); navigate(MenuNavigation::Confirm);
}
void GamepadMenu::wheelEvent(QWheelEvent* event) {
    if (event->angleDelta().y()) navigate(event->angleDelta().y()>0 ? MenuNavigation::Up : MenuNavigation::Down);
    event->accept();
}
void GamepadMenu::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QColor panel = dark ? QColor(20,29,44,248) : QColor(245,248,251,250);
    const QColor text = dark ? QColor(239,244,251) : QColor(23,39,55);
    const QColor muted = dark ? QColor(157,175,195) : QColor(84,105,126);
    const QColor accent = dark ? QColor(88,222,203) : QColor(0,108,99);
    p.fillRect(rect(), Qt::black);
    if (!background_.isNull()) {
        QRectF destination(rect());
        if (!backgroundStretch_) {
            QSizeF size(width(), width()/backgroundAspect_);
            if(size.height()>height())size=QSizeF(height()*backgroundAspect_,height());
            destination=QRectF(QPointF((width()-size.width())/2,(height()-size.height())/2),size);
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(destination,background_);
    }
    p.fillRect(rect(), QColor(0,0,0,65)); p.fillRect(panelRect(), panel);
    const qreal s=scale(); const int margin=int(26*s);
    auto fontSize = [&](int pixels, bool bold=false) { QFont f=font(); f.setPixelSize(int(pixels*s)); f.setBold(bold); p.setFont(f); };
    auto label = [&](QRect rect, const QString& value, QColor color) {
        p.setPen(color); p.drawText(rect, Qt::AlignVCenter|Qt::AlignLeft, p.fontMetrics().elidedText(value, Qt::ElideRight, rect.width()));
    };
    fontSize(16,true); label(QRect(margin,int(20*s),panelRect().width()-2*margin,int(28*s)),QStringLiteral("KEGA REFUSION"),accent);
    fontSize(26,true); label(QRect(margin,int(57*s),panelRect().width()-2*margin,int(46*s)),
        title_.isEmpty()?Localization::text(QStringLiteral("Интерфейс для геймпада")):title_,text);
    fontSize(19,true);
    for(int i=0;i<2;++i) {
        QRect tab(margin+i*(panelRect().width()-2*margin)/2,int(119*s),(panelRect().width()-2*margin)/2,int(40*s));
        label(tab,Localization::text(i?QStringLiteral("Система"):QStringLiteral("Игра")),i==section_?accent:muted);
        if(i==section_) p.fillRect(QRect(tab.x(),tab.bottom()-2,tab.width()-margin,3),accent);
    }
    const auto rows=visibleEntries(); const auto area=rowsRect(); const int count=std::max(1,area.height()/rowHeight());
    for(int n=first_;n<std::min(int(rows.size()),first_+count);++n) {
        const auto& entry=entries_[rows[n]]; const auto* action=entry.action.data(); if(!action)continue;
        QRect row(area.x(),area.y()+(n-first_)*rowHeight(),area.width(),rowHeight()-int(5*s));
        const bool current=n==selected_;
        if(current) { p.setPen(QPen(accent,2));p.setBrush(dark?QColor(31,72,78):QColor(214,238,233));p.drawRoundedRect(row.adjusted(1,1,-1,-1),7*s,7*s); }
        fontSize(21,current);
        QString value=action->text().section(QLatin1Char('\t'),0,0); value.remove(QLatin1Char('&'));
        label(row.adjusted(int(15*s),0,-int(48*s),0),value, action->isEnabled()?text:muted);
        p.setPen(QPen(action->isEnabled()?accent:muted,2*s)); p.setBrush(Qt::NoBrush);
        const qreal x=row.right()-25*s, y=row.center().y();
        if(action->isCheckable()) {
            p.drawRoundedRect(QRectF(x-9*s,y-9*s,18*s,18*s),3*s,3*s);
            if(action->isChecked()) { QPainterPath tick; tick.moveTo(x-5*s,y);tick.lineTo(x-1*s,y+4*s);tick.lineTo(x+6*s,y-5*s);p.drawPath(tick); }
        } else if(entry.adjustable) {
            p.drawLine(QPointF(x-11*s,y),QPointF(x-6*s,y-5*s));p.drawLine(QPointF(x-11*s,y),QPointF(x-6*s,y+5*s));
            p.drawLine(QPointF(x+11*s,y),QPointF(x+6*s,y-5*s));p.drawLine(QPointF(x+11*s,y),QPointF(x+6*s,y+5*s));
        }
    }
    if(rows.size()>count) {
        const int h=area.height(); p.fillRect(QRect(panelRect().width()-9,area.y(),3,h),muted);
        p.fillRect(QRect(panelRect().width()-9,area.y()+h*first_/rows.size(),3,std::max(6,h*count/int(rows.size()))),accent);
    }
    fontSize(15); label(QRect(margin,height()-int(99*s),panelRect().width()-2*margin,int(25*s)),device_,muted);
    const QString accept=confirm_.isEmpty()?QStringLiteral("Enter"):confirm_;
    const QString back=back_.isEmpty()?QStringLiteral("Esc"):back_;
    fontSize(17,true); label(QRect(margin,height()-int(68*s),panelRect().width()-2*margin,int(29*s)),
        Localization::text(QStringLiteral("%1 — выбрать    %2 — назад")).arg(accept,back),text);
    fontSize(14); label(QRect(margin,height()-int(35*s),panelRect().width()-2*margin,int(24*s)),
        Localization::text(QStringLiteral("Влево / вправо — изменить или сменить раздел")),muted);
}
