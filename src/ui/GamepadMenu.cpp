#include "GamepadMenu.h"
#include "GamepadLibrary.h"
#include "OsdPalette.h"
#include <QGuiApplication>
#include <QCursor>
#include <QStyleHints>
#include "i18n/Localization.h"
#include <QAction>
#include <QMenu>
#include <QWidgetAction>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QHideEvent>
#include <QWheelEvent>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

GamepadMenu::GamepadMenu(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("gamepadMenu"));
    backAction_=new QAction(Localization::text(QStringLiteral("Вернуться к меню")),this);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
#if QT_VERSION >= QT_VERSION_CHECK(6,5,0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if(theme_==Theme::Automatic && isVisible()){update();if(library_)library_->refresh();}
    });
#endif
    setAttribute(Qt::WA_StyledBackground, false);
}
void GamepadMenu::configureLibrary(QSettings& settings, const QString& dataPath) {
    if(library_)return;
    library_=new GamepadLibrary(this,settings,dataPath);library_->setGeometry(rect());
    connect(library_,&GamepadLibrary::backRequested,this,[this]{library_->hide();setFocus();});
}
void GamepadMenu::showLibrary() { if(library_){cancelPress();library_->setGeometry(rect());library_->open();} }
void GamepadMenu::setTheme(Theme theme) {
    if(theme_==theme)return;
    theme_=theme;
    if(library_)library_->refresh();
    if(isVisible())update();
}
bool GamepadMenu::darkTheme() const {
    if(theme_!=Theme::Automatic)return theme_==Theme::Dark;
#if QT_VERSION >= QT_VERSION_CHECK(6,5,0)
    const auto scheme=QGuiApplication::styleHints()->colorScheme();
    if(scheme!=Qt::ColorScheme::Unknown)return scheme==Qt::ColorScheme::Dark;
#endif
    return palette().color(QPalette::Window).lightness()<128;
}
void GamepadMenu::changeEvent(QEvent* event) {
    if(event->type()==QEvent::PaletteChange || event->type()==QEvent::ApplicationPaletteChange)
        if(isVisible()){update();if(library_)library_->refresh();}
    QWidget::changeEvent(event);
}
int GamepadMenu::tabAt(const QPoint& point) const {
    if(!pages_.isEmpty())return -1;
    if(point.y()<int(118*scale()) || point.y()>=int(160*scale()) || !panelRect().contains(point))return -1;
    return point.x()>=panelRect().width()/2?1:0;
}
int GamepadMenu::rowAt(const QPoint& point) const {
    if(!rowsRect().contains(point))return -1;
    const int offset=point.y()-rowsRect().top();
    if(offset%rowHeight()>=rowHeight()-int(5*scale()))return -1;
    const int row=first_+offset/rowHeight();
    const int count=std::max(1,rowsRect().height()/rowHeight());
    return row<visibleEntries().size() && row<first_+count?row:-1;
}
void GamepadMenu::mouseMoveEvent(QMouseEvent* event) {
    if(!pointerMoved(event->globalPosition().toPoint()))return;
    const auto point=event->position().toPoint();
    const int row=rowAt(point), tab=tabAt(point);
    if(pressSource_==PressSource::Mouse && (pressedRow_>=0 || pressedTab_>=0)) {
        const bool inside=pressedRow_>=0?row==pressedRow_:tab==pressedTab_;
        if(inside!=pressedInside_){pressedInside_=inside;update();}
    } else if(row>=0 && row!=selected_) { clearMousePress();selected_=row;update(); }
    if(tab!=hoveredTab_) {hoveredTab_=tab;update();}
}
void GamepadMenu::leaveEvent(QEvent*) {
    if(hoveredTab_>=0){hoveredTab_=-1;update();}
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
    device_ = name; confirm_ = confirm; back_ = back; if (isVisible()) update();if(library_)library_->refresh();
}
qreal GamepadMenu::scale() const { return std::clamp(std::min(height()/720.0, width()/1100.0), 0.72, 2.5); }
QRect GamepadMenu::panelRect() const { return QRect(0, 0, std::min(width(), int(540*scale())), height()); }
int GamepadMenu::rowHeight() const { return int(52*scale()); }
QRect GamepadMenu::rowsRect() const { const int m = int(26*scale()); return panelRect().adjusted(m, int(172*scale()), -m, -int(114*scale())); }
QVector<GamepadMenu::Entry> GamepadMenu::visibleEntries() const {
    QVector<Entry> rows;
    if(!pages_.isEmpty()) {
        rows.push_back({backAction_,0,false});
        if(auto* menu=activePage())for(auto* action:menu->actions())
            if(action->isVisible() && !action->isSeparator() && !qobject_cast<QWidgetAction*>(action))
                rows.push_back({action,0,action->property("gamepadAdjustable").toBool()});
    }else for(const auto& entry:entries_)
        if(entry.section==section_ && entry.action && entry.action->isVisible())rows.push_back(entry);
    return rows;
}
QMenu* GamepadMenu::activePage() const { return pages_.isEmpty()?nullptr:pages_.last().menu.data(); }
void GamepadMenu::openPage(QMenu* menu) {
    if(!menu || !menu->isEnabled() || pages_.size()>=8)return;
    for(const auto& page:pages_)if(page.menu==menu)return;
    clearMousePress();hoveredTab_=-1;
    pages_.push_back({menu,selected_,first_});
    menu->installEventFilter(this);selected_=1;first_=0;
    emit pageOpened(menu);
    ensureSelection();update();
}
void GamepadMenu::clearPages() {
    for(const auto& page:pages_)if(page.menu)page.menu->removeEventFilter(this);
    pages_.clear();
}
bool GamepadMenu::backPage() {
    if(pages_.isEmpty())return false;
    clearMousePress();const auto page=pages_.takeLast();
    if(page.menu)page.menu->removeEventFilter(this);
    selected_=page.parentSelection;first_=page.parentFirst;
    ensureSelection();update();return true;
}
bool GamepadMenu::eventFilter(QObject* object,QEvent* event) {
    if(object==activePage() && (event->type()==QEvent::ActionAdded ||
       event->type()==QEvent::ActionRemoved || event->type()==QEvent::ActionChanged)) {
        // QAction is shared with the desktop menu. No polling or second state model.
        clearMousePress();ensureSelection();if(isVisible())update();
    }
    return QWidget::eventFilter(object,event);
}
void GamepadMenu::setActionHint(QAction* action,const QString& hint) {
    if(action && action->property("gamepadHint").toString()!=hint){
        action->setProperty("gamepadHint",hint);if(isVisible())update();
    }
}
bool GamepadMenu::actionAvailable(QAction* action) const {
    if(!action || !action->isEnabled())return false;
    if(action==backAction_)return true;
    for(const auto& page:pages_)if(!page.menu || !page.menu->isEnabled())return false;
    return true;
}
void GamepadMenu::activateAction(QAction* action) {
    if(!actionAvailable(action))return;
    if(action==backAction_){backPage();return;}
    if(action->menu())openPage(action->menu());else emit activated(action);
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
    const auto rows=visibleEntries(); return selected_ < rows.size() ? rows[selected_].action.data() : nullptr;
}
void GamepadMenu::resetSelection() { clearPages();if(library_)library_->hide(); section_=title_.isEmpty()?1:0; selected_=title_.isEmpty()?3:0; first_=0; ensureSelection(); update(); }
void GamepadMenu::selectSection(int section) { clearPages();section_=section; selected_=first_=0; ensureSelection(); update(); }
void GamepadMenu::usePointer() { if(cursor().shape()!=Qt::ArrowCursor)setCursor(Qt::ArrowCursor); }
bool GamepadMenu::pointerMoved(const QPoint& point) {
    if(cursor().shape()==Qt::BlankCursor && point==hiddenPointerPosition_)return false;
    usePointer();return true;
}
void GamepadMenu::useNavigation() { if(cursor().shape()!=Qt::BlankCursor){hiddenPointerPosition_=QCursor::pos();setCursor(Qt::BlankCursor);} }
void GamepadMenu::navigate(MenuNavigation navigation, bool pointer) {
    if (!isVisible() || !isEnabled()) return;
    if(!pointer)useNavigation();
    if(library_&&library_->isVisible()){library_->navigate(navigation);return;}
    clearMousePress();
    if(hoveredTab_>=0){hoveredTab_=-1;update();}
    const auto rows = visibleEntries();
    if (navigation == MenuNavigation::Back) { if(backPage())return; if (section_ && !title_.isEmpty()) selectSection(0); else emit backRequested(); return; }
    if (navigation == MenuNavigation::Previous || navigation == MenuNavigation::Next) { if(pages_.isEmpty())selectSection(1-section_); return; }
    if (rows.isEmpty()) return;
    if (navigation == MenuNavigation::Up || navigation == MenuNavigation::Down) {
        selected_ = (selected_ + (navigation == MenuNavigation::Up ? -1 : 1) + rows.size()) % rows.size();
        ensureSelection(); update(); return;
    }
    auto entry = rows[selected_];
    if (navigation == MenuNavigation::Left || navigation == MenuNavigation::Right) {
        if (entry.adjustable && actionAvailable(entry.action)) emit adjusted(entry.action, navigation == MenuNavigation::Left ? -1 : 1);
        else if(pages_.isEmpty())selectSection(1-section_);
        else if(navigation==MenuNavigation::Left)backPage();
        else if(entry.action->menu())activateAction(entry.action);
    } else if (navigation == MenuNavigation::Confirm && entry.action->isEnabled()) activateAction(entry.action);
}
bool GamepadMenu::handleKey(QKeyEvent* event) {
    if(library_&&library_->isVisible())return library_->handleKey(event);
    if(event->type()==QEvent::KeyPress)useNavigation();
    const bool confirm=event->key()==Qt::Key_Return || event->key()==Qt::Key_Enter || event->key()==Qt::Key_Space;
    if(confirm) {
        if(!event->isAutoRepeat())setConfirmPressed(event->type()==QEvent::KeyPress,true);
        return true;
    }
    if (event->type() != QEvent::KeyPress) return true;
    MenuNavigation nav;
    switch (event->key()) {
    case Qt::Key_Up: nav=MenuNavigation::Up; break;
    case Qt::Key_Down: nav=MenuNavigation::Down; break;
    case Qt::Key_Left: nav=MenuNavigation::Left; break;
    case Qt::Key_Right: nav=MenuNavigation::Right; break;
    case Qt::Key_Escape: case Qt::Key_Backspace:
        if (event->isAutoRepeat()) return true;
        nav=MenuNavigation::Back; break;
    case Qt::Key_Tab: if (event->isAutoRepeat()) return true; nav=MenuNavigation::Next; break;
    default: return true;
    }
    navigate(nav); return true;
}
void GamepadMenu::resizeEvent(QResizeEvent*) { clearMousePress();ensureSelection();if(library_)library_->setGeometry(rect()); }
void GamepadMenu::clearMousePress() {
    if(pressedRow_<0 && pressedTab_<0)return;
    pressedRow_=pressedTab_=-1;pressedInside_=false;pressedAction_.clear();pressSource_=PressSource::None;update();
}
void GamepadMenu::cancelPress() { clearMousePress();if(library_)library_->cancelPress(); }
void GamepadMenu::setConfirmPressed(bool pressed, bool keyboard) {
    if(library_&&library_->isVisible()){library_->confirm(pressed,keyboard);return;}
    const auto source=keyboard?PressSource::Keyboard:PressSource::Gamepad;
    if(pressed) {
        useNavigation();
        if(pressSource_==source)return;
        clearMousePress();
        auto* action=selectedAction();
        if(!isVisible() || !isEnabled() || !action || !action->isEnabled())return;
        pressSource_=source;pressedRow_=selected_;pressedInside_=true;pressedAction_=action;update();
    } else if(pressSource_==source) {
        const QPointer<QAction> action=pressedAction_;
        const bool valid=pressedRow_==selected_ && action && action==selectedAction();
        clearMousePress();
        if(valid && isVisible() && isEnabled() && action->isEnabled())activateAction(action);
    }
}
void GamepadMenu::hideEvent(QHideEvent*) { clearPages();clearMousePress();hoveredTab_=-1;unsetCursor();if(library_)library_->hide(); }
void GamepadMenu::mousePressEvent(QMouseEvent* event) {
    usePointer();
    if(event->button()!=Qt::LeftButton || !isEnabled())return;
    clearMousePress();
    const auto point=event->position().toPoint();
    const int tab=tabAt(point),row=rowAt(point);
    if(tab>=0) {pressedTab_=tab;pressedInside_=true;pressSource_=PressSource::Mouse;update();return;}
    if(row<0)return;
    selected_=row;
    auto* action=selectedAction();
    if(action && action->isEnabled()) {pressedRow_=row;pressedAction_=action;pressedInside_=true;pressSource_=PressSource::Mouse;}
    update();
}
void GamepadMenu::mouseReleaseEvent(QMouseEvent* event) {
    if(event->button()!=Qt::LeftButton || pressSource_!=PressSource::Mouse)return;
    const auto point=event->position().toPoint();
    const int tab=pressedTab_, row=pressedRow_;
    const QPointer<QAction> action=pressedAction_;
    clearMousePress();
    if(!isEnabled())return;
    if(tab>=0) {if(tabAt(point)==tab)selectSection(tab);return;}
    if(row<0 || rowAt(point)!=row || !action || !action->isEnabled())return;
    const auto rows=visibleEntries();
    if(row>=rows.size() || rows[row].action!=action)return;
    selected_=row;
    if(rows[row].adjustable && point.x()>rowsRect().right()-int(48*scale()))
        navigate(point.x()<rowsRect().right()-int(25*scale())?MenuNavigation::Left:MenuNavigation::Right, true);
    else navigate(MenuNavigation::Confirm, true);
}
void GamepadMenu::wheelEvent(QWheelEvent* event) {
    usePointer();
    if (event->angleDelta().y()) navigate(event->angleDelta().y()>0 ? MenuNavigation::Up : MenuNavigation::Down, true);
    event->accept();
}
void GamepadMenu::paintEvent(QPaintEvent*) {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    const bool dark = darkTheme();
    const QColor panel = dark ? OsdPalette::panel() : QColor(245,248,251,250);
    const QColor text = dark ? OsdPalette::text() : QColor(23,39,55);
    const QColor muted = dark ? OsdPalette::secondaryText() : QColor(84,105,126);
    const QColor accent = OsdPalette::accent();
    const QColor accentText = dark ? accent : accent.darker(230);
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
    fontSize(16,true); label(QRect(margin,int(20*s),panelRect().width()-2*margin,int(28*s)),QStringLiteral("KEGA REFUSION"),accentText);
    fontSize(26,true); label(QRect(margin,int(57*s),panelRect().width()-2*margin,int(46*s)),
        title_,text);
    fontSize(19,true);
    if(!pages_.isEmpty()){
        QString heading=activePage()?activePage()->title():Localization::text(QStringLiteral("Назад"));heading.remove(QLatin1Char('&'));
        label(QRect(margin,int(119*s),panelRect().width()-2*margin,int(40*s)),heading,accentText);
    }else for(int i=0;i<2;++i) {
        QRect tab(margin+i*(panelRect().width()-2*margin)/2,int(119*s),(panelRect().width()-2*margin)/2,int(40*s));
        if(i==hoveredTab_)p.fillRect(tab, QColor(accent.red(),accent.green(),accent.blue(),dark?28:45));
        if(i==pressedTab_ && pressedInside_)p.fillRect(tab,QColor(accent.red(),accent.green(),accent.blue(),100));
        label(tab,Localization::text(i?QStringLiteral("Система"):QStringLiteral("Игра")),i==section_?accentText:muted);
        if(i==section_) p.fillRect(QRect(tab.x(),tab.bottom()-2,tab.width()-margin,3),accent);
    }
    const auto rows=visibleEntries(); const auto area=rowsRect(); const int count=std::max(1,area.height()/rowHeight());
    for(int n=first_;n<std::min(int(rows.size()),first_+count);++n) {
        const auto& entry=rows[n]; auto* action=entry.action.data(); if(!action)continue;
        QRect row(area.x(),area.y()+(n-first_)*rowHeight(),area.width(),rowHeight()-int(5*s));
        const bool current=n==selected_;
        if(current) {
            const bool pressed=n==pressedRow_ && pressedInside_ && action==pressedAction_;
            p.setPen(QPen(accent,pressed?3:2));
            p.setBrush(pressed?(dark?QColor(52,100,110):QColor(174,222,230)):(dark?QColor(36,61,68):QColor(216,239,242)));
            p.drawRoundedRect(row.adjusted(1,1,-1,-1),7*s,7*s);
        }
        fontSize(21,current);
        QString value=action->text().section(QLatin1Char('\t'),0,0); value.remove(QLatin1Char('&'));
        label(row.adjusted(int(15*s),0,-int(48*s),0),value, actionAvailable(action)?text:muted);
        p.setPen(QPen(actionAvailable(action)?accent:muted,2*s)); p.setBrush(Qt::NoBrush);
        const qreal x=row.right()-25*s, y=row.center().y();
        if(action->isCheckable()) {
            p.drawRoundedRect(QRectF(x-9*s,y-9*s,18*s,18*s),3*s,3*s);
            if(action->isChecked()) { QPainterPath tick; tick.moveTo(x-5*s,y);tick.lineTo(x-1*s,y+4*s);tick.lineTo(x+6*s,y-5*s);p.drawPath(tick); }
        } else if(action->menu()) {
            p.drawLine(QPointF(x-3*s,y-6*s),QPointF(x+3*s,y));p.drawLine(QPointF(x+3*s,y),QPointF(x-3*s,y+6*s));
        } else if(entry.adjustable) {
            p.drawLine(QPointF(x-11*s,y),QPointF(x-6*s,y-5*s));p.drawLine(QPointF(x-11*s,y),QPointF(x-6*s,y+5*s));
            p.drawLine(QPointF(x+11*s,y),QPointF(x+6*s,y-5*s));p.drawLine(QPointF(x+11*s,y),QPointF(x+6*s,y+5*s));
        }
    }
    if(rows.size()>count) {
        const int h=area.height(); p.fillRect(QRect(panelRect().width()-9,area.y(),3,h),muted);
        p.fillRect(QRect(panelRect().width()-9,area.y()+h*first_/rows.size(),3,std::max(6,h*count/int(rows.size()))),accent);
    }
    QString hint=device_;
    if(auto* action=selectedAction()){
        const auto detail=action->property("gamepadHint").toString();
        if(!detail.isEmpty())hint=detail;
        if(!actionAvailable(action)){
            const auto reason=action->property("gamepadDisabledReason").toString();
            hint=reason.isEmpty()?Localization::text(QStringLiteral("Недоступно сейчас")):reason;
        }
    }
    fontSize(15); label(QRect(margin,height()-int(99*s),panelRect().width()-2*margin,int(25*s)),hint,muted);
    const QString accept=confirm_.isEmpty()?QStringLiteral("Enter"):confirm_;
    const QString back=back_.isEmpty()?QStringLiteral("Esc"):back_;
    fontSize(17,true); label(QRect(margin,height()-int(68*s),panelRect().width()-2*margin,int(29*s)),
        Localization::text(QStringLiteral("%1 — выбрать    %2 — назад")).arg(accept,back),text);
    fontSize(14); label(QRect(margin,height()-int(35*s),panelRect().width()-2*margin,int(24*s)),
        Localization::text(pages_.isEmpty()?QStringLiteral("Влево / вправо — изменить или сменить раздел"):QStringLiteral("Влево — назад, вправо — открыть или изменить")),muted);
}
