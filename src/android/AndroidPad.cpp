#include "AndroidPad.h"
#include "AndroidStorage.h"
#include <QEventLoop>
#include "TouchLayout.h"
#include "ui/GameView.h"
#include "ui/GamepadMenu.h"
#include "ui/GamepadLibrary.h"
#include <QWheelEvent>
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
    setAttribute(Qt::WA_AcceptTouchEvents);
    setFocusPolicy(Qt::NoFocus);
    qApp->installEventFilter(this);
    setGeometry(view->rect());
    hide();
    mode_=qBound(0,settings.value("touch/mode",0).toInt(),2);
    corner_=qBound(0,settings.value("touch/corner",0).toInt(),1);
    scale_=qBound(65,settings.value("touch/size",100).toInt(),140);
    opacity_=qBound(20,settings.value("touch/opacity",80).toInt(),100);
    receiver = this;
    QJniEnvironment env;
    if (!env.registerNativeMethods(activity,{
        {"input","(IIILjava/lang/String;)V",reinterpret_cast<void*>(inputEvent)},
        {"back","()V",reinterpret_cast<void*>(backEvent)},
        {"document","(Ljava/lang/String;Ljava/lang/String;Z)V",reinterpret_cast<void*>(documentEvent)}
    })) qFatal("Unable to register Android input callbacks");
    QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<void>("startInput");
}
AndroidPad::~AndroidPad() {
    qApp->removeEventFilter(this);
    receiver=nullptr;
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
            update();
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
    if (!physical_ && !touch_ && (control<32 ? value!=0 : std::abs(value)>16000)) {
        physical_=true;
        update();
    }
}

bool AndroidPad::eventFilter(QObject* watched,QEvent* event) {
    if (watched==view_ && event->type()==QEvent::Resize) setPanelWidth(panelWidth_);
    if ((event->type()==QEvent::MouseButtonPress || event->type()==QEvent::MouseMove ||
         event->type()==QEvent::MouseButtonRelease) &&
        (watched == menu_ || qobject_cast<GamepadLibrary*>(watched))) {
        if (event->type()==QEvent::MouseButtonPress) {
            const auto* mouse=static_cast<QMouseEvent*>(event);
            swipeTarget_=mouse->button()==Qt::LeftButton ? watched : nullptr;
            swipeStart_=mouse->position();
            swiping_=false;
        } else if (watched==swipeTarget_ && event->type()==QEvent::MouseMove) {
            auto* mouse=static_cast<QMouseEvent*>(event);
            if (!(mouse->buttons() & Qt::LeftButton)) return false;
            const auto delta=mouse->position()-swipeStart_;
            const bool horizontal=watched!=menu_ && std::abs(delta.x())>std::abs(delta.y());
            const qreal travel=horizontal ? delta.x() : delta.y();
            if (std::abs(travel)>=14 && !swiping_) {
                swiping_=true;
                if(auto* library=qobject_cast<GamepadLibrary*>(watched)) library->cancelPress();
                else menu_->cancelPress();
            }
            if (swiping_) {
                const int step=horizontal ? 56 : 31;
                const int steps=qBound(-8,int(travel/step),8);
                for (int i=0;i<std::abs(steps);++i) {
                    const QPoint angle(0,steps>0?120:-120);
                    QWheelEvent wheel(mouse->position(),mouse->globalPosition(),{},angle,
                        Qt::NoButton,Qt::NoModifier,Qt::ScrollUpdate,false);
                    QApplication::sendEvent(watched,&wheel);
                }
                if (steps) swipeStart_+=horizontal ? QPointF(steps*step,0) : QPointF(0,steps*step);
                return true;
            }
        } else if (watched==swipeTarget_ && event->type()==QEvent::MouseButtonRelease) {
            swipeTarget_=nullptr;
            if (swiping_) { swiping_=false; return true; }
        }
    }
    return false;
}
void AndroidPad::setPanelWidth(int width) {
    panelWidth_=width;
    setGeometry(0,0,qMax(1,view_->width()-width),view_->height());
    if (!editing_) loadLayout();
}
void AndroidPad::setPlaying(bool playing) {
    release();
    if(playing) loadLayout();
    setVisible(playing);
    if (playing) raise();
}
void AndroidPad::loadLayout() {
    const auto key=QStringLiteral("touch/layout/%1/%2/%3/")
        .arg(int(input_->profile())).arg(int(input_->controllerType(0))).arg(width()*10>height()*17?"wide":"compact");
    if (key==profileKey_) return;
    profileKey_=key;
    for (int i=0;i<3;++i) positions_[i]=settings_.value(key+QString::number(i)).toPointF();
}
void AndroidPad::finishEditing() {
    if (!editing_) return;
    editing_=false;
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,input_->controllerType(0));
    for (int i=0;i<3;++i) settings_.setValue(profileKey_+QString::number(i),layout.offset(i));
    emit openMenu();
}
void AndroidPad::release() {
    dragId_=-1;
    if (pointerPlayer_>=0) emit view_->gunButtonsChanged(pointerPlayer_,0);
    pointerFinger_=pointerPlayer_=wakeFinger_=menuFinger_=-1;
    touch_=0;
    input_->setMobileButtons(0);
    emit view_->analogPointerReset();
    update();
}
bool AndroidPad::showButtons() const { return editing_ || mode_==1 || (!mode_ && !physical_); }

void AndroidPad::pointer(const QEventPoint& point) {
    if (pointerFinger_==-1 && point.state()==QEventPoint::Pressed) {
        for (int i=0;i<3;i++) {
            if (!input_->isConnected(i) || input_->controllerType(i)==ControllerType::Pad) continue;
            pointerFinger_=point.id();
            pointerPlayer_=i;
            lastPointer_=point.position();
            break;
        }
    }
    if (point.id()!=pointerFinger_ || pointerPlayer_<0) return;
    const auto type=input_->controllerType(pointerPlayer_);
    const auto p=point.position();
    const auto rect=view_->gameRect();
    const bool up=point.state()==QEventPoint::Released;
    if (rect.isEmpty()) {
        if (up) {
            emit view_->gunButtonsChanged(pointerPlayer_,0);
            pointerFinger_=pointerPlayer_=-1;
        }
        return;
    }
    const auto relative=p-rect.topLeft();
    const double x=relative.x()/rect.width(), y=relative.y()/rect.height();
    if (type==ControllerType::Mouse || type==ControllerType::SportsPad) {
        const auto delta=p-lastPointer_;
        emit view_->analogMouseMotion(pointerPlayer_,delta.x()*320/rect.width(),delta.y()*224/rect.height());
    } else if (type==ControllerType::Paddle) {
        emit view_->analogPaddleMoved(pointerPlayer_,qBound(-32767,qRound((x*2-1)*32767),32767));
    } else {
        emit view_->gunAimChanged(pointerPlayer_,x,y,!rect.contains(p));
        emit view_->gunButtonsChanged(pointerPlayer_,up?0:Qt::LeftButton);
    }
    lastPointer_=p;
    if (up) pointerFinger_=pointerPlayer_=-1;
}
QPointF AndroidPad::menuPoint(const QPointF& point) const {
    return {corner_ ? width()-point.x() : point.x(),point.y()};
}
bool AndroidPad::event(QEvent* e) {
    if (e->type() == QEvent::TouchCancel) {
        release();
        return true;
    }
    if (e->type() != QEvent::TouchBegin && e->type() != QEvent::TouchUpdate &&
        e->type() != QEvent::TouchEnd) return QWidget::event(e);
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,input_->controllerType(0));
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
                        if (layout.active(key.id,input_->sixButton(0)) && layout.bounds(key).contains(pos)) dragGroup_=key.id==2||key.id==3?2:1;
                }
            }
            if (dragId_!=point.id()) continue;
            if (dragGroup_>=0 && point.state()==QEventPoint::Updated) {
                const QPointF delta=pos-lastPointer_;
                const auto actual=layout.offset(dragGroup_);
                positions_[dragGroup_]=actual+QPointF(delta.x()/width(),delta.y()/height());
                lastPointer_=pos;
                update();
            }
            if (point.state()==QEventPoint::Released) {
                dragId_=-1;
                if (dragGroup_==-1 && layout.menuHit(menuPoint(pos))) finishEditing();
            }
        }
        e->accept();
        return true;
    }
    unsigned next = 0;
    bool open = false;
    for (const auto& point : static_cast<QTouchEvent*>(e)->points()) {
        const auto p = point.position();
        if (point.state() == QEventPoint::Pressed && layout.menuHit(menuPoint(p))) menuFinger_ = point.id();
        if (point.id() == menuFinger_) {
            if (point.state() == QEventPoint::Released) {
                menuFinger_ = -1;
                open = layout.menuHit(menuPoint(p));
            }
        } else if (point.id()==pointerFinger_) {
            pointer(point);
        } else if (point.id()==wakeFinger_) {
            if (point.state()==QEventPoint::Released) wakeFinger_=-1;
        } else if (point.state()!=QEventPoint::Released) {
            if (physical_ && !mode_ && point.state()==QEventPoint::Pressed) {
                physical_=false;
                wakeFinger_=point.id();
                update();
                continue;
            }
            const unsigned hit=showButtons()?layout.hit(p,input_->sixButton(0)):0;
            if (hit) next|=hit;
            else pointer(point);
        }
    }
    if (touch_!=next) {
        touch_=next;
        input_->setMobileButtons(touch_);
        update();
    }
    e->accept();
    if (open) emit openMenu();
    return true;
}

void AndroidPad::paintEvent(QPaintEvent*) {
    const TouchLayout layout(width(),height(),scale_,input_->profile(),positions_,input_->controllerType(0));
    const auto u = layout.unit;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    auto style = [&](bool held) {
        p.setPen(QPen(held ? QColor(111,239,250) : QColor(230,246,255,170),1.5));
        p.setBrush(held ? QColor(27,139,157,205) : QColor(10,21,32,115));
    };
    style(false);
    p.save();
    if (corner_) { p.translate(width(),0); p.scale(-1,1); }
    p.drawEllipse(QPointF(),58,58);
    for (int x : {16,26}) p.fillRect(x,15,5,19,Qt::white);
    p.restore();
    if(editing_) {
        p.fillRect(rect(),QColor(0,0,0,75));
        p.setPen(Qt::white);
        p.drawText(rect().adjusted(60,4,-60,0),Qt::AlignTop|Qt::AlignHCenter|Qt::TextWordWrap,
            Localization::text(QStringLiteral("Перетащите группы кнопок. Для сохранения нажмите паузу.")));
    }
    if (!showButtons()) return;
    p.setOpacity(opacity_*.01);
    if (layout.directional()) p.drawEllipse(layout.pad,1.42*u,1.42*u);
    for (int i=0; layout.directional() && i<4; ++i) {
        p.save();
        p.translate(layout.pad);
        p.rotate(i*90);
        const int bits[] = {4,7,5,6};
        style(touch_ & (1u << bits[i]));
        p.drawRoundedRect(QRectF(-.38*u,-1.27*u,.76*u,.88*u),u*.14,u*.14);
        p.setPen(QPen(Qt::white,2));
        p.drawLine(QPointF(-.16*u,-.76*u),QPointF(0,-.94*u));
        p.drawLine(QPointF(.16*u,-.76*u),QPointF(0,-.94*u));
        p.restore();
    }
    for (const auto& k : layout.buttons) {
        if (!layout.active(k.id,input_->sixButton(0))) continue;
        const QRectF box = layout.bounds(k);
        style(touch_ & (1u << k.id));
        p.drawRoundedRect(box,box.height()/2,box.height()/2);
        QFont label = font();
        label.setPixelSize(int(box.height()*.39));
        label.setBold(true);
        p.setFont(label);
        p.setPen(Qt::white);
        p.drawText(box,Qt::AlignCenter,QString::fromUtf8(k.text));
    }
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
                update();
            });
        }
    };
    auto* layout=menu->addAction(Localization::text(QStringLiteral("Переместить кнопки…")));
    connect(menu,&QMenu::aboutToShow,this,[this,layout]{layout->setEnabled(!profileKey_.isEmpty());});
    connect(layout,&QAction::triggered,this,[this]{
        editing_=true;
        emit editLayout();
        if (!isVisible()) editing_=false;
    });
    menu->addAction(Localization::text(QStringLiteral("Сбросить расположение кнопок")),this,[this]{
        settings_.remove("touch/layout");
        positions_={};
        update();
    });
    addChoice(Localization::text(QStringLiteral("Экранные кнопки")),"touch/mode",mode_,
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
}
