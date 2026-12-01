#include "PicoWindows.h"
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
#include <QComboBox>
#include <QLabel>
#include <QCheckBox>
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
#include <QtEndian>
#include <functional>
#include <algorithm>
namespace {
QString trp(const char* text){return Localization::text(QString::fromUtf8(text));}
class Surface final:public QWidget {
public:
    PicoBook::Page page;QImage image;bool zones=true,pad=false;
    double zoom=1;QPointF pan,lastPan;bool dragging=false;
    std::function<void(QPointF,bool,bool,bool)> input;
    explicit Surface(QWidget* parent=nullptr):QWidget(parent){setMinimumSize(240,170);setMouseTracking(true);setFocusPolicy(Qt::StrongFocus);}
    QRectF area() const {
        double aspect=page.bounds.width()/page.bounds.height();
        if(!image.isNull())aspect=double(image.width())/image.height();
        QSizeF size(width()-12,height()-12);
        if(size.width()/size.height()>aspect)size.setWidth(size.height()*aspect);else size.setHeight(size.width()/aspect);
        size*=zoom;return QRectF(QPointF(width()/2.0-size.width()/2+pan.x(),height()/2.0-size.height()/2+pan.y()),size);
    }
    void release(){if(input)input({},false,false,false);}
protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);p.fillRect(rect(),palette().window());const QRectF a=area();
        p.fillRect(a,pad?QColor(246,239,211):QColor(230,230,224));
        if(!image.isNull())p.drawImage(a,image);
        if(zones&&!pad){p.save();p.setClipRect(a);p.translate(a.topLeft());p.scale(a.width()/page.bounds.width(),a.height()/page.bounds.height());p.translate(-page.bounds.topLeft());
            QPen pen(QColor(0,125,170,170));pen.setCosmetic(true);p.setPen(pen);p.setBrush(QColor(0,180,210,25));
            for(const auto& z:page.zones)p.drawRect(z.bounds);
            p.restore();}
        p.setPen(QColor(110,110,110));p.drawRect(a);
    }
    void pointer(QMouseEvent* e){const QRectF a=area();bool inside=a.contains(e->position())&&rect().contains(e->position().toPoint());
        QPointF raw(page.bounds.x()+(e->position().x()-a.x())*page.bounds.width()/a.width(),page.bounds.y()+(e->position().y()-a.y())*page.bounds.height()/a.height());
        if(input)input(raw,inside,inside&&(e->buttons()&Qt::LeftButton),inside&&(e->buttons()&Qt::RightButton));}
    void mousePressEvent(QMouseEvent* e) override {setFocus();if(e->button()==Qt::MiddleButton){dragging=true;lastPan=e->position();release();}else pointer(e);}
    void mouseMoveEvent(QMouseEvent* e) override {if(dragging){pan+=e->position()-lastPan;lastPan=e->position();update();}else pointer(e);}
    void mouseReleaseEvent(QMouseEvent* e) override {if(e->button()==Qt::MiddleButton)dragging=false;else pointer(e);}
    void leaveEvent(QEvent*) override {if(!dragging)release();}
    void hideEvent(QHideEvent*) override {release();dragging=false;}
    void wheelEvent(QWheelEvent* e) override {zoom=std::clamp(zoom*(e->angleDelta().y()>0?1.15:1/1.15),1.0,4.0);if(zoom==1)pan={};release();update();e->accept();}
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
        if(!promise->isCanceled())promise->addResult(work());
        promise->finish();
    }));return future;
}
}
struct PicoWindows::Impl {
    PicoWindows* owner;EmulationSession& session;QString root;QWidget* main;
    QDialog *book=nullptr,*tablet=nullptr,*devices=nullptr;Surface *bookSurface=nullptr,*padSurface=nullptr;
    QComboBox* pages=nullptr;QLabel* message=nullptr;QCheckBox* physical=nullptr;QWidget* accessoryBox=nullptr;
    QWidget *keyboardBox=nullptr,*voiceBox=nullptr;QPushButton* microphone=nullptr;QPushButton* shiftButton=nullptr;QLabel* deviceHint=nullptr;
    std::array<QPushButton*,24> accessoryButtons{};
    QFutureWatcher<PicoBook::Book> bookJob;QFutureWatcher<QImage> imageJob;QTimer pageTimer;
    QByteArray hash,loadingHash;QString wantedImage,loadingImage;unsigned profile=0;int page=0;
    PicoBook::Book data;QByteArray input=QByteArray(32,0);QVector<unsigned> heldKeys;
    bool pendingBook=false,physicalEnabled=false,redButton=false,penRed=false;
    Impl(PicoWindows* o,EmulationSession& s,QString path,QWidget* m):owner(o),session(s),root(std::move(path)),main(m) {
        input[1]=char(255);bookJob.setParent(o);imageJob.setParent(o);pageTimer.setParent(o);
        QObject::connect(&bookJob,&QFutureWatcher<PicoBook::Book>::finished,o,[this]{
            if(!bookJob.isCanceled() && loadingHash==hash && !hash.isEmpty()) {
                data=bookJob.result();QSignalBlocker block(pages);pages->clear();
                for(int i=0;i<=data.lastPage;++i)pages->addItem(i?trp("Страница %1").arg(i):trp("Обложка"));
                page=0;pages->setCurrentIndex(0);message->setText(data.error.isEmpty()?(data.title+(data.coverage=="partial"?QStringLiteral(" · ")+trp("Зоны разобраны частично"):QString())):Localization::text(data.error));refreshPage();
            }
            bookJob.setFuture(QFuture<PicoBook::Book>());
            if(pendingBook)loadBook();
        });
        QObject::connect(&imageJob,&QFutureWatcher<QImage>::finished,o,[this]{
            if(!imageJob.isCanceled()&&loadingImage==wantedImage&&bookSurface){bookSurface->image=imageJob.result();bookSurface->update();}
            imageJob.setFuture(QFuture<QImage>());
            if(wantedImage!=loadingImage)loadImage();
        });
        pageTimer.setInterval(100);QObject::connect(&pageTimer,&QTimer::timeout,o,[this]{
            if(!profile)return;
            unsigned hw=session.picoPage();
            if(page>=0 && page<=data.lastPage && data.pages[page].hardware==hw)return;
            for(int i=0;i<=data.lastPage;++i)if(data.pages[i].hardware==hw){QSignalBlocker block(pages);page=i;pages->setCurrentIndex(i);refreshPage();break;}
        });
    }
    void send(){if(profile){input[0]=1;session.setPicoInput(input);input[1]=char(255);input[19]=0;}}
    QDialog* window(const QString& title){auto* w=new QDialog(main,Qt::Window|Qt::WindowTitleHint|Qt::WindowSystemMenuHint|Qt::WindowCloseButtonHint|Qt::CustomizeWindowHint);w->setWindowTitle(title);w->setModal(false);return w;}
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
    void release(){redButton=penRed=false;if(shiftButton){QSignalBlocker block(shiftButton);shiftButton->setChecked(false);}heldKeys.clear();input[2]=0;input[3]=0;for(int i=8;i<=19;++i)input[i]=0;send();}
    void create() {
        if(book)return;
        book=window(trp("Книга Pico"));auto* layout=new QVBoxLayout(book);auto* bar=new QHBoxLayout;
        pages=new QComboBox(book);bar->addWidget(pages);auto* zones=new QCheckBox(trp("Зоны нажатий"),book);zones->setChecked(true);bar->addWidget(zones);
        auto* tabletButton=new QPushButton(trp("Планшет"),book);auto* devicesButton=new QPushButton(trp("Устройства"),book);bar->addWidget(tabletButton);bar->addWidget(devicesButton);layout->addLayout(bar);
        bookSurface=new Surface(book);layout->addWidget(bookSurface,1);message=new QLabel(book);message->setWordWrap(true);layout->addWidget(message);book->resize(580,450);
        bookSurface->input=[this](QPointF p,bool n,bool d,bool r){pen(bookSurface,p,n,d,r);};
        QObject::connect(zones,&QCheckBox::toggled,owner,[this](bool on){bookSurface->zones=on;bookSurface->update();});
        QObject::connect(pages,qOverload<int>(&QComboBox::currentIndexChanged),owner,[this](int i){if(i<0||i>data.lastPage)return;page=i;input[1]=char(data.pages[i].hardware);input[2]=0;send();refreshPage();});
        QObject::connect(tabletButton,&QPushButton::clicked,owner,&PicoWindows::showTablet);QObject::connect(devicesButton,&QPushButton::clicked,owner,&PicoWindows::showDevices);
        tablet=window(trp("Планшет Pico"));auto* tl=new QVBoxLayout(tablet);padSurface=new Surface(tablet);padSurface->pad=true;padSurface->page.bounds={60,508,353,251};tl->addWidget(padSurface);tablet->resize(500,370);
        padSurface->input=[this](QPointF p,bool n,bool d,bool r){pen(padSurface,p,n,d,r);};
        devices=window(trp("Устройства Pico"));auto* dl=new QVBoxLayout(devices);auto* buttons=new QHBoxLayout;
        for(auto pair:{std::pair<const char*,int>{"↑",0},{"↓",1},{"←",2},{"→",3},{"Красная кнопка",4}}) {
            auto* b=new QPushButton(trp(pair.first),devices);buttons->addWidget(b);
            auto change=[this,index=pair.second](bool on){if(index==4){redButton=on;input[2]=char((redButton||penRed)?(uint8_t(input[2])|8):(uint8_t(input[2])&~8));}else input[3]=char(on?(uint8_t(input[3])|(1<<index)):(uint8_t(input[3])&~(1<<index)));send();};
            QObject::connect(b,&QPushButton::pressed,owner,[change]{change(true);});QObject::connect(b,&QPushButton::released,owner,[change]{change(false);});
        }dl->addLayout(buttons);
        physical=new QCheckBox(trp("Ввод с клавиатуры ПК · Esc — освободить"),devices);dl->addWidget(physical);
        QObject::connect(physical,&QCheckBox::toggled,owner,[this](bool on){physicalEnabled=on;input[20]=on?1:0;release();});
        keyboardBox=new QWidget(devices);auto* keyboard=new QGridLayout(keyboardBox);keyboard->setContentsMargins(0,0,0,0);int index=0;
        for(const auto& k:keys) {auto* b=new QPushButton(QString::fromLatin1(k.label),devices);b->setMinimumWidth(28);keyboard->addWidget(b,index/10,index%10);++index;
            QObject::connect(b,&QPushButton::pressed,owner,[this,scan=k.scan]{input[20]=1;key(scan,true);});QObject::connect(b,&QPushButton::released,owner,[this,scan=k.scan]{key(scan,false);});}
        auto* shift=shiftButton=new QPushButton("Shift",devices);shift->setCheckable(true);keyboard->addWidget(shift,(index+9)/10,0,1,2);
        QObject::connect(shift,&QPushButton::toggled,owner,[this](bool on){input[20]=1;key(0x12,on);});dl->addWidget(keyboardBox);
        accessoryBox=new QWidget(devices);auto* grid=new QGridLayout(accessoryBox);grid->setContentsMargins(0,0,0,0);
        for(unsigned i=0;i<24;++i){auto* b=accessoryButtons[i]=new QPushButton(trp("Кнопка %1").arg(i+1),accessoryBox);grid->addWidget(b,i/6,i%6);
            auto change=[this,i](bool on){unsigned bits=qFromLittleEndian<quint32>(input.constData()+8);bits=on?bits|(1u<<i):bits&~(1u<<i);qToLittleEndian<quint32>(bits,input.data()+8);send();};
            QObject::connect(b,&QPushButton::pressed,owner,[change]{change(true);});QObject::connect(b,&QPushButton::released,owner,[change]{change(false);});}
        dl->addWidget(accessoryBox);
        microphone=new QPushButton(trp("Активность микрофона"),devices);dl->addWidget(microphone);
        auto activity=[this](bool on){input[2]=char(on?(uint8_t(input[2])|16):(uint8_t(input[2])&~16));send();};
        QObject::connect(microphone,&QPushButton::pressed,owner,[activity]{activity(true);});QObject::connect(microphone,&QPushButton::released,owner,[activity]{activity(false);});
        voiceBox=new QWidget(devices);auto* words=new QHBoxLayout(voiceBox);words->setContentsMargins(0,0,0,0);for(int i=0;i<10;++i){auto* b=new QPushButton(trp("Слово %1").arg(i+1),devices);words->addWidget(b);QObject::connect(b,&QPushButton::clicked,owner,[this,i]{input[19]=char(i+1);send();});}dl->addWidget(voiceBox);
        auto* hint=deviceHint=new QLabel(trp("Мышь Pico: нажмите на игровой экран для захвата. Голосовые кнопки передают события, а не распознают речь."),devices);hint->setWordWrap(true);dl->addWidget(hint);
        devices->resize(650,330);
        for(auto* w:{book,tablet,devices})w->installEventFilter(owner);
    }
    void loadBook(){if(bookJob.isRunning()){pendingBook=true;return;}pendingBook=false;loadingHash=hash;if(hash.isEmpty())return;
        auto zones=DataFolders::path(root,"pico-zones"),images=DataFolders::path(root,"pico-pages");auto id=hash;
        bookJob.setFuture(background<PicoBook::Book>([zones,images,id]{return PicoBook::load(zones,images,id);}));}
    void loadImage(){if(imageJob.isRunning())return;loadingImage=wantedImage;if(wantedImage.isEmpty()){bookSurface->image={};bookSurface->update();return;}
        auto path=wantedImage;imageJob.setFuture(background<QImage>([path]{QImageReader reader(path);QSize size=reader.size();if(!size.isValid()||qint64(size.width())*size.height()>32000000)return QImage{};
            if(size.width()>2048||size.height()>2048)reader.setScaledSize(size.scaled(2048,2048,Qt::KeepAspectRatio));
            return reader.read();}));}
    void refreshPage(){if(!bookSurface||page<0||page>6)return;bookSurface->release();bookSurface->page=data.pages[page];bookSurface->pan={};bookSurface->zoom=1;
        wantedImage=data.pages[page].image;bookSurface->image={};bookSurface->update();loadImage();}
};
PicoWindows::PicoWindows(EmulationSession& s,QString root,QWidget* parent):QObject(parent),d(std::make_unique<Impl>(this,s,std::move(root),parent)){qApp->installEventFilter(this);}
PicoWindows::~PicoWindows(){qApp->removeEventFilter(this);d->bookJob.cancel();d->imageJob.cancel();delete d->book;delete d->tablet;delete d->devices;}
void PicoWindows::setGame(const QByteArray& hash,unsigned profile){d->release();d->hash=hash;d->profile=profile;d->input.fill(0);d->input[1]=char(255);d->wantedImage.clear();d->physicalEnabled=false;
    if(!profile){d->pageTimer.stop();if(d->book){d->book->hide();d->tablet->hide();d->devices->hide();d->bookSurface->image={};d->bookSurface->page={};d->data={};}return;}
    d->create();{QSignalBlocker block(d->physical);d->physical->setChecked(false);}d->accessoryBox->setVisible((profile&255)!=0);
    unsigned mask=spe_accessory_port_button_mask(SPEAccessoryTransport(profile&255));
    for(unsigned i=0;i<24;++i)d->accessoryButtons[i]->setVisible(mask&(1u<<i));
    bool keyboard=(profile&(1u<<8)) || ((profile>>9)&3)==2;
    d->physical->setVisible(keyboard);d->keyboardBox->setVisible(keyboard);
    d->microphone->setVisible((profile&(1u<<11)) || (profile&255)==SPE_ACCESSORY_PHONE_KEYPAD13);
    d->voiceBox->setVisible(profile&(1u<<11));
    d->deviceHint->setVisible(((profile>>9)&3) || (profile&(1u<<11)));
    d->data={};d->bookSurface->image={};d->bookSurface->page={};d->bookSurface->update();d->page=0;d->pages->clear();d->message->setText(trp("Загрузка страниц Pico…"));d->loadBook();showBook();}
void PicoWindows::reloadPacks(){if(d->profile){d->release();d->loadBook();}}
void PicoWindows::showBook(){if(!d->profile)return;d->create();d->book->show();d->book->raise();d->pageTimer.start();}
void PicoWindows::showTablet(){if(!d->profile)return;d->create();d->tablet->show();d->tablet->raise();}
void PicoWindows::showDevices(){if(!d->profile)return;d->create();d->devices->show();d->devices->raise();}
bool PicoWindows::ownsWindow(QWidget* w)const{return w&&(w==d->book||w==d->tablet||w==d->devices);}
bool PicoWindows::active()const{return d->profile!=0;}
bool PicoWindows::hasMouse()const{return ((d->profile>>9)&3)!=0;}
bool PicoWindows::keyboardInput()const{return d->physicalEnabled;}
bool PicoWindows::eventFilter(QObject* object,QEvent* event){
    if(!d->profile)return false;
    if(event->type()==QEvent::ApplicationDeactivate){d->release();if(d->physical)d->physical->setChecked(false);}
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
