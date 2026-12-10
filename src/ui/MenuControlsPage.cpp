#include "MenuControlsPage.h"
#include "input/BindingEditor.h"
#include "i18n/Localization.h"
#include <QApplication>
#include <QComboBox>
#include <QHideEvent>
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
MenuControlsPage::MenuControlsPage(InputManager& input,QWidget* parent)
 :QWidget(parent),input_(input),keys_(input.menuMapping()){
    setObjectName("menuControlsPage");
    auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);
    devices_=new QComboBox(this);devices_->setObjectName("menuControlDevice");layout->addWidget(devices_);
    table_=new QTableWidget(9,3,this);table_->setObjectName("menuControlBindings");
    table_->setHorizontalHeaderLabels({loc("Действие"),loc("Клавиатура"),loc("Геймпад")});
    table_->verticalHeader()->hide();table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->viewport()->installEventFilter(this);layout->addWidget(table_,1);
    auto* row=new QHBoxLayout;layout->addLayout(row);
    auto add=[&](const char* title,auto callback){auto* button=new QPushButton(loc(title),this);row->addWidget(button);connect(button,&QPushButton::clicked,this,callback);return button;};
    add("Назначить",[this]{sequence_.clear();begin(table_->currentRow(),table_->currentColumn());});
    add("Назначить всё",[this]{stop();sequence_={0,1,2,3,4,5,6,7,8};begin(0,table_->currentColumn()==2?2:1);});
    add("Очистить",[this]{clear(table_->currentRow(),table_->currentColumn());});
    add("По умолчанию",[this]{stop();sequence_.clear();keys_=InputManager::defaultMenuMapping();draft()=keys_;
        if(assignOpeningKey)assignOpeningKey(InputManager::defaultCommandKey(MenuCommand),true);
        if(assignOpeningPad)assignOpeningPad(deviceKey(),{PadBinding::Automatic,0,0},true);
        refresh();});
    status_=new QLabel(this);status_->setWordWrap(true);status_->setMinimumHeight(36);layout->addWidget(status_);
    timer_=new QTimer(this);timer_->setSingleShot(true);timer_->setInterval(10000);
    connect(timer_,&QTimer::timeout,this,[this]{stop();sequence_.clear();status_->setText(loc("Назначение отменено или время ожидания истекло."));});
    connect(devices_,&QComboBox::currentIndexChanged,this,[this]{stop();sequence_.clear();refresh();});
    connect(&input_,&InputManager::devicesChanged,this,&MenuControlsPage::refreshDevices);
    connect(&input_,&InputManager::captureCancelled,this,[this]{if(captureColumn_==2){stop();sequence_.clear();}});
    connect(&input_,&InputManager::bindingCaptured,this,[this](const PadBinding& binding){
        if(captureRow_<0||captureColumn_!=2)return;
        assignPad(targets()[captureRow_],binding,!sequence_.isEmpty());
        advance();
    });
    refreshDevices();table_->setCurrentCell(0,1);qApp->installEventFilter(this);
}
MenuControlsPage::~MenuControlsPage(){stop();qApp->removeEventFilter(this);}
QString MenuControlsPage::deviceKey()const{return devices_->currentData().toString();}
PlayerMapping& MenuControlsPage::draft(){const auto key=deviceKey();if(!drafts_.contains(key))drafts_.insert(key,input_.menuMapping(key));return drafts_[key];}
void MenuControlsPage::refreshDevices(){
    const auto selected=deviceKey();QSignalBlocker blocker(devices_);devices_->clear();
    for(const auto& d:input_.devices())devices_->addItem(d.name,d.key);
    if(devices_->count()==0)devices_->addItem(loc("Без геймпада"),QString());
    int index=devices_->findData(selected);devices_->setCurrentIndex(index<0?0:index);
    if(captureRow_>=0){stop();sequence_.clear();}refresh();
}
void MenuControlsPage::refresh(){
    const auto& m=draft();const auto targetList=targets();
    for(int row=0;row<targetList.size();++row){const int target=targetList[row];QStringList keyboard,pad;
        const auto opening=target==MenuCommand&&openingMapping?openingMapping(deviceKey()):PlayerMapping{};
        const auto& keyMap=target==MenuCommand?opening:keys_;
        const auto& padMap=target==MenuCommand?opening:m;
        const auto device=deviceKey();
        for(int slot=0;slot<2;++slot){int key=keyMap.keyboardBinding(target,slot);if(key)keyboard.append(QKeySequence(key).toString(QKeySequence::NativeText));
            const auto binding=padMap.padBinding(target,slot);if(binding.kind!=PadBinding::None)pad.append(input_.bindingName(ConsoleProfile::MegaDrive,device,target,binding));}
        const QString values[]={target==MenuCommand?loc("Открыть меню"):InputManager::menuTargetName(target),keyboard.isEmpty()?QStringLiteral("—"):keyboard.join(" / "),pad.isEmpty()?QStringLiteral("—"):pad.join(" / ")};
        for(int col=0;col<3;++col){auto* cell=table_->item(row,col);if(!cell){cell=new QTableWidgetItem;table_->setItem(row,col,cell);}cell->setText(values[col]);cell->setToolTip(values[col]);
            cell->setData(Qt::BackgroundRole,{});cell->setData(Qt::ForegroundRole,{});}
    }
    if(captureRow_>=0){auto* cell=table_->item(captureRow_,captureColumn_);cell->setText(loc("Ожидание ввода…"));cell->setBackground(QColor(169,45,49));cell->setForeground(Qt::white);table_->clearSelection();}
}
void MenuControlsPage::begin(int row,int column){
    stop();if(row<0||column<1||column>2)return;
    const auto device=deviceKey();
    if(column==2&&device.isEmpty()){status_->setText(loc("Для назначения кнопки подключите геймпад."));sequence_.clear();return;}
    if(column==2&&targets()[row]==MenuCommand&&openingPadAvailable&&!openingPadAvailable(device)){
        status_->setText(loc("Сначала выберите этот геймпад для порта консоли."));sequence_.clear();return;
    }
    captureRow_=row;captureColumn_=column;captureDevice_=device;
    status_->setStyleSheet(QStringLiteral("color: #24964b"));status_->setText(loc(column==1?"Нажмите клавишу или сочетание.":"Нажмите кнопку геймпада."));
    refresh();timer_->start();if(column==2)input_.beginCapture(captureDevice_,0);
}
void MenuControlsPage::stop(){const bool pad=captureColumn_==2;captureRow_=-1;captureColumn_=0;
    if(timer_)timer_->stop();
    if(pad&&input_.capturing())input_.cancelCapture();
    if(table_&&devices_)refresh();
}
void MenuControlsPage::advance(){
    const int column=captureColumn_;stop();status_->clear();
    if(!sequence_.isEmpty()){sequence_.removeFirst();if(!sequence_.isEmpty())begin(sequence_.first(),column);}
}
void MenuControlsPage::clear(int row,int column){
    stop();sequence_.clear();if(row<0||column<1||column>2)return;const int target=targets()[row];
    if(target==MenuCommand){if(column==1){if(assignOpeningKey)assignOpeningKey(0,true);}else if(assignOpeningPad)assignOpeningPad(deviceKey(),{},true);refresh();return;}
    if(column==1){keys_.setKeyboardBinding(target,0,0);keys_.setKeyboardBinding(target,1,0);}
    else{draft().setPadBinding(target,0,{});draft().setPadBinding(target,1,{});}refresh();
}
void MenuControlsPage::apply(){
    stop();input_.setMenuMapping({},keys_);
    for(auto it=drafts_.begin();it!=drafts_.end();++it){if(it.key().isEmpty())continue;it->keyboard=keys_.keyboard;it->keyboardSecondary=keys_.keyboardSecondary;input_.setMenuMapping(it.key(),it.value());}
}
bool MenuControlsPage::eventFilter(QObject* watched,QEvent* event){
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
    if(targets()[captureRow_]==MenuCommand&&InputManager::reservedKeyboardKey(chord)){
        status_->setText(loc("Эта клавиша или сочетание зарезервированы."));return true;
    }
    assignKey(targets()[captureRow_],chord,!sequence_.isEmpty());
    advance();return true;
}

void MenuControlsPage::cancelCapture(){stop();sequence_.clear();status_->clear();}
void MenuControlsPage::hideEvent(QHideEvent* event){cancelCapture();QWidget::hideEvent(event);}

QVector<int> MenuControlsPage::targets(){auto values=InputManager::menuTargets();values.prepend(MenuCommand);return values;}

void MenuControlsPage::assignKey(int target,int key,bool replace){
    if(target==MenuCommand){
        if(assignOpeningKey&&!assignOpeningKey(key,replace))return;
        for(int other:InputManager::menuTargets())BindingEditor::removeKey(keys_,other,key);
    }else{
        if(openingMapping&&assignOpeningKey){
            auto opening=openingMapping(deviceKey());
            if(BindingEditor::removeKey(opening,MenuCommand,key)){
                assignOpeningKey(opening.keyboardBinding(MenuCommand,0),true);
                if(int second=opening.keyboardBinding(MenuCommand,1))assignOpeningKey(second,false);
            }
        }
        input_.assignMenuKey(keys_,target,key,replace);
    }
}
void MenuControlsPage::assignPad(int target,const PadBinding& binding,bool replace){
    // Resolve Auto while the captured physical input is still held. Work on one
    // temporary combined map so the existing conflict/alternative rules apply.
    auto combined=draft();
    if(openingMapping){const auto opening=openingMapping(captureDevice_);
        for(int slot=0;slot<2;++slot)combined.setPadBinding(MenuCommand,slot,opening.padBinding(MenuCommand,slot));}
    input_.assignMenuPad(combined,captureDevice_,target,binding,replace);
    if(assignOpeningPad){
        if(target==MenuCommand)assignOpeningPad(captureDevice_,binding,replace);
        else if(openingMapping){const auto opening=openingMapping(captureDevice_);
            if(!(opening.padBinding(MenuCommand,0)==combined.padBinding(MenuCommand,0))||
               !(opening.padBinding(MenuCommand,1)==combined.padBinding(MenuCommand,1))){
                assignOpeningPad(captureDevice_,{},true);
                for(int slot=0;slot<2;++slot){const auto kept=combined.padBinding(MenuCommand,slot);
                    if(kept.kind!=PadBinding::None)assignOpeningPad(captureDevice_,kept,false);}
            }
        }
    }
    // Opening stays in the existing command profile, never in the navigation store.
    combined.pad.remove(MenuCommand);combined.padSecondary.remove(MenuCommand);
    draft()=combined;
}
