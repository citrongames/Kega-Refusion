#include "MenuControlsDialog.h"
#include "i18n/Localization.h"
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QHBoxLayout>
namespace { QString loc(const char* text){return Localization::text(QString::fromUtf8(text));} }
MenuControlsDialog::MenuControlsDialog(InputManager& input,QWidget* parent)
 :QDialog(parent,Qt::Dialog|Qt::CustomizeWindowHint|Qt::WindowTitleHint|Qt::WindowSystemMenuHint|Qt::WindowCloseButtonHint),input_(input),keys_(input.menuMapping()){
    setWindowTitle(loc("Управление интерфейсом"));setObjectName("menuControlsDialog");resize(700,470);
    auto* layout=new QVBoxLayout(this);devices_=new QComboBox(this);devices_->setObjectName("menuControlDevice");layout->addWidget(devices_);
    table_=new QTableWidget(8,3,this);table_->setObjectName("menuControlBindings");
    table_->setHorizontalHeaderLabels({loc("Действие"),loc("Клавиатура"),loc("Геймпад")});
    table_->verticalHeader()->hide();table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->viewport()->installEventFilter(this);layout->addWidget(table_,1);
    auto* row=new QHBoxLayout;layout->addLayout(row);
    auto add=[&](const char* title,auto callback){auto* button=new QPushButton(loc(title),this);row->addWidget(button);connect(button,&QPushButton::clicked,this,callback);return button;};
    add("Назначить",[this]{sequence_.clear();begin(table_->currentRow(),table_->currentColumn());});
    add("Назначить всё",[this]{stop();sequence_={0,1,2,3,4,5,6,7};begin(0,table_->currentColumn()==2?2:1);});
    add("Очистить",[this]{clear(table_->currentRow(),table_->currentColumn());});
    add("По умолчанию",[this]{stop();sequence_.clear();keys_=InputManager::defaultMenuMapping();draft()=keys_;refresh();});
    status_=new QLabel(this);status_->setWordWrap(true);status_->setMinimumHeight(36);layout->addWidget(status_);
    auto* buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel,this);layout->addWidget(buttons);
    buttons->button(QDialogButtonBox::Ok)->setText(loc("Применить"));buttons->button(QDialogButtonBox::Cancel)->setText(loc("Отмена"));
    connect(buttons,&QDialogButtonBox::accepted,this,[this]{apply();accept();});connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    timer_=new QTimer(this);timer_->setSingleShot(true);timer_->setInterval(10000);
    connect(timer_,&QTimer::timeout,this,[this]{stop();sequence_.clear();status_->setText(loc("Назначение отменено или время ожидания истекло."));});
    connect(devices_,&QComboBox::currentIndexChanged,this,[this]{stop();sequence_.clear();refresh();});
    connect(&input_,&InputManager::devicesChanged,this,&MenuControlsDialog::refreshDevices);
    connect(&input_,&InputManager::captureCancelled,this,[this]{if(captureColumn_==2){stop();sequence_.clear();}});
    connect(&input_,&InputManager::bindingCaptured,this,[this](const PadBinding& binding){
        if(captureRow_<0||captureColumn_!=2)return;
        input_.assignMenuPad(draft(),captureDevice_,InputManager::menuTargets()[captureRow_],binding,!sequence_.isEmpty());advance();
    });
    refreshDevices();table_->setCurrentCell(0,1);qApp->installEventFilter(this);
}
MenuControlsDialog::~MenuControlsDialog(){stop();qApp->removeEventFilter(this);}
QString MenuControlsDialog::deviceKey()const{return devices_->currentData().toString();}
PlayerMapping& MenuControlsDialog::draft(){const auto key=deviceKey();if(!drafts_.contains(key))drafts_.insert(key,input_.menuMapping(key));return drafts_[key];}
void MenuControlsDialog::refreshDevices(){
    const auto selected=deviceKey();QSignalBlocker blocker(devices_);devices_->clear();
    for(const auto& d:input_.devices())devices_->addItem(d.name,d.key);
    if(devices_->count()==0)devices_->addItem(loc("Без геймпада"),QString());
    int index=devices_->findData(selected);devices_->setCurrentIndex(index<0?0:index);
    if(captureRow_>=0){stop();sequence_.clear();}refresh();
}
void MenuControlsDialog::refresh(){
    const auto& m=draft();const auto targets=InputManager::menuTargets();
    for(int row=0;row<targets.size();++row){const int target=targets[row];QStringList keyboard,pad;
        for(int slot=0;slot<2;++slot){int key=keys_.keyboardBinding(target,slot);if(key)keyboard.append(QKeySequence(key).toString(QKeySequence::NativeText));
            const auto binding=m.padBinding(target,slot);if(binding.kind!=PadBinding::None)pad.append(input_.bindingName(ConsoleProfile::MegaDrive,deviceKey(),target,binding));}
        const QString values[]={InputManager::menuTargetName(target),keyboard.isEmpty()?QStringLiteral("—"):keyboard.join(" / "),pad.isEmpty()?QStringLiteral("—"):pad.join(" / ")};
        for(int col=0;col<3;++col){auto* cell=table_->item(row,col);if(!cell){cell=new QTableWidgetItem;table_->setItem(row,col,cell);}cell->setText(values[col]);cell->setToolTip(values[col]);
            cell->setData(Qt::BackgroundRole,{});cell->setData(Qt::ForegroundRole,{});}
    }
    if(captureRow_>=0){auto* cell=table_->item(captureRow_,captureColumn_);cell->setText(loc("Ожидание ввода…"));cell->setBackground(QColor(169,45,49));cell->setForeground(Qt::white);table_->clearSelection();}
}
void MenuControlsDialog::begin(int row,int column){
    stop();if(row<0||column<1||column>2)return;
    if(column==2&&deviceKey().isEmpty()){status_->setText(loc("Для назначения кнопки подключите геймпад."));sequence_.clear();return;}
    captureRow_=row;captureColumn_=column;captureDevice_=deviceKey();
    status_->setStyleSheet(QStringLiteral("color: #24964b"));status_->setText(loc(column==1?"Нажмите клавишу или сочетание.":"Нажмите кнопку геймпада."));
    refresh();timer_->start();if(column==2)input_.beginCapture(captureDevice_,0);
}
void MenuControlsDialog::stop(){const bool pad=captureColumn_==2;captureRow_=-1;captureColumn_=0;
    if(timer_)timer_->stop();
    if(pad&&input_.capturing())input_.cancelCapture();
    if(table_&&devices_)refresh();
}
void MenuControlsDialog::advance(){
    const int column=captureColumn_;stop();status_->clear();
    if(!sequence_.isEmpty()){sequence_.removeFirst();if(!sequence_.isEmpty())begin(sequence_.first(),column);}
}
void MenuControlsDialog::clear(int row,int column){
    stop();sequence_.clear();if(row<0||column<1||column>2)return;const int target=InputManager::menuTargets()[row];
    if(column==1){keys_.setKeyboardBinding(target,0,0);keys_.setKeyboardBinding(target,1,0);}
    else{draft().setPadBinding(target,0,{});draft().setPadBinding(target,1,{});}refresh();
}
void MenuControlsDialog::apply(){
    stop();input_.setMenuMapping({},keys_);
    for(auto it=drafts_.begin();it!=drafts_.end();++it){if(it.key().isEmpty())continue;it->keyboard=keys_.keyboard;it->keyboardSecondary=keys_.keyboardSecondary;input_.setMenuMapping(it.key(),it.value());}
}
bool MenuControlsDialog::eventFilter(QObject* watched,QEvent* event){
    if(watched==table_->viewport()&&(event->type()==QEvent::MouseButtonDblClick||event->type()==QEvent::MouseButtonPress)){
        auto* mouse=static_cast<QMouseEvent*>(event);const auto index=table_->indexAt(mouse->position().toPoint());
        if(mouse->button()==Qt::MiddleButton){clear(index.row(),index.column());return true;}
        if(event->type()==QEvent::MouseButtonDblClick&&mouse->button()==Qt::LeftButton){sequence_.clear();begin(index.row(),index.column());return true;}
    }
    if(event->type()==QEvent::ApplicationDeactivate){stop();sequence_.clear();}
    if(captureRow_<0||!isVisible())return false;
    if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
    if(event->type()!=QEvent::KeyPress&&event->type()!=QEvent::KeyRelease)return false;
    auto* key=static_cast<QKeyEvent*>(event);if(event->type()!=QEvent::KeyPress||key->isAutoRepeat())return true;
    if(captureColumn_!=1){if(key->key()==Qt::Key_Escape){stop();sequence_.clear();}return true;}
    if(key->key()==Qt::Key_Shift||key->key()==Qt::Key_Control||key->key()==Qt::Key_Alt||key->key()==Qt::Key_AltGr||key->key()==Qt::Key_Meta)return true;
    int chord=InputManager::keyboardChord(*key);if(!chord||key->key()==Qt::Key_unknown)return true;
    input_.assignMenuKey(keys_,InputManager::menuTargets()[captureRow_],chord,!sequence_.isEmpty());advance();return true;
}
