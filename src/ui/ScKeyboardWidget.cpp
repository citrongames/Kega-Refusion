#include "ScKeyboardWidget.h"
#include "sc3000/Keys.h"
#include "sc3000/Cartridge.h"
#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTouchEvent>
#include <QPainter>


namespace {
using ScKeyboard::keys;
constexpr int count = int(std::size(keys));

int physicalKey(int key) {
    switch (key) {
    case Qt::Key_Return: case Qt::Key_Enter: return 66;
    case Qt::Key_Space: return 16;
    case Qt::Key_Backspace: case Qt::Key_Delete: return 40;
    case Qt::Key_Home: return 28;
    case Qt::Key_Control: return 82;
    case Qt::Key_Shift: return 83;
    case Qt::Key_Tab: case Qt::Key_Backtab: return 71;
    case Qt::Key_Pause: case Qt::Key_End: return 80;
    case Qt::Key_AltGr: case Qt::Key_PageUp: return 81;
    case Qt::Key_CapsLock: case Qt::Key_PageDown: return 4;
    case Qt::Key_Left: return 65;
    case Qt::Key_Right: return 77;
    case Qt::Key_Down: return 53;
    case Qt::Key_Up: return 78;
    case Qt::Key_Backslash: case Qt::Key_yen: return 68;
    case Qt::Key_Equal: return 56;
    case Qt::Key_Apostrophe: return 42;
    case Qt::Key_QuoteLeft: return 43;
    case Qt::Key_Less: case Qt::Key_Underscore: return 41;
    }
    if (key >= 32 && key < 127) {
        for (auto& k : keys)
            if (k.name[0] == key && !k.name[1]) return int(k.id);
    }
    return -1;
}

bool modifier(unsigned id) {
    return id==83 || id==82 || id==71 || id==81;
}
}

ScKeyboardWidget::ScKeyboardWidget(QWidget* owner, bool panel, QAction& capture)
    : QWidget(owner, panel ? Qt::WindowFlags{} :
            Qt::Tool | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint),
      capture_(capture), panel_(panel) {
    setWindowTitle(QStringLiteral("SC-3000 / SK-1100"));
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_AcceptTouchEvents);
    if (panel) {
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    } else {
        captureBox_=new QCheckBox(capture_.text(),this);
        captureBox_->setFocusPolicy(Qt::NoFocus);
        captureBox_->move(8,4);
        captureBox_->adjustSize();
        captureBox_->setChecked(capture_.isChecked());
        connect(captureBox_,&QCheckBox::toggled,&capture_,&QAction::setChecked);
        connect(&capture_,&QAction::toggled,captureBox_,&QCheckBox::setChecked);
        resize(sizeHint());
    }
    connect(&capture_,&QAction::toggled,this,[this](bool on) {
        if (!on) {
            physical_.reset();
            send();
        }
    });
    hide();
}

QSize ScKeyboardWidget::sizeHint() const {
    return {850, 255 + (captureBox_ ? captureBox_->height()+8 : 0)};
}

void ScKeyboardWidget::configure(unsigned profile) {
    releaseKeys();
    japanese_ = !(profile & KR_SC_EXPORT);
    selected_ = 1;
    update();
}

void ScKeyboardWidget::releaseKeys() {
    physical_.reset();
    virtual_.reset();
    pressed_ = -1;
    send();
}

void ScKeyboardWidget::send() {
    auto state = physical_ | virtual_;
    if (state == last_) return;
    last_ = state;
    QByteArray data(ScKeyboard::Bytes, '\0');
    for (auto& k : keys)
        if (state[k.id]) data[k.id/8] |= char(1u << (k.id % 8));
    if (changed) changed(data);
    update();
}

bool ScKeyboardWidget::physical(QKeyEvent* e, int position) {
    if (!capture_.isChecked()) return false;
    e->accept();
    if (e->type()==QEvent::ShortcutOverride || e->isAutoRepeat()) return true;
    if (e->key()==Qt::Key_Escape) {
        if (e->type()==QEvent::KeyPress) capture_.setChecked(false);
        return true;
    }
    int id = physicalKey(position);
    if (id < 0) id = physicalKey(e->key());
    if (id < 0 && !e->text().isEmpty()) id = physicalKey(e->text().at(0).toUpper().unicode());
    // As with Pico, unmapped keys must not trigger emulator shortcuts.
    if (id >= 0) {
        physical_.set(id, e->type()==QEvent::KeyPress);
        send();
    }
    return true;
}

QRect ScKeyboardWidget::keyRect(int index) const {
    const auto& k=keys[index];
    int x=0;
    for (int i=index-1; i>=0 && keys[i].row==k.row; --i) x+=int(keys[i].width);
    int total=x;
    for (int i=index; i<count && keys[i].row==k.row; ++i) total+=int(keys[i].width);
    int left=(width() - width()*total/17)/2;
    const int top=captureBox_ ? captureBox_->height()+8 : 0;
    const int rowHeight=(height()-top)/5;
    return QRect(left+x*width()/17, top+int(k.row)*rowHeight,
                 (x+int(k.width))*width()/17-x*width()/17,rowHeight).adjusted(2,2,-2,-2);
}

int ScKeyboardWidget::hit(QPoint point) const {
    for (int i=0; i<count; ++i)
        if (keyRect(i).contains(point)) return i;
    return -1;
}

void ScKeyboardWidget::press(int index, bool down) {
    if (index<0) return;
    auto id=keys[index].id;
    if (down) {
        selected_=index;
        if (modifier(id)) virtual_.flip(id);
        else virtual_.set(id);
    } else if (!modifier(id)) {
        virtual_.reset(id);
        for (auto& k : keys) if (modifier(k.id)) virtual_.reset(k.id);
    }
    send();
}

void ScKeyboardWidget::confirm(bool down) {
    if (down && pressed_<0) press(pressed_=selected_, true);
    if (!down) {
        press(pressed_, false);
        pressed_=-1;
    }
}

void ScKeyboardWidget::navigate(MenuNavigation nav) {
    if (nav==MenuNavigation::Back) { if (dismiss) dismiss(); return; }
    int row=int(keys[selected_].row);
    int target=row+(nav==MenuNavigation::Up ? -1 : nav==MenuNavigation::Down ? 1 : 0);
    int best=selected_,distance=width()+1;
    if (row!=target) {
        for (int i=0; i<count; ++i) if (int(keys[i].row)==target) {
            int dx=qAbs(keyRect(i).center().x()-keyRect(selected_).center().x());
            if (dx<distance) { best=i; distance=dx; }
        }
    } else {
        int i=selected_+(nav==MenuNavigation::Left ? -1 : nav==MenuNavigation::Right ? 1 : 0);
        if (i>=0 && i<count && int(keys[i].row)==row) best=i;
    }
    if (best!=selected_) { selected_=best; update(); }
}

bool ScKeyboardWidget::event(QEvent* e) {
    switch(e->type()) {
    case QEvent::MouseButtonPress: case QEvent::MouseButtonDblClick: {
        auto* m=static_cast<QMouseEvent*>(e);
        if(m->button()==Qt::LeftButton) {
            int i=hit(m->position().toPoint());
            if(i>=0 && pressed_<0) press(pressed_=i,true);
        }
        return true;
    }
    case QEvent::MouseButtonRelease: confirm(false); return true;
    case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd: {
        auto* t=static_cast<QTouchEvent*>(e);
        for(const auto& p:t->points()) {
            if(p.state()==QEventPoint::Pressed)press(hit(p.position().toPoint()),true);
            if(p.state()==QEventPoint::Released)press(hit(p.pressPosition().toPoint()),false);
        }
        e->accept();
        return true;
    }
    case QEvent::TouchCancel: case QEvent::Hide: case QEvent::WindowDeactivate:
        releaseKeys(); break;
    default: break;
    }
    return QWidget::event(e);
}

void ScKeyboardWidget::closeEvent(QCloseEvent* e) {
    QWidget::closeEvent(e);
    if(dismiss) dismiss();
}

void ScKeyboardWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    auto bg=palette().window().color();
    bool dark=bg.lightness()<128;
    QColor accent(dark ? "#6ee1ee" : "#006673");
    p.fillRect(rect(),bg);
    auto f=font();
    f.setPixelSize(qMax(8,qMin(height()/13,width()/49)));
    p.setFont(f);
    bool kana=japanese_ && QFontMetrics(f).inFont(QChar(0x30ab));
    for (int i=0; i<count; ++i) {
        auto& k=keys[i];
        auto r=keyRect(i);
        bool held=last_[k.id];
        p.setPen(panel_ && selected_==i ? QPen(accent,2) : QPen(palette().mid().color()));
        p.setBrush(held ? accent : palette().button().color());
        p.drawRoundedRect(r,4,4);
        p.setPen(held ? bg : palette().buttonText().color());
        QString label=QString::fromLatin1(k.name);
        if (k.id==4 && !japanese_) label=QStringLiteral("Eng");
        if (k.id==68) label=QStringLiteral("¥");
        if (k.id==41) label=QStringLiteral("π");
        if (kana && *k.kana && k.id!=4 && r.height()>=2*p.fontMetrics().height())
            label += "\n"+QString::fromUtf8(k.kana);
        if (k.id==65 || k.id==77 || k.id==53 || k.id==78) {
            p.save();
            p.translate(r.center());
            p.rotate(k.id==65 ? 180 : k.id==53 ? 90 : k.id==78 ? -90 : 0);
            const int a=qMax(2,qMin(r.width(),r.height())/5);
            p.drawLine(-a,0,a,0); p.drawLine(0,-a,a,0); p.drawLine(0,a,a,0);
            p.restore();
        } else p.drawText(r,Qt::AlignCenter,label);
    }
}
