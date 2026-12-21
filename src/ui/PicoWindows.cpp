#include "PicoWindows.h"
#include "PackSettings.h"
#include "UiSymbol.h"
#include "OsdPalette.h"
#include "core/EmulationSession.h"
#include "core/DataFolders.h"
#include "pico/Book.h"
#include "pico/accessory_port.h"
#include "input/InputManager.h"
#include "i18n/Localization.h"
#include <QApplication>
#include <QDialog>
#include <QPainter>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QCloseEvent>
#include <QLabel>
#include <QCheckBox>
#include <QComboBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QImageReader>
#include <QFutureWatcher>
#include <QPromise>
#include <QRunnable>
#include <QThreadPool>
#include <QSignalBlocker>
#include <QTimer>
#include <QScreen>
#include <QStackedWidget>
#include <QScrollArea>
#ifdef Q_OS_ANDROID
#include <QScroller>
#endif
#include <QScrollBar>
#include <QSlider>
#include <QPointer>
#include <QFrame>
#include <QtEndian>
#include <functional>
#include <algorithm>
#include <limits>
#include <QEnterEvent>
namespace {
QString trp(const char* text){return Localization::text(QString::fromUtf8(text));}
class Surface final:public QWidget {
public:
    PicoBook::Page page;QImage image,tabletArt;bool zones=true,pad=false;bool loading=false;
    bool cursorVisible=false,contact=false,couchStyle=false;QColor canvasBackground;QPointF cursor{0.5,0.5};
    std::function<void()> activated;
    std::function<void(double)> zoomChanged;
    double zoom=1;QPointF pan,lastPan;bool dragging=false;
    std::function<void(QPointF,bool,bool,bool)> input;
    explicit Surface(QWidget* parent=nullptr):QWidget(parent){setMinimumSize(240,170);setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);}
    QRectF tabletFrame() const {
        QSizeF size(width()-12,height()-12);
        constexpr double aspect=1536.0/1024.0;
        if(size.width()/size.height()>aspect)size.setWidth(size.height()*aspect);else size.setHeight(size.width()/aspect);
        size*=zoom;return QRectF(QPointF(width()/2.0-size.width()/2+pan.x(),height()/2.0-size.height()/2+pan.y()),size);
    }
    QRectF area() const {
        if(pad) {
            // Actual blue surface in the generated bitmap; the bezel is not a pen target.
            const QRectF frame=tabletFrame();
            return QRectF(frame.x()+frame.width()*150/1536,frame.y()+frame.height()*104/1024,
                          frame.width()*1238/1536,frame.height()*820/1024);
        }
        double aspect=page.bounds.height()>0?page.bounds.width()/page.bounds.height():353.0/251.0;
        if(!image.isNull())aspect=double(image.width())/image.height();
        QSizeF size(width()-12,height()-12);
        if(size.width()/size.height()>aspect)size.setWidth(size.height()*aspect);else size.setHeight(size.width()/aspect);
        size*=zoom;return QRectF(QPointF(width()/2.0-size.width()/2+pan.x(),height()/2.0-size.height()/2+pan.y()),size);
    }
    void moveCursor(double dx,double dy) {
        cursor.setX(std::clamp(cursor.x()+dx,0.0,1.0));cursor.setY(std::clamp(cursor.y()+dy,0.0,1.0));
        cursorVisible=true;update();
        if(input)input(QPointF(page.bounds.x()+cursor.x()*page.bounds.width(),page.bounds.y()+cursor.y()*page.bounds.height()),true,false,false);
    }
    void release(){contact=false;if(input)input({},false,false,false);}
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.fillRect(rect(),couchStyle?QBrush(canvasBackground):palette().window());const QRectF a=area();
        if(pad && !tabletArt.isNull()) {
            p.setRenderHint(QPainter::SmoothPixmapTransform);
            p.drawImage(tabletFrame(),tabletArt);
        } else p.fillRect(a,QColor(230,230,224));
        if(!image.isNull())p.drawImage(a,image);
        if(zones&&!pad){p.save();p.setClipRect(a);p.translate(a.topLeft());p.scale(a.width()/page.bounds.width(),a.height()/page.bounds.height());p.translate(-page.bounds.topLeft());
            // Cosmetic double outline stays readable over both bright and dark page art.
            QPen outline(QColor(20,35,45,230));outline.setCosmetic(true);outline.setWidthF(4);
            p.setPen(outline);p.setBrush(QColor(0,210,235,38));
            for(const auto& z:page.zones)p.drawRect(z.bounds);
            QPen highlight(QColor(100,245,255));highlight.setCosmetic(true);highlight.setWidthF(2);
            p.setPen(highlight);p.setBrush(Qt::NoBrush);
            for(const auto& z:page.zones)p.drawRect(z.bounds);
            p.restore();}
        if(!pad){p.setPen(QColor(110,110,110));p.drawRect(a);
            if(image.isNull()) {
                const QString text=loading?trp("Загрузка изображения…"):trp("Изображение страницы отсутствует");
                const QRectF label=QRectF(rect()).adjusted(16,16,-16,-16);
                p.setPen(QColor(55,55,55));p.drawText(label,Qt::AlignCenter|Qt::TextWordWrap,text);
            }
        }
        drawCursor(p);
    }
    void drawCursor(QPainter& p) {
        if(!cursorVisible)return;
        const QRectF a=area();const QPointF pos(a.x()+cursor.x()*a.width(),a.y()+cursor.y()*a.height());
        p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(Qt::black,4));p.setBrush(contact?QColor(245,80,70,200):QColor(255,255,255,80));p.drawEllipse(pos,7,7);
        p.setPen(QPen(contact?QColor(255,120,100):QColor(100,245,255),2));p.drawEllipse(pos,7,7);
        p.drawLine(pos+QPointF(-12,0),pos+QPointF(-4,0));p.drawLine(pos+QPointF(4,0),pos+QPointF(12,0));
        p.drawLine(pos+QPointF(0,-12),pos+QPointF(0,-4));p.drawLine(pos+QPointF(0,4),pos+QPointF(0,12));
    }
    void pointer(QMouseEvent* e){const QRectF a=area();bool inside=a.contains(e->position())&&rect().contains(e->position().toPoint());
        QPointF raw(page.bounds.x()+(e->position().x()-a.x())*page.bounds.width()/a.width(),page.bounds.y()+(e->position().y()-a.y())*page.bounds.height()/a.height());
        if(input)input(raw,inside,inside&&(e->buttons()&Qt::LeftButton),inside&&(e->buttons()&Qt::RightButton));}
    void mousePressEvent(QMouseEvent* e) override {if(activated)activated();setFocus();cursorVisible=false;if(e->button()==Qt::MiddleButton){dragging=true;lastPan=e->position();release();}else pointer(e);}
    void mouseMoveEvent(QMouseEvent* e) override {cursorVisible=false;if(dragging){pan+=e->position()-lastPan;lastPan=e->position();update();}else pointer(e);}
    void mouseReleaseEvent(QMouseEvent* e) override {if(e->button()==Qt::MiddleButton)dragging=false;else pointer(e);}
    void leaveEvent(QEvent*) override {if(!dragging)release();}
    void hideEvent(QHideEvent*) override {release();dragging=false;}
    void wheelEvent(QWheelEvent* e) override {zoom=std::clamp(zoom*(e->angleDelta().y()>0?1.15:1/1.15),1.0,4.0);if(zoom==1)pan={};release();update();if(zoomChanged)zoomChanged(zoom);e->accept();}
};
// Paint selection inside the existing control. A separate QWidget overlay can
// become a native child over the entire panel on Windows and intercept hit tests
// even when Qt's childAt skips it via WA_TransparentForMouseEvents.
struct PanelFocus {
    bool highlighted=false;QColor highlightColor=OsdPalette::accent();
    void paintFocus(QPainter& painter,const QRect& rect)const {
        if(!highlighted)return;
        painter.setRenderHint(QPainter::Antialiasing);painter.setPen(QPen(highlightColor,3));painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(rect.adjusted(2,2,-2,-2),5,5);
    }
};
class PanelButton final:public QPushButton,public PanelFocus {
public:using QPushButton::QPushButton;
protected:void paintEvent(QPaintEvent* event)override{QPushButton::paintEvent(event);QPainter painter(this);paintFocus(painter,rect());}
};
class PanelCheckBox final:public QCheckBox,public PanelFocus {
public:using QCheckBox::QCheckBox;
protected:void paintEvent(QPaintEvent* event)override{QCheckBox::paintEvent(event);QPainter painter(this);paintFocus(painter,rect());}
};
// Library-style tabs paint their state without changing layout metrics or fonts.
class PanelTab final:public QPushButton {
public:
    bool dark=true,selected=false,back=false;
    explicit PanelTab(const QString& text,QWidget* parent):QPushButton(text,parent){setMouseTracking(true);}
    void paintEvent(QPaintEvent*)override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const QColor accent=dark?OsdPalette::accent():OsdPalette::lightAccent();
        const QColor fg=dark?OsdPalette::text():QColor(23,39,55);
        const QRect r=rect().adjusted(2,2,-2,-2);
        if(isDown())p.fillRect(r,dark?QColor(52,100,110):QColor(174,222,230));
        else if(selected||underMouse())p.fillRect(r,dark?QColor(36,61,68):QColor(216,239,242));
        if(back) {
            p.setPen(QPen(selected?accent:fg,2));
            const QPointF arrow(r.center().x()-9,r.center().y());
            p.drawLine(arrow+QPointF(7,-6),arrow);p.drawLine(arrow,arrow+QPointF(7,6));p.drawLine(arrow,arrow+QPointF(18,0));return;
        }
        p.setPen(isChecked()?accent:fg);p.drawText(r.adjusted(6,0,-6,-5),Qt::AlignCenter,text());
        if(isChecked()||selected){p.setPen(QPen(accent,3));p.drawLine(r.bottomLeft(),r.bottomRight());}
    }
};
class PanelSlider final:public QSlider,public PanelFocus {
public:
    bool dark=true;
    explicit PanelSlider(QWidget* parent):QSlider(Qt::Horizontal,parent){setMouseTracking(true);}
    void paintEvent(QPaintEvent*)override {
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const QColor accent=isEnabled()?(dark?OsdPalette::accent():OsdPalette::lightAccent()):OsdPalette::border();
        const double left=10,right=std::max(10,width()-10),y=height()/2.0;
        const double x=left+(right-left)*(value()-minimum())/std::max(1,maximum()-minimum());
        p.setPen(QPen(OsdPalette::border(),5,Qt::SolidLine,Qt::RoundCap));p.drawLine(QPointF(left,y),QPointF(right,y));
        p.setPen(QPen(accent,5,Qt::SolidLine,Qt::RoundCap));p.drawLine(QPointF(left,y),QPointF(x,y));
        p.setPen(Qt::NoPen);p.setBrush(accent);p.drawEllipse(QPointF(x,y),isSliderDown()?9:7,isSliderDown()?9:7);paintFocus(p,rect());
    }
    void pointer(QMouseEvent* e){const double fraction=std::clamp((e->position().x()-10)/std::max(1,width()-20),0.0,1.0);setValue(minimum()+qRound(fraction*(maximum()-minimum())));update();}
    void mousePressEvent(QMouseEvent* e)override{if(e->button()!=Qt::LeftButton){e->ignore();return;}setSliderDown(true);pointer(e);e->accept();}
    void mouseMoveEvent(QMouseEvent* e)override{if(isSliderDown())pointer(e);}
    void mouseReleaseEvent(QMouseEvent* e)override{if(e->button()==Qt::LeftButton){setSliderDown(false);update();e->accept();}}
};
// Only unordered logical button groups use this layout. Physical layouts
// (direction pad, phone, keyboard, mouse buttons) keep their explicit positions.
class PanelButtonGrid final:public QLayout {
public:
    explicit PanelButtonGrid(QWidget* parent):QLayout(parent){setContentsMargins(0,0,0,0);setSpacing(6);}
    ~PanelButtonGrid()override{while(auto* item=takeAt(0))delete item;}
    void addItem(QLayoutItem* item)override{items_.append(item);invalidate();}
    int count()const override{return items_.size();}
    QLayoutItem* itemAt(int i)const override{return items_.value(i);}
    QLayoutItem* takeAt(int i)override{return i>=0&&i<items_.size()?items_.takeAt(i):nullptr;}
    Qt::Orientations expandingDirections()const override{return Qt::Horizontal;}
    bool hasHeightForWidth()const override{return true;}
    QSize minimumSize()const override{return cellSize();}
    QSize sizeHint()const override{const int w=cellSize().width()*std::min(6,visibleCount())+spacing()*std::max(0,std::min(6,visibleCount())-1);return {w,heightForWidth(w)};}
    int heightForWidth(int width)const override {
        const int count=visibleCount();if(!count)return 0;
        const auto cell=cellSize();const int rows=(count+columns(width)-1)/columns(width);
        return rows*cell.height()+(rows-1)*spacing();
    }
    void setGeometry(const QRect& rect)override {
        QLayout::setGeometry(rect);const int count=visibleCount();if(!count)return;
        const auto cell=cellSize();const int cols=columns(rect.width());
        const int left=rect.x()+std::max(0,(rect.width()-cols*cell.width()-(cols-1)*spacing())/2);
        int index=0;
        for(auto* item:items_)if(!item->isEmpty()){
            item->setGeometry(QRect(left+(index%cols)*(cell.width()+spacing()),rect.y()+(index/cols)*(cell.height()+spacing()),cell.width(),cell.height()));++index;
        }
    }
private:
    QList<QLayoutItem*> items_;
    int visibleCount()const{int count=0;for(auto* item:items_)if(!item->isEmpty())++count;return count;}
    QSize cellSize()const{QSize cell(1,1);for(auto* item:items_)if(!item->isEmpty())cell=cell.expandedTo(item->sizeHint().expandedTo(item->minimumSize()));return cell;}
    int columns(int width)const{return std::max(1,std::min(visibleCount(),(width+spacing())/std::max(1,cellSize().width()+spacing())));}
};
// Gutters belong to the scroll container, not an overlay above its controls.
// Hidden native bars still own the range; selection and wheel scrolling reuse it.
class PanelScrollFrame final:public QWidget {
public:
    QScrollArea* area;
    explicit PanelScrollFrame(QWidget* parent):QWidget(parent),area(new QScrollArea(this)){
        setObjectName("picoScrollHints");setAutoFillBackground(true);
        auto* layout=new QVBoxLayout(this);layout->setContentsMargins(18,18,18,18);layout->addWidget(area);
        area->setFrameShape(QFrame::NoFrame);area->setWidgetResizable(true);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        for(auto* bar:{area->horizontalScrollBar(),area->verticalScrollBar()}){
            QObject::connect(bar,&QScrollBar::valueChanged,this,[this]{updateHints();});
            QObject::connect(bar,&QScrollBar::rangeChanged,this,[this]{updateHints();});
        }
    }
protected:
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.setRenderHint(QPainter::Antialiasing);
        const bool dark=palette().color(QPalette::Window).lightness()<128;
        p.setPen(QPen(dark?OsdPalette::secondaryText():QColor(84,105,126),2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        const auto* h=area->horizontalScrollBar();const auto* v=area->verticalScrollBar();
        const qreal x=width()/2.0,y=height()/2.0;
        if(h->value()>h->minimum())p.drawPolyline(QPolygonF{QPointF(12,y-7),QPointF(6,y),QPointF(12,y+7)});
        if(h->value()<h->maximum())p.drawPolyline(QPolygonF{QPointF(width()-12,y-7),QPointF(width()-6,y),QPointF(width()-12,y+7)});
        if(v->value()>v->minimum())p.drawPolyline(QPolygonF{QPointF(x-7,12),QPointF(x,6),QPointF(x+7,12)});
        if(v->value()<v->maximum())p.drawPolyline(QPolygonF{QPointF(x-7,height()-12),QPointF(x,height()-6),QPointF(x+7,height()-12)});
    }
private:
    void updateHints(){update(0,0,width(),18);update(0,height()-18,width(),18);update(0,18,18,height()-36);update(width()-18,18,18,height()-36);}
};
struct Key {const char* label;int qt;unsigned scan;};
const Key keys[]={
    {"1",Qt::Key_1,0x16},{"2",Qt::Key_2,0x1e},{"3",Qt::Key_3,0x26},{"4",Qt::Key_4,0x25},{"5",Qt::Key_5,0x2e},{"6",Qt::Key_6,0x36},{"7",Qt::Key_7,0x3d},{"8",Qt::Key_8,0x3e},{"9",Qt::Key_9,0x46},{"0",Qt::Key_0,0x45},
    {"Q",Qt::Key_Q,0x15},{"W",Qt::Key_W,0x1d},{"E",Qt::Key_E,0x24},{"R",Qt::Key_R,0x2d},{"T",Qt::Key_T,0x2c},{"Y",Qt::Key_Y,0x35},{"U",Qt::Key_U,0x3c},{"I",Qt::Key_I,0x43},{"O",Qt::Key_O,0x44},{"P",Qt::Key_P,0x4d},
    {"A",Qt::Key_A,0x1c},{"S",Qt::Key_S,0x1b},{"D",Qt::Key_D,0x23},{"F",Qt::Key_F,0x2b},{"G",Qt::Key_G,0x34},{"H",Qt::Key_H,0x33},{"J",Qt::Key_J,0x3b},{"K",Qt::Key_K,0x42},{"L",Qt::Key_L,0x4b},{"Enter",Qt::Key_Return,0x5a},
    {"Z",Qt::Key_Z,0x1a},{"X",Qt::Key_X,0x22},{"C",Qt::Key_C,0x21},{"V",Qt::Key_V,0x2a},{"B",Qt::Key_B,0x32},{"N",Qt::Key_N,0x31},{"M",Qt::Key_M,0x3a},{"Space",Qt::Key_Space,0x29},{"Back",Qt::Key_Backspace,0x66},{"Esc",Qt::Key_Escape,0x76},
    {"-",Qt::Key_Minus,0x4e},{"^",Qt::Key_Equal,0x55},{"Yen",Qt::Key_Backslash,0x6a},{"@",Qt::Key_At,0x54},{"[",Qt::Key_BracketLeft,0x5b},{";",Qt::Key_Semicolon,0x4c},{":",Qt::Key_Colon,0x52},{"]",Qt::Key_BracketRight,0x5d},{",",Qt::Key_Comma,0x41},{".",Qt::Key_Period,0x49},
    {"/",Qt::Key_Slash,0x4a},{"Ro",0,0x51},{"Caps",Qt::Key_CapsLock,0x58},{"Ins",Qt::Key_Insert,0x81},{"Del",Qt::Key_Delete,0x85},{"Sound",0,0x67},{"Home",Qt::Key_Home,0x64},{"Kana",0,0x13},{"Romaji",0,0x17},{"Ctrl",Qt::Key_Control,0x14},
    {"Fn",0,0x11},{"Up",Qt::Key_Up,0x75},{"Down",Qt::Key_Down,0x72},{"Left",Qt::Key_Left,0x6b},{"Right",Qt::Key_Right,0x74}
};
template<typename T,typename Work>QFuture<T> background(Work work) {
    auto promise=std::make_shared<QPromise<T>>();promise->start();auto future=promise->future();
    QThreadPool::globalInstance()->start(QRunnable::create([promise,work=std::move(work)]() mutable {
        if(!promise->isCanceled())promise->addResult(work(*promise));
        promise->finish();
    }));return future;
}
}
// Two independent widget trees use the same factory and Pico model. Only their
// handles are exchanged when changing presentation; widgets never move between
// a desktop top-level window and the couch panel.
struct PicoPanels {
    QPointer<QWidget> book,tablet,devices;Surface *bookSurface=nullptr,*padSurface=nullptr;
    QLabel* pageLabel=nullptr;QPushButton *previousPage=nullptr,*nextPage=nullptr;QLabel* message=nullptr;QCheckBox* physical=nullptr;QWidget* accessoryBox=nullptr;
    QWidget *keyboardBox=nullptr,*voiceBox=nullptr,*mouseBox=nullptr;QPushButton* microphone=nullptr;QPushButton* shiftButton=nullptr;QLabel* deviceHint=nullptr;QCheckBox* zonesToggle=nullptr;
    std::array<QPushButton*,24> accessoryButtons{};
    std::array<bool,3> desktopVisible{true,true,false};bool windowsPlaced=false;int shownPage=-1;
    void destroy(){delete book;delete tablet;delete devices;}
};
struct PicoWindows::Impl : PicoPanels {
    PicoWindows* owner;EmulationSession& session;QString root;QWidget* main;
    QWidget *host=nullptr;QPointer<QWidget> workspace;QStackedWidget* stack=nullptr;
    std::array<QScrollArea*,3> scrolls{};std::array<PanelTab*,3> tabs{};
    QPushButton *penControl=nullptr;PanelTab* hidePanels=nullptr;
    bool pointerControls=false;
    bool mouseControl=false;unsigned mouseButtons=0;
    QLabel *workspaceHint=nullptr,*zoomLabel=nullptr,*widthLabel=nullptr;PanelSlider *panelSize=nullptr,*zoomSlider=nullptr;QPointer<QWidget> focusControl;
    QPointer<QWidget> selected;QPointer<QAbstractButton> pressedButton;
    bool couch=false,suspended=false,wanted=true,navigating=true,dark=true,themeApplied=false;
    QString confirmHint,backHint,menuHint,penHint;
    QString sizedNavigationHint,sizedMouseHint,sizedPenHint;QFont hintFont;int hintWidth=0;
    int tab=0,fontPixels=0,widthPercent=50;
    PicoPanels inactivePanels; // Hidden presentation; no loader, timer or input producer.
    QFutureWatcher<PicoBook::Book> bookJob;QFutureWatcher<QImage> imageJob;QTimer pageTimer;
    QByteArray hash,loadingHash;QString wantedImage,loadingImage;unsigned profile=0;int page=0;
    PicoBook::Book data;QByteArray input=QByteArray(32,0);QVector<unsigned> heldKeys;
    bool bookReady=false,pendingBook=false,physicalEnabled=false,redButton=false,penRed=false;
    Impl(PicoWindows* o,EmulationSession& s,QString path,QWidget* m):owner(o),session(s),root(std::move(path)),main(m) {
        input[1]=char(255);bookJob.setParent(o);imageJob.setParent(o);pageTimer.setParent(o);
        QObject::connect(&bookJob,&QFutureWatcher<PicoBook::Book>::finished,o,[this]{
            if(!bookJob.isCanceled() && loadingHash==hash && !hash.isEmpty()) {
                data=bookJob.result();bookReady=true;page=0;message->setText(data.error.isEmpty()?(data.title+(data.coverage=="partial"?QStringLiteral(" · ")+trp("Зоны разобраны частично"):QString())):Localization::text(data.error));refreshPage();
            }
            bookJob.setFuture(QFuture<PicoBook::Book>());
            if(pendingBook)loadBook();
        });
        QObject::connect(&imageJob,&QFutureWatcher<QImage>::finished,o,[this]{
            if(!imageJob.isCanceled()&&loadingImage==wantedImage&&bookVisible()){bookSurface->image=imageJob.result();bookSurface->loading=false;bookSurface->update();}
            imageJob.setFuture(QFuture<QImage>());
            if(bookVisible() && (wantedImage!=loadingImage || bookSurface->loading))loadImage();
        });
        pageTimer.setObjectName(QStringLiteral("picoPageTimer"));pageTimer.setInterval(100);QObject::connect(&pageTimer,&QTimer::timeout,o,[this]{
            syncPage();
        });
    }
    void send(){if(profile){input[0]=1;session.setPicoInput(input);input[1]=char(255);input[19]=0;}}
    QWidget* window(const QString& title){
        QWidget* w;
        // Keep the couch tree under the video host from birth. Reparenting from
        // the main HWND into its native video child promotes sibling widgets
        // to HWNDs on Windows, splitting the menu from the shared GL surface.
        if(couch)w=new QWidget(host);
        else {auto* dialog=new QDialog(main,Qt::Window|Qt::WindowTitleHint|Qt::WindowSystemMenuHint|Qt::WindowCloseButtonHint|Qt::CustomizeWindowHint);dialog->setModal(false);w=dialog;}
        w->setWindowTitle(title);w->hide();return w;
    }
    void pen(Surface* surface,QPointF raw,bool near,bool down,bool red) {
        penRed=red;
        input[2]=char((uint8_t(input[2])&16)|(near?2:0)|(down?1:0)|((penRed||redButton)?8:0)|(surface->pad?4:0));
        qToLittleEndian<quint16>(quint16(std::clamp(int(raw.x()),0,1023)),input.data()+4);
        qToLittleEndian<quint16>(quint16(std::clamp(int(raw.y()),0,1023)),input.data()+6);send();
    }
    void key(unsigned scan,bool pressed) {
        if(scan==0x12){input[18]=pressed?0x12:0;send();return;}
        heldKeys.removeAll(scan);if(pressed)heldKeys.append(scan);
        input[17]=heldKeys.isEmpty()?0:char(heldKeys.back());send();
    }
    void release(){if(mouseButtons){mouseButtons=0;emit owner->mouseButtonsChanged(0);}redButton=penRed=false;if(shiftButton){QSignalBlocker block(shiftButton);shiftButton->setChecked(false);}heldKeys.clear();input[2]=0;input[3]=0;for(int i=8;i<=19;++i)input[i]=0;send();}
    void endPress() {
        if(pressedButton){auto b=pressedButton;pressedButton=nullptr;b->setDown(false);emit b->released();}
    }
    Surface* surface()const{return tab==0?bookSurface:tab==1?padSurface:nullptr;}
    bool visible()const{return couch&&profile&&workspace&&workspace->isVisible();}
    void hints() {
        if(!workspaceHint)return;
#ifdef Q_OS_ANDROID
        workspaceHint->setVisible(!confirmHint.isEmpty() && !backHint.isEmpty());
#endif
        const QString navigation=trp("%1 — выбрать · %2 — назад").arg(confirmHint,backHint);
        const QString mouse=trp("Направления меню / правый стик — мышь · %1 — левая кнопка · %2 — назад").arg(confirmHint,backHint);
        const QString pen=trp("Направления меню / правый стик — перо · %1 — нажатие · %2 — назад").arg(confirmHint,backHint);
        // Reserve the same footer height for navigation and live input. Entering
        // pen mode must not resize the page and look like another zoom step.
        const int width=std::max(1,workspace->width()-32);
        if(width!=hintWidth || hintFont!=workspaceHint->font() || navigation!=sizedNavigationHint || mouse!=sizedMouseHint || pen!=sizedPenHint) {
            hintWidth=width;hintFont=workspaceHint->font();sizedNavigationHint=navigation;sizedMouseHint=mouse;sizedPenHint=pen;
            int height=52;
            for(const auto& text:{navigation,mouse,pen})height=std::max(height,workspaceHint->fontMetrics().boundingRect(QRect(0,0,width,1000),Qt::TextWordWrap,text).height()+4);
            workspaceHint->setFixedHeight(height);
        }
        const auto text=navigating?navigation:mouseControl?mouse:pen;
        if(workspaceHint->text()!=text)workspaceHint->setText(text);
        if(penControl)penControl->setText(navigating?trp("Управлять пером"):trp("Вернуться к панели"));
    }
    bool returnToPanel() {
        if(!visible()||navigating)return false;
        mode(true);
        select(tab<2?penControl:devices->findChild<QPushButton*>("picoControlMouse"));
        hints();return true;
    }
    void select(QWidget* widget) {
        if(!widget || !workspace)return;
        selected=widget;
        if(visible())for(auto* scroll:scrolls)if(scroll->isAncestorOf(widget))scroll->ensureWidgetVisible(widget,8,8);
        ring();
    }
    void ring() {
        if(!workspace)return;
        bool onTab=false;
        for(auto* t:tabs){t->selected=visible()&&(navigating||pointerControls)&&selected==t;onTab|=selected==t;t->update();}
        hidePanels->selected=visible()&&(navigating||pointerControls)&&selected==hidePanels;hidePanels->update();onTab|=selected==hidePanels;
        QWidget* next=visible()&&(navigating||pointerControls)&&!onTab&&selected&&selected->isVisibleTo(workspace)?selected.data():nullptr;
        if(focusControl!=next) {
            if(auto* focus=dynamic_cast<PanelFocus*>(focusControl.data())){focus->highlighted=false;focusControl->update();}
            focusControl=next;
        }
        if(auto* focus=dynamic_cast<PanelFocus*>(focusControl.data())) {
            const QColor accent=dark?OsdPalette::accent():OsdPalette::lightAccent();
            if(!focus->highlighted || focus->highlightColor!=accent){focus->highlighted=true;focus->highlightColor=accent;focusControl->update();}
        }
    }
    void mode(bool navigation) {
        if(navigating==navigation){endPress();return;}
        endPress();release();navigating=navigation;pointerControls=false;
        if(bookSurface)bookSurface->cursorVisible=false;
        if(padSurface)padSurface->cursorVisible=false;
        if(!navigation&&!mouseControl&&surface())surface()->moveCursor(0,0);
        hints();ring();emit owner->workspaceChanged();
    }
    void geometry() {
        if(!workspace||!host)return;
        const int width=std::max(280,host->width()*widthPercent/100);
        workspace->setGeometry(std::max(0,host->width()-width),0,std::min(width,host->width()),host->height());
        const int pixels=std::clamp(host->height()/40,18,32);
        if(fontPixels!=pixels){
            fontPixels=pixels;QFont font=workspace->font();font.setPixelSize(pixels);workspace->setFont(font);
            for(auto* child:workspace->findChildren<QWidget*>())child->setFont(font);
            for(auto* b:workspace->findChildren<QPushButton*>()) {
                int width=0;for(const auto& line:b->text().split('\n'))width=std::max(width,b->fontMetrics().horizontalAdvance(line));
                if(!width)continue;
                if(b->objectName().startsWith("picoKey"))b->setMinimumWidth(width+14);
                else if(b->maximumWidth()<QWIDGETSIZE_MAX)b->setFixedWidth(std::max(b->objectName().startsWith("picoAccessory")?82:36,width+16));
                if(b->maximumHeight()<QWIDGETSIZE_MAX)b->setFixedHeight(std::max(30,b->fontMetrics().height()+12));
            }
        }
        ring();emit owner->workspaceChanged();
    }
    void setTab(int index) {
        if(!workspace)return;
        endPress();release();mouseControl=false;pointerControls=false;tab=std::clamp(index,0,2);
        stack->setCurrentIndex(tab);geometry();
        for(int i=0;i<3;++i)tabs[i]->setChecked(i==tab);
        penControl->setVisible(tab<2);
        zoomSlider->setEnabled(tab<2);zoomLabel->setEnabled(tab<2);
        {QSignalBlocker block(zoomSlider);zoomSlider->setValue(surface()?int(surface()->zoom*100):100);}updateScaleLabels();
        navigating=true;hints();bookVisibilityChanged();
        if(tab==1&&padSurface->tabletArt.isNull())padSurface->tabletArt.load(QStringLiteral(":/controllers/pico-tablet.png"));
        select(tabs[tab]);emit owner->workspaceChanged();
    }
    void showWorkspace(int index) {
        wanted=true;if(!workspace)return;
        workspace->setVisible(couch&&profile&&!suspended);
        geometry();setTab(index);workspace->raise();
    }
    void theme() {
        if(!workspace||!couch)return;
        const auto bg=dark?OsdPalette::panel():QColor(245,248,251);
        const auto fg=dark?OsdPalette::text():QColor(23,39,55);
        const auto accent=dark?OsdPalette::accent():OsdPalette::lightAccent();
        QPalette pal=workspace->palette();pal.setColor(QPalette::Window,bg);pal.setColor(QPalette::WindowText,fg);
        pal.setColor(QPalette::Button,bg.lighter(dark?145:97));pal.setColor(QPalette::ButtonText,fg);
        pal.setColor(QPalette::Text,fg);pal.setColor(QPalette::Base,bg);pal.setColor(QPalette::Highlight,accent);
        for(auto* t:tabs){t->dark=dark;t->update();}hidePanels->dark=dark;hidePanels->update();
        for(auto* slider:{zoomSlider,panelSize}){slider->dark=dark;slider->update();}
        for(auto* w:{book.data(),tablet.data(),devices.data()})if(w)w->setPalette(pal);
        for(auto* area:scrolls)if(area)area->parentWidget()->setPalette(pal);
        workspace->setPalette(pal);workspace->setAutoFillBackground(true);
        for(auto* surface:{bookSurface,padSurface}){surface->couchStyle=couch;surface->canvasBackground=bg;surface->update();}
        workspace->setStyleSheet(QStringLiteral(
            "QWidget{color:%4;} QDialog,QScrollArea,QStackedWidget{background:%3;} "
            "QPushButton{padding:7px;border:1px solid %1;border-radius:6px;background:%3;} "
            "QPushButton:hover,QPushButton:checked{border:1px solid %2;background:%5;} "
            "QPushButton:pressed{border:1px solid %2;background:%6;} QPushButton:disabled,QLabel:disabled{color:%1;} "
            "QScrollArea{border:0;} QToolTip{color:%3;background:%2;} "
            "QCheckBox::indicator{width:18px;height:18px;border:1px solid %1;border-radius:3px;} "
            "QCheckBox::indicator:checked{background:%2;border:1px solid %2;}")
            .arg(OsdPalette::border().name(),accent.name(),bg.name(),fg.name(),
                 (dark?QColor(36,61,68):QColor(216,239,242)).name(),(dark?QColor(52,100,110):QColor(174,222,230)).name()));
        themeApplied=true;ring();workspace->update();
    }
    void embed() {
        create();
        if(!workspace) {
            workspace=new QWidget(host);workspace->setObjectName("picoWorkspace");workspace->setFocusPolicy(Qt::StrongFocus);
            auto* outer=new QVBoxLayout(workspace);outer->setContentsMargins(16,12,16,12);outer->setSpacing(12);auto* bar=new QHBoxLayout;
            const char* names[]={"Книга","Планшет","Устройства"};
            for(int i=0;i<3;++i){tabs[i]=new PanelTab(trp(names[i]),workspace);tabs[i]->setCheckable(true);tabs[i]->setMinimumHeight(44);tabs[i]->setObjectName(QStringLiteral("picoPanelTab%1").arg(i));bar->addWidget(tabs[i]);QObject::connect(tabs[i],&QPushButton::clicked,owner,[this,i]{setTab(i);});}
            auto* close=hidePanels=new PanelTab({},workspace);close->back=true;close->setFixedWidth(44);close->setMinimumHeight(44);close->setAccessibleName(trp("Назад"));close->setToolTip(trp("Назад"));close->setObjectName("picoHidePanels");bar->addWidget(close);
            QObject::connect(close,&QPushButton::clicked,owner,[this]{owner->setWorkspaceOpen(false);});outer->addLayout(bar);
            auto* controls=new QHBoxLayout;penControl=new PanelButton(trp("Управлять пером"),workspace);penControl->setObjectName("picoControlPen");controls->addWidget(penControl);
            QObject::connect(penControl,&QPushButton::clicked,owner,[this]{if(!returnToPanel())mode(false);});
            outer->addLayout(controls);
            stack=new QStackedWidget(workspace);outer->addWidget(stack,1);
            for(int i=0;i<3;++i){auto* frame=new PanelScrollFrame(stack);scrolls[i]=frame->area;stack->addWidget(frame);QObject::connect(scrolls[i]->verticalScrollBar(),&QScrollBar::valueChanged,owner,[this]{ring();});QObject::connect(scrolls[i]->horizontalScrollBar(),&QScrollBar::valueChanged,owner,[this]{ring();});}
#ifdef Q_OS_ANDROID
            // Only the accessory page scrolls by touch. Book and tablet
            // gestures belong to the pen and the page zoom controls.
            auto* accessories=scrolls[2];
            auto trackOverflow=[accessories] {
                auto* viewport=accessories->viewport();
                const bool overflow=accessories->verticalScrollBar()->maximum()>0 ||
                                    accessories->horizontalScrollBar()->maximum()>0;
                if (overflow && !QScroller::grabbedGesture(viewport))
                    QScroller::grabGesture(viewport,QScroller::TouchGesture);
                else if (!overflow && QScroller::grabbedGesture(viewport))
                    QScroller::ungrabGesture(viewport);
            };
            for(auto* bar:{accessories->verticalScrollBar(),accessories->horizontalScrollBar()})
                QObject::connect(bar,&QScrollBar::rangeChanged,accessories,trackOverflow);
#endif
            auto* scales=new QGridLayout;scales->setHorizontalSpacing(16);
            zoomLabel=new QLabel(workspace);zoomSlider=new PanelSlider(workspace);zoomSlider->setObjectName("picoZoom");zoomSlider->setRange(100,400);zoomSlider->setSingleStep(25);zoomSlider->setValue(100);zoomSlider->setAccessibleName(trp("Масштаб"));zoomSlider->setMinimumHeight(32);
            panelSize=new PanelSlider(workspace);panelSize->setObjectName("picoPanelWidth");panelSize->setRange(40,75);panelSize->setSingleStep(5);panelSize->setValue(widthPercent);panelSize->setAccessibleName(trp("Ширина панели"));panelSize->setMinimumHeight(32);widthLabel=new QLabel(workspace);
            scales->addWidget(zoomLabel,0,0);scales->addWidget(zoomSlider,0,1);scales->addWidget(widthLabel,1,0);scales->addWidget(panelSize,1,1);scales->setColumnStretch(1,1);outer->addLayout(scales);
            QObject::connect(panelSize,&QSlider::valueChanged,owner,[this](int value){owner->setWorkspaceWidthPercent(value);});
            QObject::connect(zoomSlider,&QSlider::valueChanged,owner,[this](int value){if(auto* s=surface()){s->zoom=value/100.0;if(value==100)s->pan={};s->update();}updateScaleLabels();});
            workspaceHint=new QLabel(workspace);workspaceHint->setWordWrap(true);workspaceHint->setMinimumHeight(52);workspaceHint->setObjectName("picoWorkspaceHint");outer->addWidget(workspaceHint);
            workspace->hide();theme();
        }
        QWidget* windows[]={book,tablet,devices};
        for(int i=0;i<3;++i){if(scrolls[i]->widget()==windows[i]){windows[i]->show();continue;}windows[i]->hide();scrolls[i]->setWidget(windows[i]);windows[i]->show();}
        for(auto* child:workspace->findChildren<QWidget*>())child->setMouseTracking(true);
        workspace->setMouseTracking(true);
        for(auto* button:workspace->findChildren<QAbstractButton*>())button->setFocusPolicy(Qt::NoFocus);
        for(auto* combo:workspace->findChildren<QComboBox*>())combo->setFocusPolicy(Qt::NoFocus);
        book->findChild<QPushButton*>("picoToggleTablet")->hide();book->findChild<QPushButton*>("picoToggleDevices")->hide();
        physical->hide();deviceHint->hide();
        devices->findChild<QPushButton*>("picoControlMouse")->show();
        // The labels already carry both legends. No native popup inside couch mode.
        devices->findChild<QComboBox*>("picoKeyboardLegends")->hide();
        bookSurface->activated=[this]{mode(false);};padSurface->activated=[this]{mode(false);};
        for(auto* s:{bookSurface,padSurface})s->zoomChanged=[this](double value){QSignalBlocker block(zoomSlider);zoomSlider->setValue(int(value*100));updateScaleLabels();};
        bookSurface->couchStyle=padSurface->couchStyle=true;
        fontPixels=0;theme();showWorkspace(tab);
    }
    void placeDesktop() {
        if(couch||windowsPlaced||!book)return;
        const QRect available=main->screen()->availableGeometry();
        const int combined=book->frameGeometry().width()+tablet->frameGeometry().width()+8;
        const int x=std::clamp(book->frameGeometry().left(),available.left(),std::max(available.left(),available.right()-combined+1));
        const int y=std::clamp(book->frameGeometry().top(),available.top(),std::max(available.top(),available.bottom()-book->frameGeometry().height()+1));
        book->move(x,y);tablet->move(std::min(x+book->frameGeometry().width()+8,std::max(available.left(),available.right()-tablet->frameGeometry().width()+1)),y);
        windowsPlaced=true;
    }
    void changePresentation(bool enabled,QWidget* newHost) {
        endPress();release();if(physical)physical->setChecked(false);
        if(book) {
            if(!couch)desktopVisible={book->isVisible(),tablet->isVisible(),devices->isVisible()};
            // Hidden presentations retain UI state, not decoded page/tablet images.
            book->hide();tablet->hide();devices->hide();bookSurface->image={};padSurface->tabletArt={};
        }
        if(workspace){workspace->hide();ring();}
        pageTimer.stop();imageJob.cancel();
        std::swap(static_cast<PicoPanels&>(*this),inactivePanels);
        couch=enabled;host=newHost;physicalEnabled=false;
        if(!profile)return;
        const bool firstUse=!book;
        configureControls();if(firstUse)devices->adjustSize();refreshPager();
        message->setText(bookReady?(data.error.isEmpty()?data.title:Localization::text(data.error)):trp("Загрузка страниц Pico…"));
        if(shownPage!=page){bookSurface->page=data.pages[page];shownPage=page;bookSurface->pan={};bookSurface->zoom=1;}
        if(couch) {const bool open=wanted;embed();if(!open)owner->setWorkspaceOpen(false);}
        else {QWidget* windows[]={book,tablet,devices};for(int i=0;i<3;++i)windows[i]->setVisible(desktopVisible[i]);placeDesktop();bookVisibilityChanged();}
    }
    QList<QWidget*> controls()const {
        QList<QWidget*> result;
        if(!workspace)return result;
        for(auto* w:workspace->findChildren<QWidget*>())if((qobject_cast<QAbstractButton*>(w)||qobject_cast<QSlider*>(w))&&w->isVisibleTo(workspace)&&w->isEnabled())result.push_back(w);
        return result;
    }
    void updateScaleLabels() {
        if(!panelSize)return;
        zoomLabel->setText(trp("Масштаб: %1%").arg(zoomSlider->value()));
        widthLabel->setText(trp("Ширина панели: %1%").arg(panelSize->value()));
    }
    QList<QList<QWidget*>> navigationRows()const {
        QList<QList<QWidget*>> rows{{tabs[0],tabs[1],tabs[2],hidePanels}};
        auto add=[&](QList<QWidget*> row){row.removeIf([&](QWidget* w){return !w||!w->isVisibleTo(workspace)||!w->isEnabled();});if(!row.isEmpty())rows.append(row);};
        add({penControl});
        if(tab==0)add({previousPage,nextPage,zonesToggle});
        if(tab==2) {
            auto list=controls();list.removeIf([&](QWidget* w){return !devices->isAncestorOf(w);});
            // Visible rows, independent of accessory/group ownership. Tall keys
            // (Enter, call) belong to their first row, not every row they span.
            int lineHeight=40;for(auto* w:list)lineHeight=std::min(lineHeight,w->height());
            auto position=[&](QWidget* w){auto p=w->mapTo(devices,QPoint());return QPoint(p.x()+w->width()/2,p.y()+std::min(lineHeight,w->height())/2);};
            std::stable_sort(list.begin(),list.end(),[&](QWidget* a,QWidget* b){const auto pa=position(a),pb=position(b);return pa.y()==pb.y()?pa.x()<pb.x():pa.y()<pb.y();});
            QList<QWidget*> row;int rowY=0;
            auto finish=[&]{if(row.isEmpty())return;std::stable_sort(row.begin(),row.end(),[&](QWidget* a,QWidget* b){return position(a).x()<position(b).x();});add(row);row.clear();};
            for(auto* w:list){const int y=position(w).y();if(row.isEmpty())rowY=y;else if(y-rowY>std::max(3,lineHeight/3)){finish();rowY=y;}row.append(w);}
            finish();
        }
        add({zoomSlider});add({panelSize});return rows;
    }
    void navigate(MenuNavigation nav) {
        if(!visible()||!navigating)return;
        endPress();pointerControls=false;workspace->setCursor(Qt::BlankCursor);
        if(nav==MenuNavigation::Back){
            if(selected==tabs[tab])owner->setWorkspaceOpen(false);
            else select(tabs[tab]);
            return;
        }
        if(nav==MenuNavigation::Previous||nav==MenuNavigation::Next){setTab((tab+(nav==MenuNavigation::Next?1:2))%3);return;}
        if(auto* slider=qobject_cast<QSlider*>(selected.data());slider&&(nav==MenuNavigation::Left||nav==MenuNavigation::Right)){slider->setValue(slider->value()+(nav==MenuNavigation::Right?slider->singleStep():-slider->singleStep()));return;}
        const auto rows=navigationRows();int row=-1,col=-1;
        for(int i=0;i<rows.size();++i){int c=rows[i].indexOf(selected);if(c>=0){row=i;col=c;break;}}
        if(row<0){select(tabs[tab]);return;}
        if(nav==MenuNavigation::Left||nav==MenuNavigation::Right){col=std::clamp(col+(nav==MenuNavigation::Right?1:-1),0,int(rows[row].size())-1);select(rows[row][col]);return;}
        const int next=row+(nav==MenuNavigation::Down?1:-1);if(next<0||next>=rows.size())return;
        const int navigationX=selected->mapTo(workspace,selected->rect().center()).x();
        QWidget* best=nullptr;int distance=std::numeric_limits<int>::max();
        for(auto* w:rows[next]){const int dx=std::abs(w->mapTo(workspace,w->rect().center()).x()-navigationX);if(dx<distance){distance=dx;best=w;}}
        select(best);
    }
    void confirm(bool pressed) {
        if(!visible()||!navigating)return;
        if(pressed){workspace->setCursor(Qt::BlankCursor);endPress();auto* b=qobject_cast<QAbstractButton*>(selected.data());if(!b||!b->isEnabled())return;pressedButton=b;b->setDown(true);emit b->pressed();}
        else if(pressedButton){auto b=pressedButton;pressedButton=nullptr;b->setDown(false);if(b->isCheckable())b->setChecked(!b->isChecked());emit b->released();emit b->clicked(b->isChecked());}
    }
    void create() {
        if(book)return;
        book=window(trp("Книга Pico"));book->setObjectName(couch?"picoCouchBook":"picoDesktopBook");auto* layout=new QVBoxLayout(book);auto* bar=new QHBoxLayout;
        previousPage=new PanelButton(book);nextPage=new PanelButton(book);
        previousPage->setIcon(UiSymbol::icon(UiSymbol::Left));nextPage->setIcon(UiSymbol::icon(UiSymbol::Right));
        previousPage->setAccessibleName(trp("Предыдущая страница"));nextPage->setAccessibleName(trp("Следующая страница"));
        previousPage->setObjectName(QStringLiteral("picoPreviousPage"));nextPage->setObjectName(QStringLiteral("picoNextPage"));
        previousPage->setToolTip(trp("Предыдущая страница"));nextPage->setToolTip(trp("Следующая страница"));
        previousPage->setFixedWidth(32);nextPage->setFixedWidth(32);
        pageLabel=new QLabel(book);pageLabel->setObjectName(QStringLiteral("picoPageLabel"));pageLabel->setMinimumWidth(84);pageLabel->setAlignment(Qt::AlignCenter);
        bar->addWidget(previousPage);bar->addWidget(pageLabel);bar->addWidget(nextPage);
        auto* zones=zonesToggle=new PanelCheckBox(trp("Зоны нажатий"),book);zones->setChecked(true);bar->addWidget(zones);
        auto* tabletButton=new PanelButton(trp("Планшет"),book);auto* devicesButton=new PanelButton(trp("Устройства"),book);bar->addWidget(tabletButton);bar->addWidget(devicesButton);layout->addLayout(bar);
        tabletButton->setObjectName(QStringLiteral("picoToggleTablet"));devicesButton->setObjectName(QStringLiteral("picoToggleDevices"));
        bookSurface=new Surface(book);bookSurface->setObjectName("picoBookSurface");layout->addWidget(bookSurface,1);message=new QLabel(book);message->setWordWrap(true);layout->addWidget(message);book->resize(580,450);
        bookSurface->input=[this](QPointF p,bool n,bool d,bool r){pen(bookSurface,p,n,d,r);};
        QObject::connect(zones,&QCheckBox::toggled,owner,[this](bool on){bookSurface->zones=on;bookSurface->update();});
        auto turnPage=[this](int step){int i=page+step;if(!bookReady||i<0||i>data.lastPage)return;page=i;input[1]=char(data.pages[i].hardware);input[2]=0;send();refreshPage();};
        QObject::connect(previousPage,&QPushButton::clicked,owner,[turnPage]{turnPage(-1);});
        QObject::connect(nextPage,&QPushButton::clicked,owner,[turnPage]{turnPage(1);});
        QObject::connect(tabletButton,&QPushButton::clicked,owner,[this]{if(tablet->isVisible())tablet->close();else owner->showTablet();});
        QObject::connect(devicesButton,&QPushButton::clicked,owner,[this]{if(devices->isVisible())devices->close();else owner->showDevices();});
        tablet=window(trp("Планшет Pico"));tablet->setObjectName(couch?"picoCouchTablet":"picoDesktopTablet");auto* tl=new QVBoxLayout(tablet);padSurface=new Surface(tablet);padSurface->pad=true;padSurface->setObjectName(QStringLiteral("picoTabletSurface"));padSurface->page.bounds={60,508,353,251};tl->addWidget(padSurface);tablet->resize(500,370);
        padSurface->input=[this](QPointF p,bool n,bool d,bool r){pen(padSurface,p,n,d,r);};
        devices=window(trp("Устройства Pico"));devices->setObjectName(couch?"picoCouchDevices":"picoDesktopDevices");auto* dl=new QVBoxLayout(devices);if(!couch)dl->setAlignment(Qt::AlignTop);auto* buttons=new QHBoxLayout;
        buttons->setSpacing(10);buttons->addStretch();auto* directions=new QGridLayout;
        directions->setSpacing(3);directions->setAlignment(Qt::AlignCenter);buttons->addLayout(directions);
        for(auto pair:{std::pair<const char*,int>{"Вверх",0},{"Вниз",1},{"Влево",2},{"Вправо",3},{"Красная кнопка",4}}) {
            auto* b=new PanelButton(trp(pair.first),devices);b->setObjectName(QStringLiteral("picoDirection%1").arg(pair.second));
            if(pair.second<4) {
                b->setAccessibleName(trp(pair.first));b->setText({});b->setIcon(UiSymbol::icon(UiSymbol::Shape(UiSymbol::Up+pair.second)));
                b->setFixedSize(34,30);
                const int rows[]={0,2,1,1},cols[]={1,1,0,2};
                directions->addWidget(b,rows[pair.second],cols[pair.second]);
            } else {b->setFixedSize(114,38);buttons->addWidget(b,0,Qt::AlignVCenter);}
            auto change=[this,index=pair.second](bool on){if(index==4){redButton=on;input[2]=char((redButton||penRed)?(uint8_t(input[2])|8):(uint8_t(input[2])&~8));}else input[3]=char(on?(uint8_t(input[3])|(1<<index)):(uint8_t(input[3])&~(1<<index)));send();};
            QObject::connect(b,&QPushButton::pressed,owner,[change]{change(true);});QObject::connect(b,&QPushButton::released,owner,[change]{change(false);});
        }buttons->addStretch();dl->addLayout(buttons);
        mouseBox=new QWidget(devices);auto* mouseLayout=new QGridLayout(mouseBox);mouseLayout->setContentsMargins(0,0,0,0);
        auto* mouseMode=new PanelButton(trp("Управлять мышью"),mouseBox);mouseMode->setObjectName("picoControlMouse");mouseLayout->addWidget(mouseMode,0,0,1,3);
        QObject::connect(mouseMode,&QPushButton::clicked,owner,[this]{mouseControl=true;mode(false);});
        const char* mouseNames[]={"Левая кнопка мыши","Правая кнопка мыши","Средняя кнопка мыши"};
        for(int i=0;i<3;++i){auto* button=new PanelButton(trp(mouseNames[i]),mouseBox);button->setObjectName(QStringLiteral("picoMouseButton%1").arg(i));auto label=button->text();const int space=label.indexOf(QLatin1Char(' '));if(space>=0)label[space]=QLatin1Char('\n');button->setText(label);mouseLayout->addWidget(button,1,i);
            auto change=[this,i](bool down){const unsigned bit=1u<<i;mouseButtons=down?(mouseButtons|bit):(mouseButtons&~bit);emit owner->mouseButtonsChanged(mouseButtons);};
            QObject::connect(button,&QPushButton::pressed,owner,[change]{change(true);});QObject::connect(button,&QPushButton::released,owner,[change]{change(false);});}
        dl->addWidget(mouseBox);
        physical=new PanelCheckBox(trp("Ввод с клавиатуры ПК · Esc — освободить"),devices);dl->addWidget(physical);
        QObject::connect(physical,&QCheckBox::toggled,owner,[this](bool on){physicalEnabled=on;input[20]=on?1:0;release();emit owner->keyboardCaptureChanged();});
        keyboardBox=new QWidget(devices);auto* keyboardOuter=new QVBoxLayout(keyboardBox);keyboardOuter->setContentsMargins(0,0,0,0);
        auto* legends=new QComboBox(keyboardBox);legends->setObjectName("picoKeyboardLegends");legends->addItems({QStringLiteral("ABC / かな"),QStringLiteral("ABC"),QStringLiteral("かな")});
        legends->setToolTip(trp("Подписи клавиш. Режим ввода игры меняется клавишами самой клавиатуры."));
        keyboardOuter->addWidget(legends,0,Qt::AlignRight);
        auto* keyboard=new QGridLayout;keyboard->setHorizontalSpacing(2);keyboard->setVerticalSpacing(4);keyboardOuter->addLayout(keyboard);
        for(int col=0;col<32;++col)keyboard->setColumnMinimumWidth(col,16);
        struct Placement {unsigned scan;int row,col,width,height;const char* kana;};
        // Keyboard Pico physical JIS positions, including its large conversion keys.
        const Placement keyPositions[]={
            {0x76,0,0,3,1,""},
            {0x16,1,3,2,1,"ぬ"},{0x1e,1,5,2,1,"ふ"},{0x26,1,7,2,1,"あ"},{0x25,1,9,2,1,"う"},{0x2e,1,11,2,1,"え"},{0x36,1,13,2,1,"お"},{0x3d,1,15,2,1,"や"},{0x3e,1,17,2,1,"ゆ"},{0x46,1,19,2,1,"よ"},{0x45,1,21,2,1,"わ"},{0x4e,1,23,2,1,"ほ"},{0x55,1,25,2,1,"へ"},{0x6a,1,27,2,1,"ー"},{0x66,1,29,3,1,""},
            {0x15,2,4,2,1,"た"},{0x1d,2,6,2,1,"て"},{0x24,2,8,2,1,"い"},{0x2d,2,10,2,1,"す"},{0x2c,2,12,2,1,"か"},{0x35,2,14,2,1,"ん"},{0x3c,2,16,2,1,"な"},{0x43,2,18,2,1,"に"},{0x44,2,20,2,1,"ら"},{0x4d,2,22,2,1,"せ"},{0x54,2,24,2,1,"゛"},{0x5b,2,26,2,1,"゜"},{0x81,2,29,3,1,""},
            {0x58,3,0,4,1,""},{0x1c,3,5,2,1,"ち"},{0x1b,3,7,2,1,"と"},{0x23,3,9,2,1,"し"},{0x2b,3,11,2,1,"は"},{0x34,3,13,2,1,"き"},{0x33,3,15,2,1,"く"},{0x3b,3,17,2,1,"ま"},{0x42,3,19,2,1,"の"},{0x4b,3,21,2,1,"り"},{0x4c,3,23,2,1,"れ"},{0x52,3,25,2,1,"け"},{0x5d,3,27,2,1,"む"},{0x85,3,29,3,1,""},
            {0x12,4,0,5,1,""},{0x1a,4,6,2,1,"つ"},{0x22,4,8,2,1,"さ"},{0x21,4,10,2,1,"そ"},{0x2a,4,12,2,1,"ひ"},{0x32,4,14,2,1,"こ"},{0x31,4,16,2,1,"み"},{0x3a,4,18,2,1,"も"},{0x41,4,20,2,1,"ね"},{0x49,4,22,2,1,"る"},{0x4a,4,24,2,1,"め"},{0x51,4,26,2,1,"ろ"},{0x5a,4,29,3,2,""},
            {0x67,5,0,6,1,"無変換"},{0x29,5,8,6,1,"スペース"},{0x64,5,17,4,1,"変換"},{0x13,5,22,3,1,"かな"},{0x17,5,26,3,1,"ローマ字"},
            {0x14,6,0,3,1,""},{0x11,6,3,3,1,""},{0x6b,6,24,2,1,""},{0x75,6,26,2,1,""},{0x72,6,28,2,1,""},{0x74,6,30,2,1,""}
        };
        for(const auto& item:keyPositions) {
            QString latin;for(const auto& k:keys)if(k.scan==item.scan){latin=QString::fromLatin1(k.label);break;}
            if(item.scan==0x12)latin=QStringLiteral("Shift");
            if(item.scan==0x67)latin=QStringLiteral("Muhenkan");
            if(item.scan==0x64)latin=QStringLiteral("Henkan");
            if(item.scan==0x6a)latin=QStringLiteral("¥");
            const bool arrow=item.row==6 && item.col>=24;
            auto* b=new PanelButton(latin,keyboardBox);b->setObjectName(QStringLiteral("picoKey%1").arg(item.scan,2,16,QChar('0')));
            b->setMinimumSize(0,40);b->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Expanding);
            const QString kana=QString::fromUtf8(item.kana);b->setToolTip(kana.isEmpty()?latin:latin+QStringLiteral(" / ")+kana);
            if(!kana.isEmpty()&&kana!=latin)b->setText(latin+"\n"+kana);
            if(arrow){b->setAccessibleName(latin);b->setText({});b->setIcon(UiSymbol::icon(item.scan==0x6b?UiSymbol::Left:item.scan==0x75?UiSymbol::Up:item.scan==0x72?UiSymbol::Down:UiSymbol::Right));}
            keyboard->addWidget(b,item.row,item.col,item.height,item.width);
            QObject::connect(legends,qOverload<int>(&QComboBox::currentIndexChanged),b,[b,latin,kana,arrow](int index){if(arrow)return;b->setText(index==2&&!kana.isEmpty()?kana:index==0&&!kana.isEmpty()&&kana!=latin?latin+"\n"+kana:latin);});
            if(item.scan==0x12){shiftButton=b;b->setCheckable(true);QObject::connect(b,&QPushButton::toggled,owner,[this](bool on){input[20]=1;key(0x12,on);});}
            else {QObject::connect(b,&QPushButton::pressed,owner,[this,scan=item.scan]{input[20]=1;key(scan,true);});QObject::connect(b,&QPushButton::released,owner,[this,scan=item.scan]{key(scan,false);});}
        }
        dl->addWidget(keyboardBox);
        accessoryBox=new QWidget(devices);auto* grid=new QGridLayout(accessoryBox);grid->setAlignment(Qt::AlignHCenter|Qt::AlignTop);grid->setContentsMargins(0,0,0,0);
        for(unsigned i=0;i<24;++i){auto* b=accessoryButtons[i]=new PanelButton(trp("Кнопка %1").arg(i+1),accessoryBox);b->setObjectName(QStringLiteral("picoAccessory%1").arg(i));b->setFixedSize(82,30);grid->setSpacing(3);grid->addWidget(b,i/6,i%6);
            auto change=[this,i](bool on){unsigned bits=qFromLittleEndian<quint32>(input.constData()+8);bits=on?bits|(1u<<i):bits&~(1u<<i);qToLittleEndian<quint32>(bits,input.data()+8);send();};
            QObject::connect(b,&QPushButton::pressed,owner,[change]{change(true);});QObject::connect(b,&QPushButton::released,owner,[change]{change(false);});}
        dl->addWidget(accessoryBox);
        microphone=new PanelButton(trp("Активность микрофона"),devices);dl->addWidget(microphone);
        auto activity=[this](bool on){input[2]=char(on?(uint8_t(input[2])|16):(uint8_t(input[2])&~16));send();};
        QObject::connect(microphone,&QPushButton::pressed,owner,[activity]{activity(true);});QObject::connect(microphone,&QPushButton::released,owner,[activity]{activity(false);});
        voiceBox=new QWidget(devices);QLayout* words=couch?static_cast<QLayout*>(new PanelButtonGrid(voiceBox)):new QGridLayout(voiceBox);words->setContentsMargins(0,0,0,0);for(int i=0;i<10;++i){auto* b=new PanelButton(trp("Слово %1").arg(i+1),voiceBox);if(auto* grid=qobject_cast<QGridLayout*>(words))grid->addWidget(b,i/5,i%5);else words->addWidget(b);QObject::connect(b,&QPushButton::clicked,owner,[this,i]{input[19]=char(i+1);send();});}dl->addWidget(voiceBox);
        auto* hint=deviceHint=new QLabel(trp("Мышь Pico: нажмите на игровой экран для захвата. Голосовые кнопки передают события, а не распознают речь."),devices);hint->setWordWrap(true);dl->addWidget(hint);
        // AlignTop caps the layout at its unwrapped size hint. A trailing stretch
        // keeps controls at the top while allowing height-for-width to add rows.
        if(couch)dl->addStretch();
        for(auto* window : {book.data(),tablet.data(),devices.data()}) {
            for(auto* button : window->findChildren<QAbstractButton*>())button->setFocusPolicy(Qt::NoFocus);
            for(auto* combo : window->findChildren<QComboBox*>())combo->setFocusPolicy(Qt::NoFocus);
        }
        devices->adjustSize();
        // The application event filter already covers these windows.
    }
    void refreshPager(){if(!pageLabel)return;
        pageLabel->setText(page?QStringLiteral("%1 / %2").arg(page).arg(data.lastPage):trp("Обложка"));
        previousPage->setEnabled(bookReady&&page>0);nextPage->setEnabled(bookReady&&page<data.lastPage);
    }
    void loadBook(){bookReady=false;refreshPager();if(bookJob.isRunning()){pendingBook=true;bookJob.cancel();return;}pendingBook=false;loadingHash=hash;if(hash.isEmpty())return;
        auto zones=DataFolders::path(root,"pico-zones"),images=DataFolders::path(root,"pico-pages");auto id=hash;
        QSettings packs(QDir(root).filePath("settings.ini"),QSettings::IniFormat);
        const bool useZones=packs.value(PackSettings::picoKey(true),true).toBool(),useImages=packs.value(PackSettings::picoKey(false),true).toBool();
        bookJob.setFuture(background<PicoBook::Book>([zones,images,id,useZones,useImages](const QPromise<PicoBook::Book>& promise){return PicoBook::load(zones,images,id,[&promise]{return promise.isCanceled();},useZones,useImages);}));}
    void configureControls() {
        create();{QSignalBlocker block(physical);physical->setChecked(false);}accessoryBox->setVisible((profile&255)!=0);
        unsigned mask=spe_accessory_port_button_mask(SPEAccessoryTransport(profile&255));
        const bool phone=(profile&255)==SPE_ACCESSORY_PHONE_KEYPAD13;
        for(unsigned i=0;i<24;++i) {
            auto* button=accessoryButtons[i];
            button->setVisible(mask&(1u<<i));
            button->setText(phone ? (i<10 ? QString::number(i) : i==10 ? QStringLiteral("*") :
                i==11 ? QStringLiteral("#") : trp("Звонить")) : trp("Кнопка %1").arg(i+1));
        }
        // A bank of anonymous buttons has no physical row/column semantics.
        // Recreate layout items only when switching between fixed and free layouts.
        const bool adaptive=couch&&!phone;
        auto* layout=accessoryBox->layout();
        if(adaptive!=(dynamic_cast<PanelButtonGrid*>(layout)!=nullptr)){
            while(auto* item=layout->takeAt(0))delete item;
            delete layout;
            layout=adaptive?static_cast<QLayout*>(new PanelButtonGrid(accessoryBox)):new QGridLayout(accessoryBox);
            layout->setContentsMargins(0,0,0,0);layout->setSpacing(adaptive?6:3);
        }else while(auto* item=layout->takeAt(0))delete item;
        if(auto* grid=qobject_cast<QGridLayout*>(layout)){
            grid->setAlignment(Qt::AlignHCenter|Qt::AlignTop);
            for(unsigned i=0;i<24;++i){auto* b=accessoryButtons[i];
                if(phone && i<13){const int row=i==0||i==10||i==11?3:i==12?4:int(i-1)/3;const int col=i==0?1:i==10?0:i==11?2:i==12?1:int(i-1)%3;if(i==12)grid->addWidget(b,row,0,1,3,Qt::AlignHCenter);else grid->addWidget(b,row,col);}
                else grid->addWidget(b,i/6,i%6);
            }
        }else for(auto* button:accessoryButtons)layout->addWidget(button);
        bool keyboard=(profile&(1u<<8)) || ((profile>>9)&3)==2;
        mouseBox->setVisible(((profile>>9)&3)!=0);
        devices->findChild<QPushButton*>("picoControlMouse")->setVisible(couch);
        physical->setVisible(keyboard&&!couch);keyboardBox->setVisible(keyboard);
        microphone->setVisible((profile&((1u<<11)|(1u<<12))) || (profile&255)==SPE_ACCESSORY_PHONE_KEYPAD13);
        voiceBox->setVisible(profile&(1u<<11));
        deviceHint->setVisible(!couch&&(((profile>>9)&3) || (profile&(1u<<11))));
    }
    bool bookVisible() const { return profile && book && book->isVisible() && !book->isMinimized() && (!couch || (visible() && tab==0)); }
    void syncPage() {
        if(!bookVisible() || !bookReady)return;
        const unsigned hw=session.picoPage();
        if(page>=0 && page<=data.lastPage && data.pages[page].hardware==hw)return;
        for(int i=0;i<=data.lastPage;++i)if(data.pages[i].hardware==hw){page=i;refreshPage();break;}
    }
    void bookVisibilityChanged() {
        if(!bookSurface)return;
        if(!bookVisible()) {
            pageTimer.stop();imageJob.cancel();
            // Keep at most the current decoded page across couch tabs/menus.
            // Explicitly hiding the workspace or unloading still releases it.
            if(!(couch && profile && wanted))bookSurface->image={};
            bookSurface->loading=false;
            return;
        }
        syncPage();
        if(bookReady && bookSurface->image.isNull())loadImage();
        pageTimer.start();
    }
    void loadImage() {
        if(!bookVisible())return;
        bookSurface->loading=!wantedImage.isEmpty();bookSurface->update();
        if(imageJob.isRunning())return;
        loadingImage=wantedImage;
        if(wantedImage.isEmpty()){bookSurface->image={};return;}
        auto path=wantedImage;
        imageJob.setFuture(background<QImage>([path](const QPromise<QImage>& promise){
            QImageReader reader(path);QSize size=reader.size();
            if(!size.isValid()||qint64(size.width())*size.height()>32000000||promise.isCanceled())return QImage{};
            if(size.width()>2048||size.height()>2048)reader.setScaledSize(size.scaled(2048,2048,Qt::KeepAspectRatio));
            return reader.read();
        }));
    }
    void refreshPage(){refreshPager();if(!bookSurface||page<0||page>6)return;bookSurface->release();bookSurface->page=data.pages[page];shownPage=page;bookSurface->pan={};bookSurface->zoom=1;
        if(couch&&tab==0&&zoomSlider){QSignalBlocker block(zoomSlider);zoomSlider->setValue(100);updateScaleLabels();}
        wantedImage=data.pages[page].image;bookSurface->image={};bookSurface->update();loadImage();}
};
PicoWindows::PicoWindows(EmulationSession& s,QString root,QWidget* parent):QObject(parent),d(std::make_unique<Impl>(this,s,std::move(root),parent)){qApp->installEventFilter(this);}
PicoWindows::~PicoWindows(){qApp->removeEventFilter(this);d->bookJob.cancel();d->imageJob.cancel();d->destroy();d->inactivePanels.destroy();delete d->workspace;}
void PicoWindows::setGame(const QByteArray& hash,unsigned profile){for(auto* panels:{static_cast<PicoPanels*>(d.get()),&d->inactivePanels}){panels->shownPage=-1;if(panels->bookSurface){panels->bookSurface->image={};panels->bookSurface->page={};panels->padSurface->tabletArt={};}}
    d->release();d->hash=hash;d->profile=profile;d->input.fill(0);d->input[1]=char(255);d->wantedImage.clear();d->physicalEnabled=false;
    if(!profile){if(d->workspace)d->workspace->hide();d->endPress();d->pageTimer.stop();d->bookJob.cancel();d->imageJob.cancel();d->pendingBook=false;d->bookReady=false;if(d->book){d->book->hide();d->tablet->hide();d->devices->hide();d->bookSurface->image={};d->bookSurface->page={};d->padSurface->tabletArt={};d->data={};}emit workspaceChanged();return;}
    d->configureControls();
    d->data={};d->bookSurface->image={};d->bookSurface->page={};d->bookSurface->loading=true;d->bookSurface->update();d->page=0;d->bookReady=false;d->refreshPager();d->message->setText(trp("Загрузка страниц Pico…"));d->loadBook();d->devices->adjustSize();if(d->couch){d->wanted=true;d->embed();d->setTab(0);}else{showBook();showTablet();}
    d->placeDesktop();
}
void PicoWindows::reloadPacks(){if(d->profile){d->release();d->loadBook();}}
void PicoWindows::showBook(){if(!d->profile)return;if(d->couch){d->showWorkspace(0);return;}d->create();d->book->show();d->book->raise();}
void PicoWindows::showTablet(){if(!d->profile)return;if(d->couch){d->showWorkspace(1);return;}d->create();d->tablet->show();d->tablet->raise();}
void PicoWindows::showDevices(){if(!d->profile)return;if(d->couch){d->showWorkspace(2);return;}d->create();d->devices->show();d->devices->raise();}
void PicoWindows::toggleWindow(int index){
    if(!d->profile||index<0||index>2)return;
    if(d->couch){d->showWorkspace(index);return;}
    d->create();QWidget* windows[]={d->book,d->tablet,d->devices};
    if(windows[index]->isVisible())windows[index]->close();else{windows[index]->show();windows[index]->raise();}
}
bool PicoWindows::ownsWindow(QWidget* w)const{return !d->couch&&w&&(w==d->book||w==d->tablet||w==d->devices);}
bool PicoWindows::active()const{return d->profile!=0;}
bool PicoWindows::hasMouse()const{return ((d->profile>>9)&3)!=0;}
bool PicoWindows::keyboardInput()const{return d->physicalEnabled;}
bool PicoWindows::eventFilter(QObject* object,QEvent* event){
    if(object==d->host && event->type()==QEvent::Resize){d->geometry();return false;}
    if(!d->profile)return false;
    auto* widget=qobject_cast<QWidget*>(object);
    if(d->visible()&&widget&&(widget==d->workspace||d->workspace->isAncestorOf(widget))) {
        if(event->type()==QEvent::MouseMove || event->type()==QEvent::Enter) {
            // Explicit ArrowCursor avoids inheriting GameView's hidden cursor.
            // Enter is needed when moving onto a new child after controller use.
            d->workspace->setCursor(Qt::ArrowCursor);
            QWidget* control=widget;
            while(control && control!=d->workspace && !qobject_cast<QAbstractButton*>(control) && !qobject_cast<QSlider*>(control))control=control->parentWidget();
            if(control && control!=d->workspace && control->isEnabled()) {
                d->pointerControls=true;d->select(control);
            }
        }
        if(event->type()==QEvent::MouseButtonPress && (qobject_cast<QAbstractButton*>(widget)||qobject_cast<QSlider*>(widget))) {
            // Clicking the explicit exit control must see the current pen mode.
            if(widget!=d->penControl)d->mode(true);
            d->pointerControls=true;
            d->select(widget);
        }
        if(event->type()==QEvent::Resize && widget==d->stack)d->ring();
    }
    if((event->type()==QEvent::Show || event->type()==QEvent::Hide || event->type()==QEvent::WindowStateChange) &&
       ownsWindow(qobject_cast<QWidget*>(object))) {
        if(object==d->book)d->bookVisibilityChanged();
        if(object==d->tablet) {
            if(d->tablet->isVisible() && !d->tablet->isMinimized()) {
                if(d->padSurface->tabletArt.isNull())d->padSurface->tabletArt.load(QStringLiteral(":/controllers/pico-tablet.png"));
            } else d->padSurface->tabletArt={};
        }
    }
    if(event->type()==QEvent::ApplicationDeactivate){d->endPress();d->release();if(d->physical)d->physical->setChecked(false);}
    if(event->type()==QEvent::Close && ownsWindow(qobject_cast<QWidget*>(object))){d->release();if(object==d->book)d->pageTimer.stop();if(object==d->devices)d->physical->setChecked(false);}
    if(!d->physicalEnabled)return false;
    auto* active=QApplication::activeWindow();if(active!=d->main&&!ownsWindow(active))return false;
    if(event->type()!=QEvent::KeyPress&&event->type()!=QEvent::KeyRelease&&event->type()!=QEvent::ShortcutOverride)return false;
    auto* key=static_cast<QKeyEvent*>(event);
    if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
    if(key->isAutoRepeat())return true;
    bool pressed=event->type()==QEvent::KeyPress;
    if(key->key()==Qt::Key_Escape){if(pressed)d->physical->setChecked(false);return true;}
    if(key->key()==Qt::Key_Shift)d->key(0x12,pressed);
    else for(const auto& k:keys)if(k.qt==InputManager::keyboardKey(*key)){d->key(k.scan,pressed);break;}
    return true;
}

void PicoWindows::setGamepadMode(bool enabled,QWidget* host) {
    if(d->couch==enabled)return;
    d->changePresentation(enabled,host);
    emit workspaceChanged();
}
void PicoWindows::setWorkspaceSuspended(bool suspended) {
    if(d->suspended==suspended)return;
    d->suspended=suspended;d->endPress();d->release();
    if(d->workspace){d->workspace->setVisible(d->couch&&d->profile&&d->wanted&&!suspended);d->bookVisibilityChanged();d->ring();if(!suspended&&d->visible()&&!d->navigating&&!d->mouseControl&&d->surface())d->surface()->moveCursor(0,0);}
    emit workspaceChanged();
}
void PicoWindows::setWorkspaceTheme(bool dark){if(d->dark==dark&&d->themeApplied)return;d->dark=dark;d->theme();}
bool PicoWindows::workspaceVisible()const{return d->visible();}
bool PicoWindows::workspaceOpen()const{return d->couch&&d->profile&&d->wanted;}
void PicoWindows::setWorkspaceOpen(bool open){
    if(open){if(d->couch&&d->profile)d->showWorkspace(d->tab);return;}
    d->endPress();d->release();d->wanted=false;
    if(d->workspace){d->workspace->hide();d->bookVisibilityChanged();}
    emit workspaceChanged();
}
int PicoWindows::workspaceWidthPercent()const{return d->widthPercent;}
void PicoWindows::setWorkspaceWidthPercent(int percent){
    percent=std::clamp(percent,40,75);if(d->widthPercent==percent)return;
    d->widthPercent=percent;
    if(d->panelSize){QSignalBlocker block(d->panelSize);d->panelSize->setValue(percent);d->updateScaleLabels();d->geometry();}
}
bool PicoWindows::workspaceNavigating()const{return d->visible()&&d->navigating;}
bool PicoWindows::workspacePenActive()const{return d->visible()&&!d->navigating&&(d->tab<2||d->mouseControl);}
int PicoWindows::workspaceWidth()const{return d->visible()?d->workspace->width():0;}
void PicoWindows::navigate(MenuNavigation nav){d->navigate(nav);}
bool PicoWindows::returnToWorkspaceNavigation(){return d->returnToPanel();}
void PicoWindows::confirm(bool pressed){d->confirm(pressed);}
void PicoWindows::cancelWorkspaceInput(){d->endPress();d->release();}
bool PicoWindows::workspaceMouseActive()const{return workspacePenActive()&&d->mouseControl;}
void PicoWindows::movePen(double dx,double dy){if(!workspacePenActive())return;d->pointerControls=false;d->workspace->setCursor(Qt::BlankCursor);d->ring();if(d->mouseControl)emit mouseMotion(dx*400,dy*400);else d->surface()->moveCursor(dx,dy);}
void PicoWindows::setPenPressed(bool pressed){if(auto* surface=d->surface();surface&&surface->contact!=pressed){surface->contact=pressed;if(surface->cursorVisible)surface->update();}}
void PicoWindows::setWorkspaceHints(const QString& confirm,const QString& back,const QString& menu,const QString& pen){d->confirmHint=confirm;d->backHint=back;d->menuHint=menu;d->penHint=pen;d->hints();}
