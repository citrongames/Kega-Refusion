#include "GamepadMenu.h"
#ifdef Q_OS_ANDROID
#include "GameView.h"
#endif
#include "input/InputManager.h"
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
#include <QScopeGuard>
#include <QEventLoop>
#include <QFileInfo>
#include <QDir>
#include <cmath>

namespace {
struct TouchRange {
    double value=0, low=0, high=0, step=0;
    QString title, display;
    bool valid() const { return high>low && step>0 && std::isfinite(high-low); }
    double position() const { return std::clamp((value-low)/(high-low),0.,1.); }
    double at(const QRect& row,int x) const {
        // Leave a finger-sized margin at each end for exact minimum/maximum.
        const int edge=std::min(16,row.width()/8);
        const double t=double(x-row.left()-edge)/std::max(1,row.width()-1-2*edge);
        if(t<=0)return low;
        if(t>=1)return high;
        return std::clamp(low+std::round(t*(high-low)/step)*step,low,high);
    }
};
int touchArrowWidth(const QRect& row) { return std::min(row.width()/4,std::max(48,row.height())); }
}


GamepadMenu::GamepadMenu(QWidget* parent) : QWidget(parent) {
#ifdef Q_OS_ANDROID
    gameView_=qobject_cast<GameView*>(parent);
    if (gameView_) gameView_->setGamepadOverlay(this);
#endif
    setObjectName(QStringLiteral("gamepadMenu"));
    slide_.setParent(this);slide_.setObjectName(QStringLiteral("gamepadMenuSlide"));
    slide_.setDuration(160);slide_.setStartValue(0.0);slide_.setEndValue(1.0);
    slide_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&slide_,&QVariantAnimation::valueChanged,this,[this]{if(isVisible())update();});
    connect(&slide_,&QVariantAnimation::finished,this,[this]{finishSlide();update();});
    backAction_=new QAction(Localization::text(QStringLiteral("Назад")),this);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
#if QT_VERSION >= QT_VERSION_CHECK(6,5,0)
    connect(QGuiApplication::styleHints(), &QStyleHints::colorSchemeChanged, this, [this] {
        if(theme_==Theme::Automatic && isVisible()){update();if(library_)library_->refresh();if(filePicker_)filePicker_->refresh();}
    });
#endif
    setAttribute(Qt::WA_StyledBackground, false);
}
void GamepadMenu::playSound(MenuSound sound) {
    if(!soundsEnabled_ || !isVisible() || !isEnabled())return;
    if(soundClock_.isValid()&&soundClock_.elapsed()<(sound==MenuSound::Move?70:35)&&(sound==MenuSound::Move||lastSound_!=MenuSound::Move))return;
    soundClock_.start();lastSound_=sound;emit soundRequested(sound);
}
void GamepadMenu::configureLibrary(QSettings& settings, const QString& dataPath) {
    if(library_)return;
    settings_=&settings;dataPath_=dataPath;
    library_=new GamepadLibrary(this,settings,dataPath);library_->setGeometry(rect());
    connect(library_,&GamepadLibrary::backRequested,this,[this]{library_->hide();setFocus();});
}
void GamepadMenu::showLibrary() { if(library_){textScroll_.reset();finishSlide();closeFilePicker();cancelPress();library_->setGeometry(rect());library_->open();} }
GamepadLibrary* GamepadMenu::activeBrowser() const {
    if(filePicker_&&filePicker_->isVisible())return filePicker_;
    return library_&&library_->isVisible()?library_:nullptr;
}
void GamepadMenu::closeFilePicker() {
    ++pickerGeneration_;fileSelected_={};if(filePicker_)filePicker_->hide();
}
void GamepadMenu::chooseFile(const QString& title,const QString& directory,const QStringList& suffixes,
                             std::function<bool(const QString&)> selected,bool browseFiles) {
    if(!settings_||!isVisible()||!isEnabled())return;
    textScroll_.reset();finishSlide();cancelPress();
    if(!filePicker_){
        filePicker_=new GamepadLibrary(this,*settings_,dataPath_);
        filePicker_->setObjectName(QStringLiteral("gamepadFilePicker"));
        connect(filePicker_,&GamepadLibrary::backRequested,this,[this]{closeFilePicker();setFocus();});
        connect(filePicker_,&GamepadLibrary::fileSelected,this,[this](const QString& path){
            auto selected=fileSelected_;const auto generation=pickerGeneration_;
            if(selected&&isVisible()&&isEnabled()&&selected(path)&&generation==pickerGeneration_){closeFilePicker();if(isVisible())setFocus();}
        });
    }
    ++pickerGeneration_;fileSelected_=std::move(selected);filePicker_->setGeometry(rect());
    filePicker_->openFilePicker(title,directory,suffixes,browseFiles);
}
void GamepadMenu::dismissPage(QMenu* menu){
    if(std::none_of(pages_.cbegin(),pages_.cend(),[menu](const Page& page){return page.menu==menu;}))return;
    while(activePage() && activePage()!=menu)backPage();
    if(activePage()==menu)backPage();
    finishSlide();update();
}
QString GamepadMenu::inputDialog(const QString& title,const QString& value,int mode,const QStringList& suffixes,bool secret){
    if(!isVisible()||!isEnabled())return {};
    QEventLoop loop;QString result;
    const QString directory=mode==1?QFileInfo(value).absolutePath():mode==3?QDir::homePath():value;
    chooseFile(title,directory,suffixes,[&](const QString& path){result=path.isNull()?QStringLiteral(""):path;loop.quit();return true;},mode!=3);
    if(!filePicker_)return {};
    filePicker_->setPickerMode(mode,mode==1?QFileInfo(value).fileName():value,secret);
    QObject guard;
    connect(filePicker_,&GamepadLibrary::backRequested,&guard,[&]{loop.quit();});
    // Hiding the parent destroys neither picker nor callback; exit the scoped loop explicitly.
    connect(this,&GamepadMenu::pickerCancelled,&guard,[&]{loop.quit();});
    loop.exec();closeFilePicker();return result;
}
void GamepadMenu::setTheme(Theme theme) {
    if(theme_==theme)return;
    theme_=theme;
    if(library_)library_->refresh();
    if(filePicker_)filePicker_->refresh();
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
        if(isVisible()){update();if(library_)library_->refresh();if(filePicker_)filePicker_->refresh();}
    QWidget::changeEvent(event);
}
int GamepadMenu::tabAt(const QPoint& point) const {
    if(firstDepth()!=0)return -1;
    if(point.y()<int(118*scale()) || point.y()>=int(160*scale()) || !panelRect(0).contains(point))return -1;
    return point.x()>=panelRect(0).width()/2?1:0;
}
int GamepadMenu::columnWidth() const {
    if (activePage() && activePage()->property("gamepadRichList").toBool()) return width();
    const int natural=std::min(width(),int(540*scale()));
    return pages_.isEmpty()?natural:std::min(natural,std::max(1,width()/2));
}
int GamepadMenu::firstDepth() const {
    return std::max(0,int(pages_.size())+1-std::max(1,width()/std::max(1,columnWidth())));
}
int GamepadMenu::depthAt(const QPoint& point) const {
    for(int depth=firstDepth();depth<=pages_.size();++depth)if(panelRect(depth).contains(point))return depth;
    return -1;
}
int GamepadMenu::firstAt(int depth) const { if(depth>pages_.size())return departingFirst_;return depth<pages_.size()?pages_[depth].parentFirst:first_; }
int GamepadMenu::selectionAt(int depth) const { if(depth>pages_.size())return departingSelection_;return depth<pages_.size()?pages_[depth].parentSelection:selected_; }
int GamepadMenu::rowAt(const QPoint& point,int depth) const {
    if(depth<0)depth=pages_.size();
    const int bottom=bottomEntry(depth);
    if(bottom>=0&&entryRect(depth,bottom).contains(point))return bottom;
    const auto area=rowsRect(depth);
    if(!area.contains(point))return -1;
    const int offset=point.y()-area.top()+(touchDepth_==depth?touchOffset_:0);
    if(offset%rowHeight(depth)>=rowHeight(depth)-int(5*scale()))return -1;
    const int row=firstAt(depth)+offset/rowHeight(depth);
    const int count=visibleRowCount(depth,area.height());
    return row<visibleEntries(depth).size() && row!=bottom && row<firstAt(depth)+count?row:-1;
}
void GamepadMenu::mouseMoveEvent(QMouseEvent* event) {
    if(!pointerMoved(event->globalPosition().toPoint()))return;
    if(slide_.state()==QAbstractAnimation::Running)return;
    const auto point=event->position().toPoint();
    const int depth=depthAt(point),row=depth>=0?rowAt(point,depth):-1,tab=tabAt(point);
    if(pressSource_==PressSource::Mouse && (pressedRow_>=0 || pressedTab_>=0)) {
        const bool inside=pressedBounds_.contains(point);
        if(inside!=pressedInside_){pressedInside_=inside;update();}
    } else if(depth==pages_.size() && row>=0 && row!=selected_) { clearMousePress();selected_=row;playSound(MenuSound::Move);update(); }
    if(depth!=hoveredDepth_ || row!=hoveredRow_ || tab!=hoveredTab_) {
        hoveredDepth_=depth;hoveredRow_=row;hoveredTab_=tab;update();
    }
}
void GamepadMenu::leaveEvent(QEvent*) {
    if(hoveredTab_>=0 || hoveredDepth_>=0){hoveredTab_=hoveredDepth_=hoveredRow_=-1;update();}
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
void GamepadMenu::restoreFocus() {
    if (auto* browser = activeBrowser()) browser->setFocus();
    else setFocus();
}

void GamepadMenu::useKeyboard() {
    if (keyboardHints_) return;
    keyboardHints_ = true;
    if (isVisible()) update();
    if (library_) library_->refresh();
    if (filePicker_) filePicker_->refresh();
}
void GamepadMenu::useGamepad() {
    if (!keyboardHints_ || confirm_.isEmpty()) return;
    keyboardHints_ = false;
    if (isVisible()) update();
    if (library_) library_->refresh();
    if (filePicker_) filePicker_->refresh();
}
void GamepadMenu::setDeviceHints(const QString& name, const QString& confirm,
                                 const QString& back, const QString& sections) {
    device_ = name;
    confirm_ = confirm;
    back_ = back;
    sections_ = sections;
    keyboardHints_ = confirm.isEmpty();
    if (isVisible()) update();
    if (library_) library_->refresh();
    if (filePicker_) filePicker_->refresh();
}
qreal GamepadMenu::scale() const {
#ifdef Q_OS_ANDROID
    // A short landscape window must still fit a preview, a selectable row
    // and the footer. Qt reports logical pixels, even on a high-DPI phone.
    const qreal minimum=std::min({0.72, height()/510.0, width()/800.0});
#else
    constexpr qreal minimum=0.72;
#endif
    return std::clamp(std::min(height()/720.0,width()/1100.0),minimum,2.5);
}
QRect GamepadMenu::targetPanelRect(int depth) const {
    return QRect((depth-firstDepth())*columnWidth(),0,columnWidth(),height());
}
QRect GamepadMenu::panelRect(int depth) const {
    if(depth<0)depth=pages_.size();
    const QRect target=departing_ && depth>pages_.size()?departingTarget_:targetPanelRect(depth);
    if(slide_.state()!=QAbstractAnimation::Running || depth>=slideFrom_.size())return target;
    const qreal t=slide_.currentValue().toReal();const QRect from=slideFrom_[depth];
    return QRect(qRound(from.x()+(target.x()-from.x())*t),0,
                 qRound(from.width()+(target.width()-from.width())*t),height());
}
int GamepadMenu::paintedFirstDepth() const {
    return slide_.state()==QAbstractAnimation::Running?std::min(slideFirst_,firstDepth()):firstDepth();
}
QVector<QRect> GamepadMenu::columnPositions() const {
    QVector<QRect> result;result.reserve(pages_.size()+1);
    for(int depth=0;depth<=pages_.size();++depth)result.push_back(panelRect(depth));
    return result;
}
void GamepadMenu::finishSlide() {
    const bool changed=slide_.state()==QAbstractAnimation::Running || departing_;
    slide_.stop();slideFrom_.clear();departing_=false;departingMenu_.clear();
    if(changed && isVisible())update();
}
void GamepadMenu::startSlide(QVector<QRect> from,int first) {
    if(!isVisible()){finishSlide();return;}
    slideFrom_=std::move(from);slideFirst_=first;
    if(slideFrom_.size()<=pages_.size()){
        const QRect target=targetPanelRect(pages_.size());
        slideFrom_.push_back(target.translated(target.width(),0));
    }
    slide_.start();
}
int GamepadMenu::rowHeight(int depth) const {
    if(depth<0)depth=pages_.size();
    const auto* page=depth>pages_.size()?departingMenu_.data():depth>0?pages_[depth-1].menu.data():nullptr;
    const int height=int((page&&page->property("gamepadRichList").toBool()?76:52)*scale());
    return touchInterface_?std::max(50,height):height;
}
int GamepadMenu::visibleRowCount(int depth,int viewportHeight) const {
    const int h=rowHeight(depth);
    // Touch scrolling can expose a partial row at both ends of the viewport.
    if(touchInterface_ || touchDepth_==depth) {
        const int offset=touchDepth_==depth?touchOffset_:0;
        return std::max(0,(viewportHeight+offset+h-1)/h);
    }
    return std::max(1,viewportHeight/h);
}
int GamepadMenu::bottomEntry(int depth) const {
    if(depth<0)depth=pages_.size();
    if(depth!=0)return -1;
    const auto rows=visibleEntries(depth);
    return !rows.isEmpty()&&rows.last().action&&rows.last().action->property("gamepadBottom").toBool()?rows.size()-1:-1;
}
QRect GamepadMenu::rowsRect(int depth) const {
    const int m=int(26*scale());
    if(depth<0)depth=pages_.size();
    const bool preview=depth>0&&depth<=pages_.size()&&pages_[depth-1].menu&&pages_[depth-1].menu->property("gamepadHasPreview").toBool();
    auto area=panelRect(depth).adjusted(m,int((preview?322:172)*scale()),-m,-int((touchInterface_?72:114)*scale()));
    if(bottomEntry(depth)>=0)area.setBottom(area.bottom()-rowHeight(depth)-int(14*scale()));
    return area;
}
QRect GamepadMenu::entryRect(int depth,int row) const {
    const auto area=rowsRect(depth);
    const int y=row==bottomEntry(depth)?height()-int(114*scale())-rowHeight(depth):area.y()+(row-firstAt(depth))*rowHeight(depth)-(touchDepth_==depth?touchOffset_:0);
    return QRect(area.x(),y,area.width(),rowHeight(depth)-int(5*scale()));
}
QVector<GamepadMenu::Entry> GamepadMenu::visibleEntries(int depth) const {
    if(depth<0)depth=pages_.size();
    QVector<Entry> rows;
    auto visible=[](QAction* action){return action && action->isVisible() &&
        (!action->property("gamepadHideWhenDisabled").toBool() || action->isEnabled());};
    if(depth>0) {
        rows.push_back({backAction_,0,false});
        if(auto* menu=depth>pages_.size()?departingMenu_.data():pages_[depth-1].menu.data())for(auto* action:menu->actions())
            if(visible(action) && !action->isSeparator() && !qobject_cast<QWidgetAction*>(action))
                rows.push_back({action,0,action->property("gamepadAdjustable").toBool()});
    }else for(const auto& entry:entries_)
        if(entry.section==section_ && visible(entry.action))rows.push_back(entry);
    return rows;
}
QMenu* GamepadMenu::activePage() const { return pages_.isEmpty()?nullptr:pages_.last().menu.data(); }
void GamepadMenu::openPage(QMenu* menu) {
    endTouchScroll();
    if(!menu || !menu->isEnabled() || pages_.size()>=8)return;
    for(const auto& page:pages_)if(page.menu==menu)return;
    // Retarget from the currently displayed columns, including an unfinished slide.
    const auto positions=columnPositions();const int first=paintedFirstDepth();finishSlide();
    clearMousePress();hoveredTab_=hoveredDepth_=hoveredRow_=-1;
    pages_.push_back({menu,selected_,first_});
    const int initialSelection=menu->property("gamepadDefaultBack").toBool()?0:1;
    menu->installEventFilter(this);selected_=initialSelection;first_=0;
    emit pageOpened(menu);
    // Dynamic pages may remove/reinsert their actions while opening.
    if(activePage()==menu)selected_=initialSelection;
    ensureSelection();startSlide(positions,first);update();
}
void GamepadMenu::clearPages() {
    touchDepth_=-1;touchOffset_=0;
    finishSlide();
    for(const auto& page:pages_)if(page.menu){page.menu->removeEventFilter(this);emit pageClosed(page.menu);}
    pages_.clear();
}
bool GamepadMenu::backPage() {
    endTouchScroll();
    if(pages_.isEmpty())return false;
    const auto positions=columnPositions();const int first=paintedFirstDepth();finishSlide();
    departing_=true;departingMenu_=activePage();departingFirst_=first_;departingSelection_=selected_;
    clearMousePress();const auto page=pages_.takeLast();
    if(page.menu){page.menu->removeEventFilter(this);emit pageClosed(page.menu);}
    selected_=page.parentSelection;first_=page.parentFirst;
    const auto old=positions.last();departingTarget_=targetPanelRect(pages_.size()+1);
    departingTarget_.moveLeft(std::max(departingTarget_.x(),old.x()+old.width()));
    ensureSelection();startSlide(positions,first);update();return true;
}
void GamepadMenu::refreshPage(){clearMousePress();ensureSelection();if(isVisible())update();}
bool GamepadMenu::eventFilter(QObject* object,QEvent* event) {
    if(object->property("gamepadRebuilding").toBool())return QWidget::eventFilter(object,event);
    const bool pageObject=std::any_of(pages_.cbegin(),pages_.cend(),[object](const Page& page){return page.menu==object;});
    if(pageObject && (event->type()==QEvent::ActionAdded ||
       event->type()==QEvent::ActionRemoved || event->type()==QEvent::ActionChanged)) {
        // QAction is shared with the desktop menu. No polling or second state model.
        ensureSelection();if(isVisible())update();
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
bool GamepadMenu::hasSubmenu(const QAction* action) {
    return action && (action->menu() || action->property("gamepadOpensPage").toBool());
}
QString GamepadMenu::actionCaption(const QAction* action) {
    QString text=action->text().section(QLatin1Char('\t'),0,0);if(!action->property("gamepadLiteralText").toBool())text.remove(QLatin1Char('&'));
    if(hasSubmenu(action) && !action->property("gamepadModelIndex").isValid()) {
        if(text.endsWith(QChar(0x2026)))text.chop(1);
        else if(text.endsWith("..."))text.chop(3);
    } else if(!hasSubmenu(action) && action->property("gamepadOpensDialog").toBool() &&
              !text.endsWith(QChar(0x2026)) && !text.endsWith("..."))text+=QChar(0x2026);
    return text;
}
void GamepadMenu::openActionPage(QAction* action) {
    if(!action||!action->menu())return;
    if(action->property("gamepadModelIndex").isValid()){
        action->menu()->setProperty("gamepadModelIndex",action->property("gamepadModelIndex"));
        action->menu()->setTitle(action->text());
    }
    openPage(action->menu());
}
QList<QAction*> GamepadMenu::visiblePageActions(QMenu* menu) const {
    QList<QAction*> result;
    if(activePage()!=menu)return result;
    const auto rows=visibleEntries();const int count=visibleRowCount(pages_.size(),rowsRect().height());
    for(int i=first_;i<std::min(int(rows.size()),first_+count);++i)if(rows[i].action)result<<rows[i].action;
    return result;
}
void GamepadMenu::activateAction(QAction* action) {
    if(!actionAvailable(action))return;
    if(action==backAction_){playSound(MenuSound::Back);backPage();return;}
    playSound(MenuSound::Confirm);
    if(action->menu()&&!action->property("gamepadToggleOnConfirm").toBool())openActionPage(action);else emit activated(action);
}
void GamepadMenu::ensureSelection() {
    for(int depth=0;depth<=pages_.size();++depth){
        const auto rows=visibleEntries(depth);
        int& selected=depth<pages_.size()?pages_[depth].parentSelection:selected_;
        int& first=depth<pages_.size()?pages_[depth].parentFirst:first_;
        selected=std::clamp(selected,0,std::max(0,int(rows.size())-1));
        const int count=std::max(1,rowsRect(depth).height()/rowHeight(depth));
        const int bottom=bottomEntry(depth),ordinary=rows.size()-(bottom>=0?1:0);
        first=std::clamp(first,0,std::max(0,ordinary-count));
        if(selected!=bottom && depth!=touchDepth_){
            if(selected<first)first=selected;
            if(selected>=first+count)first=selected-count+1;
        }
    }
    // Background text/icon changes do not cancel a press. Cancel only when its
    // actual target becomes unavailable or moves, never activate a replacement.
    if(pressedRow_>=0){
        const auto rows=visibleEntries();
        if(!pressedAction_ || !actionAvailable(pressedAction_) || pressedRow_>=rows.size() ||
           rows[pressedRow_].action!=pressedAction_ ||
           (pressSource_==PressSource::Mouse && entryRect(pages_.size(),pressedRow_)!=pressedBounds_))clearMousePress();
    }
    textScroll_.resetIfDifferent(reinterpret_cast<quintptr>(selectedAction()));
    const int count=visibleRowCount(pages_.size(),rowsRect().height());
    if(viewportMenu_!=activePage()||viewportFirst_!=first_||viewportCount_!=count){
        viewportMenu_=activePage();viewportFirst_=first_;viewportCount_=count;
        if(viewportMenu_)emit pageViewportChanged(viewportMenu_);
    }
}
QAction* GamepadMenu::selectedAction() const {
    const auto rows=visibleEntries(); return selected_ < rows.size() ? rows[selected_].action.data() : nullptr;
}
void GamepadMenu::resetSelection() {
    closeFilePicker();clearPages();if(library_)library_->hide();section_=0;selected_=first_=0;
    if(title_.isEmpty()){
        const auto rows=visibleEntries();
        for(int i=0;i<rows.size();++i)if(rows[i].action&&rows[i].action->property("gamepadEmptyDefault").toBool()){selected_=i;break;}
    }
    ensureSelection();update();
}
void GamepadMenu::selectSection(int section) { clearPages();section_=section; selected_=first_=0; ensureSelection(); update(); }
void GamepadMenu::usePointer() {
    if(touchInterface_) useKeyboard(); // Clear gamepad prompts when a finger takes over.
    if(cursor().shape()!=Qt::ArrowCursor)setCursor(Qt::ArrowCursor);
}
bool GamepadMenu::pointerMoved(const QPoint& point) {
    if(cursor().shape()==Qt::BlankCursor && point==hiddenPointerPosition_)return false;
    usePointer();return true;
}
void GamepadMenu::useNavigation() { if(cursor().shape()!=Qt::BlankCursor){hiddenPointerPosition_=QCursor::pos();setCursor(Qt::BlankCursor);} }
void GamepadMenu::navigate(MenuNavigation navigation, bool pointer) {
    if (!isVisible() || !isEnabled()) return;
    endTouchScroll();
    if(!pointer)useNavigation();
    if(auto* browser=activeBrowser()){browser->navigate(navigation);return;}
    clearMousePress();
    if(hoveredTab_>=0 || hoveredDepth_>=0){hoveredTab_=hoveredDepth_=hoveredRow_=-1;update();}
    const auto rows = visibleEntries();
    if (navigation == MenuNavigation::Back) { playSound(MenuSound::Back);if(backPage())return; emit backRequested(); return; }
    const auto* oldAction=selectedAction();const auto* oldPage=activePage();const int oldSection=section_;
    auto navigationSound=qScopeGuard([&]{
        if(navigation!=MenuNavigation::Confirm && (selectedAction()!=oldAction || activePage()!=oldPage || section_!=oldSection))playSound(MenuSound::Move);
    });
    if (navigation == MenuNavigation::Previous || navigation == MenuNavigation::Next) { if(pages_.isEmpty())selectSection(1-section_); return; }
    if (rows.isEmpty()) return;
    if (navigation == MenuNavigation::Up || navigation == MenuNavigation::Down) {
        selected_ = (selected_ + (navigation == MenuNavigation::Up ? -1 : 1) + rows.size()) % rows.size();
        ensureSelection(); update(); return;
    }
    auto entry = rows[selected_];
    if (navigation == MenuNavigation::Left || navigation == MenuNavigation::Right) {
        if (entry.adjustable && actionAvailable(entry.action)) {playSound(MenuSound::Move);emit adjusted(entry.action, navigation == MenuNavigation::Left ? -1 : 1);}
        else if(navigation==MenuNavigation::Right && hasSubmenu(entry.action)) {
            if(entry.action->menu())openActionPage(entry.action);else activateAction(entry.action);
        }
        else if(pages_.isEmpty())selectSection(1-section_);
        else if(navigation==MenuNavigation::Left){playSound(MenuSound::Back);backPage();}
        else if(entry.action->menu())activateAction(entry.action);
    } else if (navigation == MenuNavigation::Confirm && entry.action->isEnabled()) activateAction(entry.action);
}
bool GamepadMenu::handleKey(QKeyEvent* event) {
    if(event->type()==QEvent::KeyPress)useKeyboard();
    if(interceptKey(event))return true;
    if(auto* browser=activeBrowser())return browser->handleKey(event);
    if(event->type()==QEvent::KeyPress)useNavigation();
    const int action=keyNavigation(*event);
    if(action==int(MenuNavigation::Confirm) || (event->type()==QEvent::KeyRelease && event->key()==confirmPhysicalKey_)) {
        if(!event->isAutoRepeat()){
            confirmPhysicalKey_=event->type()==QEvent::KeyPress?event->key():0;
            setConfirmPressed(event->type()==QEvent::KeyPress,true);
        }
        return true;
    }
    if(event->type()==QEvent::KeyPress && action>=0 && (!event->isAutoRepeat()||action<4))navigate(MenuNavigation(action));
    return true;
}
void GamepadMenu::resizeEvent(QResizeEvent*) { finishSlide();clearMousePress();ensureSelection();if(library_)library_->setGeometry(rect());if(filePicker_)filePicker_->setGeometry(rect()); }
void GamepadMenu::clearMousePress() {
    if(pressedRow_<0 && pressedTab_<0)return;
    pressedRow_=pressedTab_=-1;pressedBounds_={};pressedInside_=false;pressedAction_.clear();pressSource_=PressSource::None;update();
}
void GamepadMenu::cancelPress() { clearMousePress();if(library_)library_->cancelPress();if(filePicker_)filePicker_->cancelPress(); }
void GamepadMenu::setConfirmPressed(bool pressed, bool keyboard) {
    endTouchScroll();
    if(auto* browser=activeBrowser()){browser->confirm(pressed,keyboard);return;}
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
void GamepadMenu::hideEvent(QHideEvent*) { emit pickerCancelled();closeFilePicker();clearPages();clearMousePress();hoveredTab_=hoveredDepth_=hoveredRow_=-1;unsetCursor();if(library_)library_->hide(); }
void GamepadMenu::setTouchRange(QAction* action,double value,double low,double high,double step,
                                const QString& title,const QString& display) {
    if(!touchInterface_)return;
    action->setProperty("touchRange",QVariant::fromValue(TouchRange{value,low,high,step,title,
        display.isEmpty()?QString::number(value,'g',6):display}));
}

bool GamepadMenu::touchAdjust(QPoint start,int x) {
    if(!touchInterface_ || !isVisible() || !isEnabled() || activeBrowser() ||
       slide_.state()==QAbstractAnimation::Running || depthAt(start)!=pages_.size())return false;
    const int row=rowAt(start);
    if(row<0)return false;
    const auto entry=visibleEntries().at(row);
    if(!entry.adjustable || !entry.action)return false;
    const auto range=entry.action->property("touchRange").value<TouchRange>();
    if(!range.valid())return false;
    if(actionAvailable(entry.action)) {
        const double value=range.at(entryRect(pages_.size(),row),x);
        if(value!=range.value)emit touchValueChanged(entry.action,value);
    }
    return true;
}

void GamepadMenu::touchTap(QPoint start,QPoint end) {
    if (!isVisible() || !isEnabled() || activeBrowser() || slide_.state()==QAbstractAnimation::Running) return;
    if (depthAt(start)<0 && depthAt(end)<0 && !title_.isEmpty()) {
        playSound(MenuSound::Back);
        emit backRequested();
        return;
    }
    if(touchAdjust(start,end.x()))return;
    QMouseEvent down(QEvent::MouseButtonPress,start,mapToGlobal(start),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    mousePressEvent(&down);
    QMouseEvent up(QEvent::MouseButtonRelease,end,mapToGlobal(end),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    mouseReleaseEvent(&up);
}

void GamepadMenu::endTouchScroll() {
    if (touchDepth_<0) return;
    const int depth=touchDepth_;
    touchDepth_=-1; touchOffset_=0;
    if (depth<=pages_.size()) {
        const int first=firstAt(depth);
        const int count=std::max(1,rowsRect(depth).height()/rowHeight(depth));
        int& selected=depth<pages_.size()?pages_[depth].parentSelection:selected_;
        selected=std::clamp(selected,first,first+count-1);
        ensureSelection();
    }
    update();
}

bool GamepadMenu::touchScroll(QPoint origin,int pixels) {
    if (!isVisible() || !isEnabled() || activeBrowser()) return false;
    const int depth=depthAt(origin);
    if(depth<0) return false;
    if(touchDepth_!=depth) endTouchScroll();
    const int h=rowHeight(depth);
    const int count=std::max(1,rowsRect(depth).height()/h);
    const int ordinary=visibleEntries(depth).size()-(bottomEntry(depth)>=0?1:0);
    if(ordinary<=count)return false;
    int& first=depth<pages_.size()?pages_[depth].parentFirst:first_;
    const int limit=touchInterface_?ordinary*h-rowsRect(depth).height():(ordinary-count)*h;
    const int offset=std::clamp(first*h+touchOffset_+pixels,0,limit);
    if(offset==first*h+touchOffset_)return false;
    clearMousePress();
    hoveredTab_=hoveredDepth_=hoveredRow_=-1;
    touchDepth_=depth;
    touchOffset_=offset%h;
    first=offset/h;
    ensureSelection();
    update();
    return true;
}

void GamepadMenu::mousePressEvent(QMouseEvent* event) {
    usePointer();
    if(event->button()!=Qt::LeftButton || !isEnabled() || slide_.state()==QAbstractAnimation::Running)return;
    clearMousePress();
    const auto point=event->position().toPoint();
    const int tab=tabAt(point),depth=depthAt(point),row=depth>=0?rowAt(point,depth):-1;
    if(tab>=0) {pressedTab_=tab;pressedBounds_=QRect(tab*panelRect(0).width()/2,int(118*scale()),panelRect(0).width()/2,int(42*scale()));pressedInside_=true;pressSource_=PressSource::Mouse;update();return;}
    if(row<0)return;
    const QRect bounds=entryRect(depth,row);
    endTouchScroll();
    while(pages_.size()>depth)backPage();
    finishSlide();selected_=row;ensureSelection();
    auto* action=selectedAction();
    if(action && action->isEnabled()) {pressedRow_=row;pressedBounds_=bounds;pressedAction_=action;pressedInside_=true;pressSource_=PressSource::Mouse;}
    update();
}
void GamepadMenu::mouseReleaseEvent(QMouseEvent* event) {
    if(event->button()!=Qt::LeftButton || pressSource_!=PressSource::Mouse)return;
    const auto point=event->position().toPoint();
    const int tab=pressedTab_, row=pressedRow_;
    const QPointer<QAction> action=pressedAction_;
    const QRect bounds=pressedBounds_;
    clearMousePress();
    if(!isEnabled())return;
    if(tab>=0) {if(tabAt(point)==tab&&tab!=section_){selectSection(tab);playSound(MenuSound::Move);}return;}
    if(row<0 || !bounds.contains(point) || !action || !action->isEnabled())return;
    const auto rows=visibleEntries();
    if(row>=rows.size() || rows[row].action!=action)return;
    selected_=row;
    if(touchInterface_ && rows[row].adjustable) {
        const int side=touchArrowWidth(bounds);
        const auto range=action->property("touchRange").value<TouchRange>();
        if(range.valid())emit touchValueChanged(action,range.at(bounds,point.x()));
        else if(point.x()>bounds.right()-side)navigate(MenuNavigation::Right,true);
        else if(point.x()>bounds.right()-2*side)navigate(MenuNavigation::Left,true);
        else navigate(MenuNavigation::Confirm,true);
    } else if(touchInterface_ && action->property("gamepadToggleOnConfirm").toBool() &&
              point.x()>bounds.right()-touchArrowWidth(bounds))navigate(MenuNavigation::Right,true);
    else if(rows[row].adjustable && point.x()>rowsRect().right()-int(48*scale()))
        navigate(point.x()<rowsRect().right()-int(25*scale())?MenuNavigation::Left:MenuNavigation::Right, true);
    else navigate(MenuNavigation::Confirm, true);
}
void GamepadMenu::wheelEvent(QWheelEvent* event) {
    usePointer();finishSlide();
    const int depth=depthAt(event->position().toPoint());
    if(depth>=0)while(pages_.size()>depth)backPage();
    finishSlide();
    if (event->angleDelta().y()) navigate(event->angleDelta().y()>0 ? MenuNavigation::Up : MenuNavigation::Down, true);
    event->accept();
}
#ifdef Q_OS_ANDROID
bool GamepadMenu::usesGameSurface() const {
    return gameView_ && gameView_->drawsGamepadOverlay();
}
void GamepadMenu::update() {
    if (usesGameSurface()) gameView_->refreshOverlay();
    else QWidget::update();
}
void GamepadMenu::paintOverlay(QPainter& painter) {
    if (auto* browser=activeBrowser()) browser->paintPage(painter);
    else paintMenu(painter);
}
#endif
void GamepadMenu::paintEvent(QPaintEvent*) {
#ifdef Q_OS_ANDROID
    if (usesGameSurface()) { update(); return; }
#endif
    QPainter painter(this);
    paintMenu(painter);
}
void GamepadMenu::paintMenu(QPainter& p) {
    textScroll_.beginPaint();const auto scrollPaint=qScopeGuard([this]{textScroll_.endPaint();});
    p.setRenderHint(QPainter::Antialiasing);
    const bool dark = darkTheme();
    const QColor panel = dark ? OsdPalette::panel() : QColor(245,248,251,250);
    const QColor text = dark ? OsdPalette::text() : QColor(23,39,55);
    const QColor muted = dark ? OsdPalette::secondaryText() : QColor(84,105,126);
    const QColor accent = dark ? OsdPalette::accent() : OsdPalette::lightAccent();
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
    p.fillRect(rect(), QColor(0,0,0,65));
    const qreal s=scale(); const int margin=int(26*s);
    auto fontSize = [&](int pixels, bool bold=false) { QFont f=font(); f.setPixelSize(int(pixels*s)); f.setBold(bold); p.setFont(f); };
    auto label = [&](QRect rect, const QString& value, QColor color) {
        p.setPen(color); p.drawText(rect, Qt::AlignVCenter|Qt::AlignLeft, p.fontMetrics().elidedText(value, Qt::ElideRight, rect.width()));
    };
    for(int depth=paintedFirstDepth();depth<=pages_.size()+(departing_?1:0);++depth){
        const QRect column=panelRect(depth);const bool active=depth==pages_.size();
        if(!column.intersects(rect()))continue;
        p.save();p.setClipRect(column);
        p.fillRect(column,panel);
        if(depth>firstDepth())p.fillRect(QRect(column.left(),0,1,height()),OsdPalette::border());
        if(depth==firstDepth()){
        fontSize(16,true); label(QRect(column.x()+margin,int(20*s),column.width()-2*margin,int(28*s)),QStringLiteral("KEGA REFUSION"),accent);
        fontSize(26,true); label(QRect(column.x()+margin,int(57*s),column.width()-2*margin,int(46*s)),
            title_.isEmpty()?Localization::text(QStringLiteral("Игра не загружена")):title_,text);
        }
        fontSize(19,true);
        if(depth>0){
            auto* page=depth>pages_.size()?departingMenu_.data():pages_[depth-1].menu.data();
            QString heading=page?page->property("gamepadHeading").toString():QString();
            if(heading.isEmpty())heading=page?page->title():Localization::text(QStringLiteral("Назад"));
            if(!page || !page->menuAction()->property("gamepadLiteralText").toBool())heading.remove(QLatin1Char('&'));
            label(QRect(column.x()+margin,int(119*s),column.width()-2*margin,int(40*s)),heading,accent);
        }else for(int i=0;i<2;++i) {
            QRect tab(column.x()+margin+i*(column.width()-2*margin)/2,int(119*s),(column.width()-2*margin)/2,int(40*s));
            if(i==hoveredTab_)p.fillRect(tab, QColor(accent.red(),accent.green(),accent.blue(),dark?28:45));
            if(i==pressedTab_ && pressedInside_)p.fillRect(tab,QColor(accent.red(),accent.green(),accent.blue(),100));
            label(tab,Localization::text(i?QStringLiteral("Система"):QStringLiteral("Игра")),i==section_?accent:muted);
            if(i==section_) p.fillRect(QRect(tab.x(),tab.bottom()-2,tab.width()-margin,3),accent);
        }
        if(depth>0&&depth<=pages_.size()&&pages_[depth-1].menu&&pages_[depth-1].menu->property("gamepadHasPreview").toBool()){
            const QRect preview(column.x()+margin,int(169*s),column.width()-2*margin,int(138*s));
            const auto path=pages_[depth-1].menu->property("previewPath").toString();
            const auto* image=library_?library_->catalog()->image(path):nullptr;
            if(image&&!image->isNull()){const auto size=image->size().scaled(preview.size(),Qt::KeepAspectRatio);p.drawImage(QRect(preview.center()-QPoint(size.width()/2,size.height()/2),size),*image);}
            else {fontSize(17);label(preview,Localization::text(QStringLiteral("Нет изображения сохранения")),muted);}
        }
        if(depth>0&&depth<=pages_.size()&&pages_[depth-1].menu){
            const QString body=pages_[depth-1].menu->property("gamepadBody").toString();
            if(!body.isEmpty()){fontSize(18);p.setPen(text);p.drawText(QRect(column.x()+margin,int(235*s),column.width()-2*margin,height()-int(350*s)),Qt::TextWordWrap|Qt::AlignTop,body);}
        }
        const auto rows=visibleEntries(depth); const auto area=rowsRect(depth);
        const int first=firstAt(depth),selected=selectionAt(depth); const int count=std::max(1,area.height()/rowHeight(depth));
        const int bottom=bottomEntry(depth),ordinary=rows.size()-(bottom>=0?1:0);
        const bool dragging=touchDepth_==depth;
        const int end=std::min(ordinary,first+visibleRowCount(depth,area.height()));
        const bool clipRows=touchInterface_ || dragging;
        if(clipRows){p.save();p.setClipRect(area,Qt::IntersectClip);}
        for(int index=first;index<end+(bottom>=0?1:0);++index) {
            if(index==end && clipRows)p.restore(); // The pinned action is outside the scroll area.
            const int n=index==end?bottom:index;
            const auto& entry=rows[n]; auto* action=entry.action.data(); if(!action)continue;
            QRect row=entryRect(depth,n);
            const bool current=!dragging && n==selected;
            const bool hover=hoveredDepth_==depth && hoveredRow_==n;
            if(current || hover) {
                const bool pressed=active && n==pressedRow_ && pressedInside_ && action==pressedAction_;
                p.setPen(QPen(active || hover?accent:OsdPalette::border(),pressed?3:2));
                p.setBrush(pressed?(dark?QColor(52,100,110):QColor(174,222,230)):(dark?QColor(36,61,68):QColor(216,239,242)));
                p.drawRoundedRect(row.adjusted(1,1,-1,-1),7*s,7*s);
            }
            fontSize(touchInterface_?23:21,current && active);
            const QString value=actionCaption(action);
            const bool submenu=hasSubmenu(action);
            const bool back=action==backAction_;
            const bool available=action->property("gamepadInformation").toBool() || (active?actionAvailable(action):action->isEnabled());
            const auto subtitle=action->property("gamepadSubtitle").toString();
            int inset=int((back?45:15)*s);
            if(!action->icon().isNull()){
                const int size=int(52*s);action->icon().paint(&p,QRect(row.x()+inset,row.center().y()-size/2,size,size));inset+=size+int(14*s);
            }
            const auto range=touchInterface_ && entry.adjustable ? action->property("touchRange").value<TouchRange>() : TouchRange{};
            const bool slider=range.valid();
            const bool arrows=touchInterface_ && entry.adjustable && !slider;
            const int side=touchArrowWidth(row);
            if(slider) {
                // Clip one full-size rounded fill so the moving edge stays flat.
                const QRectF face=row.adjusted(1,1,-1,-1);
                const qreal radius=7*s;
                p.save();
                p.setPen(Qt::NoPen);
                if(!current && !hover) {
                    QColor base=muted;
                    base.setAlpha(dark?24:19);
                    p.setBrush(base);
                    p.drawRoundedRect(face,radius,radius);
                }
                QColor fill=available?accent:muted;
                fill.setAlpha(available?(dark?64:49):24);
                p.setBrush(fill);
                p.setClipRect(QRectF(face.left(),face.top(),face.width()*range.position(),face.height()),Qt::IntersectClip);
                p.drawRoundedRect(face,radius,radius);
                p.restore();
            }
            const bool touchSubmenu=touchInterface_ && submenu && !entry.adjustable;
            const int trailing=slider?inset:arrows?2*side+4:
                touchSubmenu?side+int((action->isCheckable()?28:0)*s):int((submenu && action->isCheckable()?78:48)*s);
            QRect caption=row.adjusted(inset,0,-trailing,0);
            if(!subtitle.isEmpty())caption.setHeight(int(35*s));
            const bool scrollCaption=current && active && !activeBrowser() && hoveredTab_<0 &&
                (hoveredDepth_<0 || (hoveredDepth_==depth && hoveredRow_==n)) &&
                slide_.state()!=QAbstractAnimation::Running;
            const auto& title=slider&&!range.title.isEmpty()?range.title:value;
            if(slider) {
                const int width=std::min(caption.width()/2,p.fontMetrics().horizontalAdvance(range.display)+2);
                p.setPen(available?text:muted);
                p.drawText(caption,Qt::AlignVCenter|Qt::AlignRight,
                           p.fontMetrics().elidedText(range.display,Qt::ElideMiddle,width));
                caption.adjust(0,0,-width-int(14*s),0);
            }
            if(!textScroll_.draw(p,caption,title,available?text:muted,scrollCaption,reinterpret_cast<quintptr>(action)))
                label(caption,title,available?text:muted);
            if(!subtitle.isEmpty()){
                fontSize(16);label(row.adjusted(inset,int(35*s),-trailing,0),subtitle,muted);
            }
            if(back){
                p.setPen(QPen(text,2*s));const QPointF c(row.left()+24*s,row.center().y());
                p.drawLine(c+QPointF(7*s,0),c+QPointF(-6*s,0));
                p.drawLine(c+QPointF(-6*s,0),c+QPointF(0,-6*s));
                p.drawLine(c+QPointF(-6*s,0),c+QPointF(0,6*s));
            }
            p.setPen(QPen(available?accent:muted,2*s)); p.setBrush(Qt::NoBrush);
            const qreal x=row.right()-(touchSubmenu?side/2.:25*s), y=row.center().y();
            if(action->isCheckable()) {
                const qreal checkX=x-(submenu?28*s:0);
                p.drawRoundedRect(QRectF(checkX-9*s,y-9*s,18*s,18*s),3*s,3*s);
                if(action->isChecked()) { QPainterPath tick; tick.moveTo(checkX-5*s,y);tick.lineTo(checkX-1*s,y+4*s);tick.lineTo(checkX+6*s,y-5*s);p.drawPath(tick); }
            } else if(!touchInterface_ && entry.adjustable && !slider) {
                p.drawLine(QPointF(x-11*s,y),QPointF(x-6*s,y-5*s));p.drawLine(QPointF(x-11*s,y),QPointF(x-6*s,y+5*s));
                p.drawLine(QPointF(x+11*s,y),QPointF(x+6*s,y-5*s));p.drawLine(QPointF(x+11*s,y),QPointF(x+6*s,y+5*s));
            }
            if(touchSubmenu || (arrows && !action->isCheckable())) {
                p.setPen(QPen(available?accent:muted,std::max(2.,2.5*s),Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
                const qreal d=std::max(6.,8*s);
                auto chevron=[&](qreal cx,int sign) {
                    p.drawPolyline(QPolygonF{QPointF(cx-sign*d*.5,y-d),QPointF(cx+sign*d*.5,y),QPointF(cx-sign*d*.5,y+d)});
                };
                if(arrows)chevron(row.right()-1.5*side,-1);
                chevron(row.right()-0.5*side,1);
            } else if(submenu && !entry.adjustable) {
                p.drawLine(QPointF(x-3*s,y-6*s),QPointF(x+3*s,y));p.drawLine(QPointF(x+3*s,y),QPointF(x-3*s,y+6*s));
            }
        }
        if(clipRows && bottom<0)p.restore();
        if(ordinary>count) {
            const int h=area.height(); p.fillRect(QRect(column.right()-8,area.y(),3,h),muted);
            const int step=rowHeight(depth);
            const int extent=ordinary*step;
            const int offset=first*step+(dragging?touchOffset_:0);
            const int viewport=touchInterface_?h:count*step;
            const int thumb=std::max(6,h*viewport/extent);
            const int top=std::clamp(offset,0,extent-viewport)*(h-thumb)/(extent-viewport);
            p.fillRect(QRect(column.right()-8,area.y()+top,3,thumb),accent);
        }
        p.restore();
    }
    const QRect column=panelRect();
    QString hint=activePage()?activePage()->property("gamepadHint").toString():QString();
    if(hint.isEmpty()&&!keyboardHints_)hint=device_;
    if(auto* action=selectedAction(); action && touchDepth_!=pages_.size()){
        const auto detail=action->property("gamepadHint").toString();
        if(!detail.isEmpty())hint=detail;
        if(!actionAvailable(action)&&!action->property("gamepadInformation").toBool()){
            const auto reason=action->property("gamepadDisabledReason").toString();
            hint=reason.isEmpty()?Localization::text(QStringLiteral("Недоступно сейчас")):reason;
        }
    }
    fontSize(15); label(QRect(column.x()+margin,height()-int((touchInterface_?64:99)*s),column.width()-2*margin,int(25*s)),hint.simplified(),muted);
    if(!showControlHints())return;
    const QString accept=confirmLabel();
    const QString back=backLabel();
    const bool information=selectedAction() && selectedAction()->property("gamepadInformation").toBool();
    fontSize(17,true); label(QRect(column.x()+margin,height()-int((touchInterface_?34:68)*s),column.width()-2*margin,int(29*s)),
        information?Localization::text(QStringLiteral("Вверх / вниз — прокрутка    %1 — назад")).arg(back):
        Localization::text(QStringLiteral("%1 — выбрать    %2 — назад")).arg(accept,back),text);
    if(!information && !touchInterface_){fontSize(14); label(QRect(column.x()+margin,height()-int(35*s),column.width()-2*margin,int(24*s)),
        Localization::text(pages_.isEmpty()?QStringLiteral("Влево / вправо — изменить или сменить раздел"):QStringLiteral("Влево — назад, вправо — открыть или изменить")),muted);}
}

void GamepadMenu::setInputManager(InputManager* input){
    input_=input;
    connect(input,&InputManager::menuBindingsChanged,this,[this]{cancelPress();update();if(library_)library_->refresh();if(filePicker_)filePicker_->refresh();});
}
int GamepadMenu::keyNavigation(const QKeyEvent& event)const{return input_?input_->menuKeyAction(event):InputManager::defaultMenuKeyAction(event);}
QString GamepadMenu::confirmLabel()const{return keyboardHints_||confirm_.isEmpty()?(input_?input_->menuKeyLabel(0):QStringLiteral("Enter")):confirm_;}
QString GamepadMenu::backLabel()const{return keyboardHints_||back_.isEmpty()?(input_?input_->menuKeyLabel(8):QStringLiteral("Esc")):back_;}
QString GamepadMenu::sectionLabel()const{return keyboardHints_?(input_?input_->menuKeyLabel(9)+QStringLiteral(" / ")+input_->menuKeyLabel(11):QStringLiteral("Tab")):sections_;}
