#include "AndroidPad.h"
#include "AndroidStorage.h"
#include <QEventLoop>
#include "TouchLayout.h"
#include "TouchFrame.h"
#include "TouchPointer.h"
#include "ui/GameView.h"
#include "ui/GamepadMenu.h"
#include "ui/GamepadLibrary.h"
#include <QMouseEvent>
#include "input/InputManager.h"
#include "i18n/Localization.h"

#include <QApplication>
#include <QActionGroup>
#include <QJniEnvironment>
#include <QJniObject>
#include <QMenu>
#include <QPainter>
#include <QSettings>
#include <QTouchEvent>
#include <SDL.h>
#include <array>
#include <cmath>

namespace {
constexpr auto activity = "io/github/citrongames/kegarefusion/KegaActivity";
// Android callbacks arrive on the UI/provider threads. SDL, widgets and
// mappings all remain on the Qt GUI thread.
AndroidPad* receiver = nullptr;
void JNICALL inputEvent(JNIEnv*,jclass,jint id,jint control,jint value,jstring name) {
    const QString label = name ? QJniObject(name).toString() : QString();
    QMetaObject::invokeMethod(qApp,[=]{
        if (receiver) receiver->deviceEvent(id,control,value,label);
    },Qt::QueuedConnection);
}
void JNICALL gameTouchEvent(JNIEnv* env,jclass,jint generation,jint action,jint changed,jint count,jfloatArray data) {
    TouchFrame frame;
    frame.action=action;
    frame.changed=changed;
    if (count>0 && count<=32 && changed>=0 && changed<count) {
        frame.count=count;
        env->GetFloatArrayRegion(data,0,count*3,frame.points.data());
    }
    QMetaObject::invokeMethod(qApp,[generation,frame]{
        if (receiver) receiver->gameTouch(generation,frame);
    },Qt::QueuedConnection);
}
void JNICALL backEvent(JNIEnv*,jclass) {
    QMetaObject::invokeMethod(qApp,[]{
        if (receiver) receiver->systemBack();
    },Qt::QueuedConnection);
}
void JNICALL documentEvent(JNIEnv*,jclass,jstring value,jstring displayName,jboolean tree) {
    const QString uri = QJniObject(value).toString(), name = QJniObject(displayName).toString();
    QMetaObject::invokeMethod(qApp,[=]{
        if (receiver) receiver->receiveDocument(uri,name,tree);
    },Qt::QueuedConnection);
}

}

AndroidPad::AndroidPad(GameView* view, InputManager* input, GamepadMenu* menu,QSettings& settings)
    : QWidget(view),view_(view),input_(input),menu_(menu),settings_(settings) {
    menu_->setTouchInterface();
    connect(view_,&GameView::paintTouchControls,this,&AndroidPad::paintControls,Qt::DirectConnection);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea);
    setFocusPolicy(Qt::NoFocus);
    qApp->installEventFilter(this);
    setGeometry(view->rect());
    hide();
    mode_=qBound(0,settings.value("touch/mode",0).toInt(),2);
    corner_=qBound(0,settings.value("touch/corner",0).toInt(),1);
    scale_=qBound(65,settings.value("touch/size",100).toInt(),140);
    opacity_=qBound(20,settings.value("touch/opacity",80).toInt(),100);
    receiver = this;
    inertia_.setInterval(16);
    inertia_.setTimerType(Qt::PreciseTimer);
    connect(&inertia_,&QTimer::timeout,this,[this] {
        const int ms=qBound(1,int(dragClock_.restart()),40);
        fraction_+=velocity_*ms;
        const int pixels=qRound(fraction_);
        fraction_-=pixels;
        velocity_*=std::exp(-ms/205.);
        if (!glideTarget_ || !glideTarget_->isVisible() || std::abs(velocity_)<.03 ||
            (pixels && !scroll(glideTarget_,pixels))) inertia_.stop();
    });
    connect(qApp,&QGuiApplication::applicationStateChanged,this,[this]{cancelGesture();syncPadArea();});
    QJniEnvironment env;
    if (!env.registerNativeMethods(activity,{
        {"gameTouch","(IIII[F)V",reinterpret_cast<void*>(gameTouchEvent)},
        {"input","(IIILjava/lang/String;)V",reinterpret_cast<void*>(inputEvent)},
        {"back","()V",reinterpret_cast<void*>(backEvent)},
        {"document","(Ljava/lang/String;Ljava/lang/String;Z)V",reinterpret_cast<void*>(documentEvent)}
    })) qFatal("Unable to register Android input callbacks");
    QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<void>("startInput");
}
AndroidPad::~AndroidPad() {
    qApp->removeEventFilter(this);
    receiver=nullptr;
    syncPadArea();
    for (auto id : devices_.keys()) deviceEvent(id,-2,0,{});
}
void AndroidPad::chooseDocument(bool tree) {
    QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<void>("chooseDocument","(Z)V",jboolean(tree));
}
// Match the existing synchronous BIOS / pack picker contract while keeping
// the Qt event loop responsive. The system activity owns the folder selection.
QString AndroidPad::importDirectory() {
    QPointer<AndroidPad> pad=receiver;
    if (!pad || pad->importing_) return {};
    pad->importing_=true;
    QEventLoop loop;
    QString selection;
    connect(pad,&AndroidPad::importFinished,&loop,[&](const QString& result){
        selection=result;
        loop.quit();
    });
    connect(pad,&QObject::destroyed,&loop,&QEventLoop::quit);
    pad->chooseDocument(true);
    loop.exec();
    if (pad) pad->importing_=false;
    return selection;
}
void AndroidPad::receiveDocument(const QString& uri,const QString& name,bool tree) {
    if (importing_) {
        emit importFinished(AndroidStorage::mount(settings_,uri,name,tree));
    } else if (!uri.isEmpty() || !name.isEmpty()) {
        emit documentChosen(uri,name,tree);
    }
}
void AndroidPad::systemBack() {
    cancelGesture();
    if (editing_) { finishEditing();return; }
    if (QApplication::activeModalWidget()) {
        QKeyEvent key(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QApplication::sendEvent(QApplication::activeModalWidget(),&key);
    } else if (menu_->library()->isVisible() && menu_->library()->atRoot()) emit rootBack();
    else if (menu_->isVisible()) menu_->navigate(MenuNavigation::Back);
    else emit openMenu();
}
void AndroidPad::resetDevices() {
    for (auto& device : devices_) {
        device.x=device.y=0;
        for (int i=0;i<15;++i) SDL_JoystickSetVirtualButton(device.stick,i,0);
        for (int i=0;i<6;++i) SDL_JoystickSetVirtualAxis(device.stick,i,i>=4?-32768:0);
    }
}
void AndroidPad::deviceEvent(int id,int control,int value,const QString& name) {
    if (control>=0 && (control<32 ? value!=0 : std::abs(value)>16000)) cancelGesture();
    if (control==-6) { emit trimMemory(value!=0); return; }
    if (control==-5) { if (isVisible()) emit openMenu(); return; }
    if (control==-4) {
        // Android AudioManager: GAIN=1, LOSS_TRANSIENT_CAN_DUCK=-3.
        emit audioFocus(value>0 || value==-3,value==-3);
        return;
    }
    if (control==-3) {resetDevices();return;}
    if (control==-1) {
        if (devices_.contains(id)) return;
        SDL_VirtualJoystickDesc desc{};
        const auto label=name.toUtf8();
        desc.version=SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        desc.name=label.constData();
        desc.type=SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        desc.vendor_id=unsigned(value)>>16;
        desc.product_id=value & 0xffff;
        desc.nbuttons=15;
        desc.naxes=6;
        desc.button_mask=0x7fff;
        desc.axis_mask=63;
        int index=SDL_JoystickAttachVirtualEx(&desc);
        if (index<0) return;
        SDL_Joystick* stick=SDL_JoystickOpen(index);
        if (!stick) {SDL_JoystickDetachVirtual(index);return;}
        devices_[id].stick=stick;
        SDL_JoystickSetVirtualAxis(stick,4,-32768);
        SDL_JoystickSetVirtualAxis(stick,5,-32768);
        return;
    }
    if (!devices_.contains(id)) return;
    auto& device=devices_[id];
    auto* stick=device.stick;
    if (control==-2) {
        const auto instance=SDL_JoystickInstanceID(stick);
        SDL_JoystickClose(stick);
        for (int i=0; i<SDL_NumJoysticks(); ++i)
            if (SDL_JoystickGetDeviceInstanceID(i)==instance) { SDL_JoystickDetachVirtual(i);break; }
        devices_.remove(id);
        if (devices_.isEmpty() && receiver) {
            physical_=false;
            view_->refreshOverlay();
            if (isVisible()) emit openMenu();
        }
        return;
    }
    if (QGuiApplication::applicationState()!=Qt::ApplicationActive) return;
    if (control>=0 && control<15) SDL_JoystickSetVirtualButton(stick,control,value);
    if (control==20 || control==21) SDL_JoystickSetVirtualAxis(stick,control-16,value?32767:-32768);
    if (control>=32 && control<38)
        SDL_JoystickSetVirtualAxis(stick,control-32,control>=36?qBound(-32768,value*2-32767,32767):value);
    if (control==38 || control==39) {
        (control==38 ? device.x : device.y)=value;
        SDL_JoystickSetVirtualButton(stick,11,device.y<-16000);
        SDL_JoystickSetVirtualButton(stick,12,device.y>16000);
        SDL_JoystickSetVirtualButton(stick,13,device.x<-16000);
        SDL_JoystickSetVirtualButton(stick,14,device.x>16000);
    }
    if (control>=0 && isVisible()) input_->updateMobileGamepad();
    if (!physical_ && !touch_ && menuFinger_<0 && pointerFinger_<0 && wakeFinger_<0 &&
        (control<32 ? value!=0 : std::abs(value)>16000)) {
        physical_=true;
        view_->refreshOverlay();
    }
}

void AndroidPad::cancelGesture() {
    inertia_.stop();
    glideTarget_=nullptr;
    if (auto* library=qobject_cast<GamepadLibrary*>(swipeTarget_.data())) library->cancelPress();
    swipeTarget_=nullptr;
}
bool AndroidPad::scroll(QWidget* target,int pixels) {
    if (auto* library=qobject_cast<GamepadLibrary*>(target)) return library->touchScroll(pixels);
    return menu_->touchScroll(gesture_.origin.toPoint(),pixels);
}
bool AndroidPad::eventFilter(QObject* watched,QEvent* event) {
    const auto type=event->type();
    if (watched==view_ && type==QEvent::Resize) setPanelWidth(panelWidth_);
    if (type==QEvent::KeyPress || type==QEvent::TouchCancel ||
        (type==QEvent::Hide && (watched==glideTarget_ || watched==swipeTarget_))) cancelGesture();
    if (type!=QEvent::MouseButtonPress && type!=QEvent::MouseButtonDblClick &&
        type!=QEvent::MouseMove && type!=QEvent::MouseButtonRelease) return false;
    auto* library=qobject_cast<GamepadLibrary*>(watched);
    if (!library && watched!=menu_) return false;
    auto* mouse=static_cast<QMouseEvent*>(event);
    auto* target=static_cast<QWidget*>(watched);
    const auto pos=mouse->position();
    if (type==QEvent::MouseButtonPress || type==QEvent::MouseButtonDblClick) {
        if (mouse->button()!=Qt::LeftButton) return false;
        menu_->usePointer();
        stopTap_=inertia_.isActive();
        cancelGesture();
        swipeTarget_=watched;
        gesture_.start(pos);
        shelfDrag_=library && library->touchShelf(pos.toPoint());
        velocity_=fraction_=0;
        dragClock_.start();
        if (library && !stopTap_) library->beginTouch(pos.toPoint());
        return true;
    }
    if (watched!=swipeTarget_) return mouse->source()!=Qt::MouseEventNotSynthesized;
    const bool released=type==QEvent::MouseButtonRelease;
    if (released) swipeTarget_=nullptr;
    gesture_.move(pos);
    if (gesture_.direction==MenuGesture::Pending) {
        if (released && !stopTap_) {
            if (library) library->tapTouch(pos.toPoint());
            else menu_->touchTap(gesture_.origin.toPoint(),pos.toPoint());
        }
        return true;
    }
    if (library) library->cancelPress();
    if (!library && gesture_.direction==MenuGesture::Horizontal &&
        menu_->touchAdjust(gesture_.origin.toPoint(),qRound(pos.x()))) return true;
    if ((gesture_.direction==MenuGesture::Horizontal)!=shelfDrag_) {
        if (released && gesture_.back(pos)) systemBack();
        return true;
    }
    const int pixels=gesture_.scrollDelta(pos,released);
    if (pixels) {
        const int ms=int(dragClock_.restart());
        gesture_.sample(pixels,ms,scroll(target,pixels));
    }
    if (released && dragClock_.elapsed()<70 && std::abs(gesture_.velocity)>.2) {
        velocity_=gesture_.velocity;
        glideTarget_=target;
        dragClock_.restart();
        inertia_.start();
    }
    return true;
}
void AndroidPad::syncPadArea() {
    QRect area;
    if (receiver==this && isVisible() && !editing_ && QApplication::applicationState()==Qt::ApplicationActive) {
        const auto ratio=devicePixelRatioF();
        area=QRect((QPointF(mapToGlobal(QPoint()))*ratio).toPoint(),size()*ratio);
    }
    if (area==nativeArea_) return;
    if (!nativeArea_.isEmpty()) release();
    nativeArea_=area;
    QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<void>(
        "setPadArea","(IIIII)V",jint(area.x()),jint(area.y()),jint(area.x()+area.width()),
        jint(area.y()+area.height()),jint(++generation_));
}
void AndroidPad::setPanelWidth(int width) {
    panelWidth_=width;
    setGeometry(0,0,qMax(1,view_->width()-width),view_->height());
    if (!editing_) loadLayout();
}
void AndroidPad::setPlaying(bool playing) {
    release();
    if(playing) { profileKey_.clear(); loadLayout(); }
    cancelGesture();
    setVisible(playing);
    syncPadArea();
    if (playing) raise();
}
int AndroidPad::buttonPlayer() const {
    return qMax(0,view_->touchPlayer());
}
ControllerType AndroidPad::touchDevice() const {
    if (input_->profile()==ConsoleProfile::Pico) return view_->analogMouseType();
    return input_->controllerType(buttonPlayer());
}
void AndroidPad::loadLayout() {
    const auto key=QStringLiteral("touch/layout/%1/%2/%3/")
        .arg(int(input_->profile())).arg(int(touchDevice())).arg(width()*10>height()*17?"wide":"compact");
    if (key==profileKey_) return;
    profileKey_=key;
    tapButton_=input_->touchTarget(input_->profile(),buttonPlayer(),touchDevice());
    for (int i=0;i<3;++i) positions_[i]=settings_.value(key+QString::number(i)).toPointF();
}
void AndroidPad::finishEditing() {
    if (!editing_) return;
    editing_=false;
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,touchDevice());
    for (int i=0;i<3;++i) settings_.setValue(profileKey_+QString::number(i),layout.offset(i));
    emit openMenu();
}
void AndroidPad::release() {
    dragId_=-1;
    pointerFinger_=pointerPlayer_=wakeFinger_=menuFinger_=-1;
    touch_=0;
    input_->setMobileButtons(0);
    emit view_->analogPointerReset();
    view_->refreshOverlay();
}
bool AndroidPad::autoHidden() const { return !editing_ && mode_==0 && physical_; }
bool AndroidPad::showButtons() const { return editing_ || (mode_!=2 && !autoHidden()); }

void AndroidPad::pointer(int id,QPointF p,bool down,bool up) {
    if (pointerFinger_==-1 && down && view_->touchPlayer()>=0) {
        pointerFinger_=id;
        pointerPlayer_=view_->touchPlayer();
        lastPointer_=p;
    }
    if (id!=pointerFinger_ || pointerPlayer_<0) return;
    const auto type=touchDevice();
    const auto rect=view_->gameRect();
    if (rect.isEmpty()) { pointerFinger_=pointerPlayer_=-1;return; }
    const auto relative=p-rect.topLeft();
    const double x=relative.x()/rect.width(), y=relative.y()/rect.height();
    if (isRelativeController(type)) {
        const auto delta=TouchPointer::relativeMotion(p-lastPointer_,rect);
        if (!delta.isNull()) emit view_->analogMouseMotion(pointerPlayer_,delta.x(),delta.y());
    } else if (type==ControllerType::Paddle) {
        emit view_->analogPaddleMoved(pointerPlayer_,TouchPointer::paddle(x));
    } else {
        emit view_->gunAimChanged(pointerPlayer_,x,y,!rect.contains(p));
    }
    lastPointer_=p;
    if (up) pointerFinger_=pointerPlayer_=-1;
}
QPointF AndroidPad::menuPoint(const QPointF& point) const {
    return {corner_ ? width()-point.x() : point.x(),point.y()};
}
bool AndroidPad::event(QEvent* e) {
    if (e->type()==QEvent::Show || e->type()==QEvent::Hide || e->type()==QEvent::Resize ||
        e->type()==QEvent::Move || e->type()==QEvent::DevicePixelRatioChange) {
        const bool handled=QWidget::event(e);
        syncPadArea();
        view_->refreshOverlay();
        return handled;
    }
    if (e->type() == QEvent::TouchCancel) {
        release();
        return true;
    }
    if (e->type() != QEvent::TouchBegin && e->type() != QEvent::TouchUpdate &&
        e->type() != QEvent::TouchEnd) return QWidget::event(e);
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,touchDevice(),contentsMargins());
    if (editing_) {
        for (const auto& point : static_cast<QTouchEvent*>(e)->points()) {
            const auto pos=point.position();
            if (point.state()==QEventPoint::Pressed && dragId_<0) {
                dragId_=point.id();
                lastPointer_=pos;
                if (layout.menuHit(menuPoint(pos))) dragGroup_=-1;
                else if (layout.directional() && QLineF(pos,layout.pad).length()<=1.55*layout.unit) dragGroup_=0;
                else {
                    dragGroup_=-2;
                    for (const auto& key : layout.buttons)
                        if (layout.active(key.id,input_->sixButton(buttonPlayer())) && layout.bounds(key).contains(pos)) dragGroup_=key.id==2||key.id==3?2:1;
                }
            }
            if (dragId_!=point.id()) continue;
            if (dragGroup_>=0 && point.state()==QEventPoint::Updated) {
                const QPointF delta=pos-lastPointer_;
                const auto actual=layout.offset(dragGroup_);
                positions_[dragGroup_]=actual+QPointF(delta.x()/width(),delta.y()/height());
                lastPointer_=pos;
                view_->refreshOverlay();
            }
            if (point.state()==QEventPoint::Released) {
                dragId_=-1;
                if (dragGroup_==-1 && layout.menuHit(menuPoint(pos))) finishEditing();
            }
        }
        e->accept();
        return true;
    }
    // Native gameplay touches are handled by gameTouch. Ignore the tail
    // of a Qt gesture that was already active when the menu closed.
    e->accept();
    return true;
}

void AndroidPad::gameTouch(int generation,const TouchFrame& frame) {
    if (generation!=generation_ || nativeArea_.isEmpty() || !isVisible() || editing_) return;
    if (!frame.count || frame.action==TouchFrame::Cancel) { release(); return; }
    if (frame.action==TouchFrame::Down) loadLayout();
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,touchDevice(),contentsMargins());
    const auto ratio=devicePixelRatioF();
    const bool six=input_->sixButton(buttonPlayer());
    bool open=false;
    const int changed=frame.changed;
    if (frame.released(changed)) {
        const int id=frame.id(changed);
        const auto pos=frame.position(changed,ratio);
        if (id==menuFinger_) { menuFinger_=-1; open=layout.menuHit(menuPoint(pos)); }
        if (id==wakeFinger_) wakeFinger_=-1;
        if (id==pointerFinger_) pointer(id,pos,false,true);
    }
    const auto next=frame.buttons(ratio,[&](int id,QPointF p,bool pressed)->unsigned {
        // The first touch only reveals the controls, even in the pause corner.
        if (pressed && autoHidden()) {
            physical_=false;
            wakeFinger_=id;
            view_->refreshOverlay();
            return 0;
        }
        if (pressed && layout.menuHit(menuPoint(p))) menuFinger_=id;
        if (id==menuFinger_ || id==wakeFinger_) return 0;
        if (id!=pointerFinger_ && showButtons()) {
            if (const auto mask=layout.hit(p,six)) return mask;
        }
        pointer(id,p,pressed,false);
        return id==pointerFinger_ ? TouchPointer::buttonMask(tapButton_) : 0u;
    });
    if (touch_!=next) {
        touch_=next;
        input_->setMobileButtons(touch_,buttonPlayer());
        view_->refreshOverlay();
    }
    if (open) emit openMenu();
}

void AndroidPad::paintControls(QPainter& canvas) {
    if (!isVisible() || autoHidden()) return;
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,touchDevice(),contentsMargins());
    const auto u = layout.unit;
    const auto dpr = devicePixelRatioF();
    if (u != cachedUnit_ || dpr != cachedDpr_ || opacity_ != cachedOpacity_ || cachedFont_ != font()) {
        controls_ = {};
        cachedUnit_=u;
        cachedDpr_=dpr;
        cachedOpacity_=opacity_;
        cachedFont_=font();
    }
    // Keep antialiased artwork local to each key. Changing a button only
    // selects another texture, never a new full-screen backing store.
    auto draw = [&](int slot,bool held,QPointF center,QSizeF size,auto paint) {
        auto& image=controls_[slot][held];
        if (image.isNull()) {
            image=QImage(qCeil((size.width()+4)*dpr),qCeil((size.height()+4)*dpr),
                         QImage::Format_ARGB32_Premultiplied);
            if (image.isNull()) return;
            image.setDevicePixelRatio(dpr);
            image.fill(Qt::transparent);
            QPainter p(&image);
            p.translate(image.width()/(2*dpr),image.height()/(2*dpr));
            p.setRenderHint(QPainter::Antialiasing);
            if (slot != 10) p.setOpacity(opacity_*.01);
            p.setPen(QPen(held ? QColor(111,239,250) : QColor(230,246,255,170),1.5));
            p.setBrush(held ? QColor(27,139,157,205) : QColor(10,21,32,115));
            paint(p);
        }
        canvas.drawImage(center-QPointF(image.width()/(2*dpr),image.height()/(2*dpr)),image);
    };
    canvas.save();
    canvas.setClipRect(rect(),Qt::IntersectClip);
    canvas.save();
    if (corner_) { canvas.translate(width(),0); canvas.scale(-1,1); }
    draw(10,false,{0,0},{116,116},[](QPainter& p) {
        p.drawEllipse(QPointF(),58,58);
        for (int x : {16,26}) p.fillRect(x,15,5,19,Qt::white);
    });
    canvas.restore();
    if(editing_) {
        canvas.fillRect(rect(),QColor(0,0,0,75));
        canvas.setFont(font());
        canvas.setPen(Qt::white);
        canvas.drawText(rect().adjusted(60,4,-60,0),Qt::AlignTop|Qt::AlignHCenter|Qt::TextWordWrap,
            Localization::text(QStringLiteral("Перетащите группы кнопок. Для сохранения нажмите паузу.")));
    }
    if (!showButtons()) { canvas.restore(); return; }
    if (layout.directional()) {
        draw(8,false,layout.pad,{2.84*u,2.84*u},[&](QPainter& p) {
            p.drawEllipse(QPointF(),1.42*u,1.42*u);
        });
        canvas.save();
        canvas.translate(layout.pad);
        for (int bit : {4,7,5,6}) {
            draw(9,touch_ & (1u<<bit),{0,-.83*u},{.76*u,.88*u},[&](QPainter& p) {
                p.drawRoundedRect(QRectF(-.38*u,-.44*u,.76*u,.88*u),u*.14,u*.14);
                p.setPen(QPen(Qt::white,2));
                p.drawLine(QPointF(-.16*u,.07*u),QPointF(0,-.11*u));
                p.drawLine(QPointF(.16*u,.07*u),QPointF(0,-.11*u));
            });
            canvas.rotate(90);
        }
        canvas.restore();
    }
    const bool six=input_->sixButton(buttonPlayer());
    for (int i=0; i<int(layout.buttons.size()); ++i) {
        const auto& k=layout.buttons[i];
        if (!layout.active(k.id,six)) continue;
        if (cachedLabels_[i]!=k.text) {
            controls_[i]={};
            cachedLabels_[i]=k.text;
        }
        auto box=layout.bounds(k);
        const auto center=box.center();
        box.moveCenter({});
        draw(i,touch_ & (1u<<k.id),center,box.size(),[&](QPainter& p) {
            p.drawRoundedRect(box,box.height()/2,box.height()/2);
            QFont label = font();
            label.setPixelSize(int(box.height()*.39));
            label.setBold(true);
            p.setFont(label);
            p.setPen(Qt::white);
            p.drawText(box,Qt::AlignCenter,QString::fromUtf8(k.text));
        });
    }
    canvas.restore();
}
void AndroidPad::configureMenu(QMenu* menu) {
    auto addChoice = [&](const QString& name, const QString& key, int& chosen,
                         const QVector<QPair<QString,int>>& options) {
        auto* sub=menu->addMenu(name);
        auto* group=new QActionGroup(sub);
        for (const auto& option:options) {
            auto* action=sub->addAction(option.first);
            action->setCheckable(true);
            group->addAction(action);
            action->setChecked(option.second==chosen);
            connect(action,&QAction::triggered,this,[this,key,&chosen,value=option.second] {
                chosen=value;
                settings_.setValue(key,value);
                view_->refreshOverlay();
            });
        }
    };
    addChoice(Localization::text(QStringLiteral("Видимость кнопок")),"touch/mode",mode_,
        {{Localization::text(QStringLiteral("Автоматически")),0},
         {Localization::text(QStringLiteral("Всегда")),1},
         {Localization::text(QStringLiteral("Скрыть")),2}});
    addChoice(Localization::text(QStringLiteral("Кнопка меню")),"touch/corner",corner_,
        {{Localization::text(QStringLiteral("Вверху слева")),0},
         {Localization::text(QStringLiteral("Вверху справа")),1}});
    addChoice(Localization::text(QStringLiteral("Размер кнопок")),"touch/size",scale_,
        {{"65%",65},{"80%",80},{"100%",100},{"120%",120},{"140%",140}});
    addChoice(Localization::text(QStringLiteral("Непрозрачность кнопок")),"touch/opacity",opacity_,
        {{"20%",20},{"40%",40},{"60%",60},{"80%",80},{"100%",100}});
    auto* layout=menu->addAction(Localization::text(QStringLiteral("Переместить кнопки…")));
    connect(menu_,&GamepadMenu::pageOpened,layout,[this,menu,layout](QMenu* page) {
        if(page==menu) layout->setEnabled(!view_->gameRect().isEmpty());
    });
    connect(layout,&QAction::triggered,this,[this]{
        editing_=true;
        emit editLayout();
        if (!isVisible()) editing_=false;
    });
    menu->addAction(Localization::text(QStringLiteral("Сбросить расположение кнопок")),this,[this]{
        settings_.remove("touch/layout");
        positions_={};
        view_->refreshOverlay();
    });
}
