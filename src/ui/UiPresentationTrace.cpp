#include "UiPresentationTrace.h"
#include "GamepadMenu.h"
#include "GamepadLibrary.h"
#include <QApplication>
#include <QAbstractEventDispatcher>
#include <QBackingStore>
#include <QImage>
#include <QOpenGLExtraFunctions>
#include <QTimerEvent>
#include <QDateTime>
#include <QDir>
#include <QFocusEvent>
#include <QFileInfo>
#include <QKeyEvent>
#include <QMenu>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QPaintEvent>
#include <QPlatformSurfaceEvent>
#include <QResizeEvent>
#include <QFile>
#include <QScreen>
#include <QSysInfo>
#include <QTextStream>
#include <QThread>
#include <QWindow>
#include <QDebug>
#include <algorithm>
#include <cstring>
#include <vector>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

thread_local UiPresentationTrace* UiPresentationTrace::current_=nullptr;

bool PresentationTraceApplication::notify(QObject* object,QEvent* event) {
    QPointer<UiPresentationTrace> trace=UiPresentationTrace::current_;
    const auto type=event->type();
    const bool tracked=trace && trace->menu_.isVisible() && object &&
        (type==QEvent::Timer || type==QEvent::MetaCall || type==QEvent::UpdateRequest ||
         type==QEvent::Paint || type==QEvent::KeyPress || type==QEvent::KeyRelease ||
         type==QEvent::ShortcutOverride || type==QEvent::MouseButtonPress || type==QEvent::MouseButtonRelease);
    if(!tracked)return QApplication::notify(object,event);
    const qint64 start=trace->clock_.nsecsElapsed()/1000;
    const auto serial=++trace->dispatchSerial_;
    const int depth=++trace->dispatchDepth_;
    QByteArray name=object->metaObject()->className();
    name+=':';
    name+=object->objectName().isEmpty() && object->parent()
        ? QByteArray(object->parent()->metaObject()->className()) : object->objectName().toUtf8();
    trace->add("dispatch-begin",object,type,serial,depth,
        type==QEvent::Timer?static_cast<QTimerEvent*>(event)->timerId():0,0,name.constData());
    const bool result=QApplication::notify(object,event);
    if(trace){
        trace->add("dispatch-end",object,type,trace->clock_.nsecsElapsed()/1000-start,serial,depth);
        --trace->dispatchDepth_;
    }
    return result;
}

UiPresentationTrace::UiPresentationTrace(QWidget& window,GamepadMenu& menu,QWidget& video,const QString& dataPath)
    : window_(window),menu_(menu),video_(video),
      outputPath_(QDir(dataPath).filePath("diagnostics/menu-flicker.log")),
      started_(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)) {
    clock_.start();current_=this;
    if(auto* dispatcher=QAbstractEventDispatcher::instance()){
        connect(dispatcher,&QAbstractEventDispatcher::aboutToBlock,this,[this]{if(menu_.isVisible())add("event-loop-wait",&window_);});
        connect(dispatcher,&QAbstractEventDispatcher::awake,this,[this]{if(menu_.isVisible())add("event-loop-awake",&window_);});
    }
    heartbeat_.setInterval(50);
    connect(&heartbeat_,&QTimer::timeout,this,[this]{
#ifdef Q_OS_WIN
        add("heartbeat",&window_,quintptr(GetFocus()),quintptr(GetForegroundWindow()),quintptr(GetActiveWindow()));
#else
        add("heartbeat",&window_,quintptr(QApplication::focusWidget()),quintptr(QApplication::activeWindow()));
#endif
    });
    flushTimer_.setInterval(2000);
    connect(&flushTimer_,&QTimer::timeout,this,&UiPresentationTrace::flush);
    connect(qApp,&QApplication::focusChanged,this,[this](QWidget* old,QWidget* now){
        add("focus-changed",now,quintptr(old),target(old),target(now));
    });
    connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState s){add("app-state",&window_,s);});
    connect(&menu_,&GamepadMenu::pageOpened,this,[this](QMenu* page){
        const auto name=page->objectName().toUtf8();add("page-open",page,0,0,0,0,0,name.constData());
    });
    connect(&menu_,&GamepadMenu::pageClosed,this,[this](QMenu* page){
        const auto name=page->objectName().toUtf8();add("page-close",page,0,0,0,0,0,name.constData());
    });
    if(menu_.isVisible())heartbeat_.start();
    attachGpu(video_.findChild<QOpenGLWidget*>());
    qApp->installEventFilter(this);qApp->installNativeEventFilter(this);
    add("trace-start",&window_);
    flush();flushTimer_.start();
}
UiPresentationTrace::~UiPresentationTrace(){
    if(current_==this)current_=nullptr;
    qApp->removeEventFilter(this);qApp->removeNativeEventFilter(this);
    heartbeat_.stop();
    flushTimer_.stop();add("trace-stop",&window_);
    if(writer_)writer_->wait();
    flush();if(writer_)writer_->wait();
}
int UiPresentationTrace::target(QObject* object) const {
    if(object==&window_)return 1;
    if(object==&menu_)return 2;
    if(object==&video_)return 3;
    if(object && object==gpu_)return 4;
    if(object && object==menu_.library())return 5;
    if(object && object==menu_.filePicker())return 6;
    return 0;
}
void UiPresentationTrace::add(const char* kind,QObject* object,qint64 a,qint64 b,qint64 c,qint64 d,qint64 e,const char* detail){
    auto& event=ring_[next_];event={};
    event.us=clock_.nsecsElapsed()/1000;event.kind=kind;event.object=quintptr(object);event.target=target(object);
    event.a=a;event.b=b;event.c=c;event.d=d;event.e=e;
    if(detail)std::strncpy(event.detail,detail,sizeof(event.detail)-1);
    next_=(next_+1)%Capacity;count_=std::min(count_+1,Capacity);++total_;
}
void UiPresentationTrace::attachGpu(QObject* object){
    auto* gl=qobject_cast<QOpenGLWidget*>(object);
    if(!gl || gl==gpu_ || !video_.isAncestorOf(gl))return;
    gpu_=gl;add("gpu-attached",gl);
    connect(gl,&QOpenGLWidget::aboutToCompose,this,[this,gl]{
        if(gl->context() && gl->context()!=context_){
            context_=gl->context();add("gl-context",gl,quintptr(context_.data()),context_->isValid());
            connect(context_.data(),&QOpenGLContext::aboutToBeDestroyed,this,[this,ctx=context_.data()]{add("gl-context-destroy",gpu_,quintptr(ctx));});
        }
        if(menu_.isVisible())add("compose-begin",gl);
    });
    connect(gl,&QOpenGLWidget::frameSwapped,this,[this,gl]{if(menu_.isVisible()){add("frame-swapped",gl);probePresentedFrame();}});
    connect(gl,&QOpenGLWidget::aboutToResize,this,[this,gl]{add("gpu-resize-begin",gl);});
    connect(gl,&QOpenGLWidget::resized,this,[this,gl]{add("gpu-resize-end",gl);});
    connect(gl,&QObject::destroyed,this,[this](QObject* object){add("gpu-destroyed",object);});
}
void UiPresentationTrace::probePresentedFrame(){
    // Observe the composed native window, NOT QOpenGLWidget::grabFramebuffer()
    // (that contains only the game, before QWidget overlays are composited).
    auto* ctx=QOpenGLContext::currentContext();
    auto* surface=video_.windowHandle()?video_.windowHandle():window_.windowHandle();
    if(!ctx || ctx->isOpenGLES() || ctx->surface()!=surface){
        add("present-unavailable",gpu_,quintptr(ctx),ctx?quintptr(ctx->surface()):0,quintptr(surface));return;
    }
    auto* store=window_.backingStore();
    auto* backing=store?dynamic_cast<QImage*>(store->paintDevice()):nullptr;
    if(!backing || backing->isNull()){
        add("present-no-backing",gpu_);return;
    }
    auto* gl=ctx->extraFunctions();
    GLint fbo=0;gl->glGetIntegerv(GL_FRAMEBUFFER_BINDING,&fbo);
    if(fbo){add("present-fbo",gpu_,fbo);return;}
    const qreal dpr=surface->devicePixelRatio();
    const int width=qRound(surface->width()*dpr),height=qRound(surface->height()*dpr);
    if(width<32 || height<32)return;
    const QPoint origin=video_.mapTo(&window_,QPoint());
    const int y=8;
    probeRow_.resize(size_t(width)*4);
    GLint readBuffer=0,packBuffer=0,alignment=0,rowLength=0,skipRows=0,skipPixels=0;
    gl->glGetIntegerv(GL_READ_BUFFER,&readBuffer);
    gl->glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&packBuffer);
    gl->glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);
    gl->glGetIntegerv(GL_PACK_ROW_LENGTH,&rowLength);
    gl->glGetIntegerv(GL_PACK_SKIP_ROWS,&skipRows);
    gl->glGetIntegerv(GL_PACK_SKIP_PIXELS,&skipPixels);
    gl->glBindBuffer(GL_PIXEL_PACK_BUFFER,0);
    gl->glPixelStorei(GL_PACK_ALIGNMENT,1);gl->glPixelStorei(GL_PACK_ROW_LENGTH,0);
    gl->glPixelStorei(GL_PACK_SKIP_ROWS,0);gl->glPixelStorei(GL_PACK_SKIP_PIXELS,0);
    gl->glReadBuffer(GL_FRONT);
    const qint64 begin=clock_.nsecsElapsed()/1000;
    gl->glReadPixels(0,height-1-y,width,1,GL_RGBA,GL_UNSIGNED_BYTE,probeRow_.data());
    const qint64 cost=clock_.nsecsElapsed()/1000-begin;
    gl->glReadBuffer(readBuffer);gl->glBindBuffer(GL_PIXEL_PACK_BUFFER,packBuffer);
    gl->glPixelStorei(GL_PACK_ALIGNMENT,alignment);gl->glPixelStorei(GL_PACK_ROW_LENGTH,rowLength);
    gl->glPixelStorei(GL_PACK_SKIP_ROWS,skipRows);gl->glPixelStorei(GL_PACK_SKIP_PIXELS,skipPixels);
    for(int x:{8,width/2,width-9}){
        const QPoint point(qRound(origin.x()*dpr)+x,qRound(origin.y()*dpr)+y);
        if(!backing->rect().contains(point))continue;
        const auto* pixel=probeRow_.data()+x*4;
        const auto actual=qRgb(pixel[0],pixel[1],pixel[2]);
        add("present-pixel",gpu_,x,y,backing->pixelColor(point).rgb(),actual,cost);
    }
}

bool UiPresentationTrace::eventFilter(QObject* object,QEvent* event){
    const auto type=event->type();
    if(type==QEvent::Show || type==QEvent::Polish)attachGpu(object);
    const int tag=target(object);
    if(type==QEvent::KeyPress || type==QEvent::KeyRelease || type==QEvent::ShortcutOverride){
        auto* widget=qobject_cast<QWidget*>(object);
        // Observe navigation even if focus escaped into an owned auxiliary window.
        auto* owner=object;
        while(owner && owner!=&window_)owner=owner->parent();
        if(!menu_.isVisible() || !widget || !owner)return false;
        auto* key=static_cast<QKeyEvent*>(event);
        // Navigation only: never log text entered into passwords or forms.
        const int k=key->key();
        if(type!=QEvent::ShortcutOverride && (k==Qt::Key_Up||k==Qt::Key_Down||k==Qt::Key_Left||k==Qt::Key_Right||
            k==Qt::Key_Return||k==Qt::Key_Enter||k==Qt::Key_Escape||k==Qt::Key_Tab||k==Qt::Key_Alt||k==Qt::Key_Space))
            add(type==QEvent::KeyPress?"key-down":"key-up",object,k,int(key->modifiers()),key->isAutoRepeat());
        return false;
    }
    if(!tag)return false;
    switch(type){
    case QEvent::Paint:{if(menu_.isVisible()){const auto rect=static_cast<QPaintEvent*>(event)->rect();add("qt-paint",object,rect.x(),rect.y(),rect.width(),rect.height());}break;}
    case QEvent::UpdateRequest:if(menu_.isVisible())add("qt-update",object);break;
    case QEvent::Show:add("qt-show",object);if(object==&menu_)heartbeat_.start();break;
    case QEvent::Hide:add("qt-hide",object);if(object==&menu_)heartbeat_.stop();break;
    case QEvent::FocusIn:case QEvent::FocusOut:add(type==QEvent::FocusIn?"focus-in":"focus-out",object,static_cast<QFocusEvent*>(event)->reason());break;
    case QEvent::WindowActivate:case QEvent::WindowDeactivate:add(type==QEvent::WindowActivate?"window-activate":"window-deactivate",object);break;
    case QEvent::Resize:{auto* e=static_cast<QResizeEvent*>(event);add("qt-resize",object,e->size().width(),e->size().height(),e->oldSize().width(),e->oldSize().height());break;}
    case QEvent::Move:add("qt-move",object);break;
    case QEvent::WinIdChange:add("winid-change",object,qobject_cast<QWidget*>(object)->internalWinId());break;
    case QEvent::WindowStateChange:add("window-state",object,int(window_.windowState()));break;
    case QEvent::PlatformSurface:add("platform-surface",object,static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType());break;
    default:break;
    }
    return false;
}
bool UiPresentationTrace::nativeEventFilter(const QByteArray&,void* message,qintptr*){
#ifdef Q_OS_WIN
    const auto& msg=*static_cast<MSG*>(message);
    switch(msg.message){
    case WM_PAINT:case WM_NCPAINT:case WM_ERASEBKGND:case WM_ACTIVATE:case WM_ACTIVATEAPP:
    case WM_NCACTIVATE:case WM_SETFOCUS:case WM_KILLFOCUS:case WM_SHOWWINDOW:
    case WM_SIZE:case WM_MOVE:case WM_WINDOWPOSCHANGING:case WM_WINDOWPOSCHANGED:
    case WM_STYLECHANGING:case WM_STYLECHANGED:case WM_DISPLAYCHANGE:case WM_DPICHANGED:
    case WM_DWMCOMPOSITIONCHANGED:case WM_SYSCOMMAND:case WM_ENTERSIZEMOVE:case WM_EXITSIZEMOVE:break;
    default:return false;
    }
    const auto hwnd=reinterpret_cast<HWND>(window_.internalWinId());
    if(!hwnd || (msg.hwnd!=hwnd&&!IsChild(hwnd,msg.hwnd)))return false;
    if(!menu_.isVisible()&&(msg.message==WM_PAINT||msg.message==WM_NCPAINT||msg.message==WM_ERASEBKGND))return false;
    add("native",&window_,msg.message,quintptr(msg.hwnd),msg.wParam,msg.lParam);
    if(msg.message==WM_WINDOWPOSCHANGED || msg.message==WM_WINDOWPOSCHANGING){
        const auto& pos=*reinterpret_cast<const WINDOWPOS*>(msg.lParam);
        add("native-position",&window_,pos.x,pos.y,pos.cx,pos.cy,pos.flags);
    }else if(msg.message==WM_STYLECHANGING || msg.message==WM_STYLECHANGED){
        const auto& style=*reinterpret_cast<const STYLESTRUCT*>(msg.lParam);
        add("native-style",&window_,style.styleOld,style.styleNew);
    }
#else
    Q_UNUSED(message);
#endif
    return false;
}
void UiPresentationTrace::flush(){
    if(writer_){
        if(!writer_->isFinished())return;
        if(writeOk_->load())written_=queued_;
        writer_.reset();
    }
    if(total_==written_)return;
    const int batchCount=int(std::min<quint64>(total_-written_,count_));
    const quint64 dropped=total_-written_-batchCount;
    std::vector<Event> events;events.reserve(batchCount);
    for(int i=0;i<batchCount;++i)events.push_back(ring_[(next_-batchCount+i+Capacity)%Capacity]);
    QString header;QTextStream meta(&header);
    meta<<"Kega menu presentation trace v3 automatic\nStarted UTC: "<<started_<<"\nSaved UTC: "<<QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
        <<"\nApplication: "<<QCoreApplication::applicationVersion()<<" Qt: "<<qVersion()<<" OS: "<<QSysInfo::prettyProductName()
        <<"\nRecords retained: "<<count_<<" total: "<<total_<<" capacity: "<<Capacity<<" batch: "<<batchCount<<" overwritten-before-write: "<<dropped<<"\n";
    meta<<"Targets: 0 other, 1 main, 2 menu, 3 video, 4 GL, 5 library, 6 file picker\n"
        <<"Timing is microseconds since trace start. Native message numbers/handles are decimal.\n"
        <<"native: a=WM,b=HWND,c=wParam,d=lParam; native-position: x,y,width,height,flags.\n"
        <<"key: a=Qt key,b=modifiers,c=repeat; qt-paint: x,y,width,height.\n"
        <<"focus-changed: a=old object,b=old target,c=new target. heartbeat (Windows): focus,foreground,active HWND.\n"
        <<"compose-begin/frame-swapped describe Qt composition, not proof of physical monitor presentation.\n"
        <<"dispatch-begin: event type, serial, depth, timer ID, class/name; dispatch-end: event type, duration us, serial, depth.\n"
        <<"present-pixel: native x,y, backing-store RGB, GL_FRONT RGB, readback us. These are app buffers, not physical scanout.\n"
        <<"No screenshots, ROM data or typed text are recorded. Automatic incremental flush every 2 seconds and on exit. No marker key.\n";
    for(auto* w:{&window_,static_cast<QWidget*>(&menu_),&video_,static_cast<QWidget*>(gpu_.data())})if(w){
        const auto rect=w->geometry();meta<<"Widget "<<target(w)<<" object="<<quintptr(w)<<" hwnd="<<w->internalWinId()<<" visible="<<w->isVisible()
            <<" enabled="<<w->isEnabled()<<" updates="<<w->updatesEnabled()<<" geometry="<<rect.x()<<","<<rect.y()<<","<<rect.width()<<","<<rect.height()<<" dpr="<<w->devicePixelRatioF()<<"\n";
#ifdef Q_OS_WIN
        if(w->internalWinId())meta<<" styles="<<GetWindowLongPtrW(reinterpret_cast<HWND>(w->internalWinId()),GWL_STYLE)<<" exstyles="<<GetWindowLongPtrW(reinterpret_cast<HWND>(w->internalWinId()),GWL_EXSTYLE)<<"\n";
#endif
    }
    for(auto* screen:QGuiApplication::screens())meta<<"Screen "<<screen->name()<<" "<<screen->geometry().x()<<","<<screen->geometry().y()<<" "<<screen->size().width()<<"x"<<screen->size().height()<<" refresh="<<screen->refreshRate()<<" dpr="<<screen->devicePixelRatio()<<"\n";
    if(gpu_&&gpu_->context()){const auto format=gpu_->context()->format();meta<<"GL valid="<<gpu_->isValid()<<" context="<<quintptr(gpu_->context())<<" version="<<format.majorVersion()<<"."<<format.minorVersion()<<" swapInterval="<<format.swapInterval()<<"\n";}
    meta<<"us\tkind\ttarget\tobject\ta\tb\tc\td\te\tdetail\n";meta.flush();
    const QString path=outputPath_;const bool newSession=written_==0;
    queued_=total_;writeOk_=std::make_shared<std::atomic_bool>(false);
    writer_.reset(QThread::create([path,header,newSession,ok=writeOk_,events=std::move(events)]{
        if(!QDir().mkpath(QFileInfo(path).absolutePath())){qWarning()<<"Cannot create menu trace directory";return;}
        QByteArray payload;QTextStream out(&payload,QIODevice::WriteOnly);out<<header;
        for(const auto& e:events)out<<e.us<<'\t'<<e.kind<<'\t'<<e.target<<'\t'<<e.object<<'\t'<<e.a<<'\t'<<e.b<<'\t'<<e.c<<'\t'<<e.d<<'\t'<<e.e<<'\t'<<e.detail<<'\n';
        out.flush();
        if(payload.size()>MaxLogBytes){qWarning()<<"Menu trace batch exceeds bound";return;}
        if(QFileInfo::exists(path)&&(newSession||QFileInfo(path).size()+payload.size()>MaxLogBytes)){
            const QString previous=QFileInfo(path).dir().filePath("menu-flicker.previous.log");
            if(QFileInfo::exists(previous)&&!QFile::remove(previous)){qWarning()<<"Cannot rotate previous menu trace";return;}
            if(!QFile::rename(path,previous)){qWarning()<<"Cannot rotate menu trace";return;}
        }
        QFile file(path);if(!file.open(QIODevice::WriteOnly|QIODevice::Append)){qWarning()<<"Cannot open menu trace:"<<file.errorString();return;}
        const qint64 originalSize=file.size();
        if(file.write(payload)!=payload.size()||!file.flush()){
            file.resize(originalSize);qWarning()<<"Cannot write menu trace:"<<file.errorString();return;
        }
        ok->store(true);
    }));
    writer_->start();
}
