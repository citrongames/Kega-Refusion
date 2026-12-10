#include "MenuControlsPage.h"
#include "BindingTable.h"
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
    devices_=new QComboBox(this);devices_->setObjectName("menuControlDevice");devices_->setMinimumWidth(230);
    auto* source=new QHBoxLayout;
    source->addWidget(new QLabel(loc("Геймпад"),this));source->addWidget(devices_);source->addStretch(1);
    layout->addLayout(source);
    table_=new QTableWidget(9,3,this);table_->setObjectName("menuControlBindings");
    table_->setHorizontalHeaderLabels({loc("Действие"),loc("Клавиатура"),loc("Геймпад")});
    configureBindingTable(table_,125);
    table_->setToolTip(loc("Двойной щелчок — добавить назначение; третье заменяет самое старое. Средняя кнопка мыши — очистить оба назначения."));
    table_->viewport()->installEventFilter(this);layout->addWidget(table_,1);
    connect(table_,&QTableWidget::currentCellChanged,this,[this](int row,int column){
        if(captureRow_>=0&&(row!=captureRow_||column!=captureColumn_))cancelCapture();
        emit stateChanged();
    });
    timer_=new QTimer(this);timer_->setSingleShot(true);timer_->setInterval(10000);
    connect(timer_,&QTimer::timeout,this,[this]{stop();sequence_.clear();emit feedbackChanged(loc("Назначение отменено или время ожидания истекло."));});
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
QString MenuControlsPage::deviceKey()const{
    const auto selected=devices_->currentData().toString();
    return selected==QStringLiteral("auto")?automaticDevice_:selected;
}
PlayerMapping& MenuControlsPage::draft(){const auto key=deviceKey();if(!drafts_.contains(key))drafts_.insert(key,input_.menuMapping(key));return drafts_[key];}
void MenuControlsPage::refreshDevices(){
    const auto selected=devices_->currentData().toString();QSignalBlocker blocker(devices_);devices_->clear();
    const auto available=input_.devices();
    automaticDevice_=available.isEmpty()?QString():available.first().key;
    const auto name=available.isEmpty()?loc("Без геймпада"):available.first().name;
    devices_->addItem(loc("Авто (%1)").arg(name),QStringLiteral("auto"));
    for(const auto& d:available)devices_->addItem(d.name,d.key);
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
            cell->setData(waitingForBindingRole,row==captureRow_&&col==captureColumn_);}
    }
    emit stateChanged();
}
void MenuControlsPage::begin(int row,int column){
    stop();if(row<0||column<0||column>2)return;
    if(column==0)column=1;
    table_->setCurrentCell(row,column);table_->scrollToItem(table_->item(row,column));
    const auto device=deviceKey();
    if(column==2&&device.isEmpty()){emit feedbackChanged(loc("Для назначения кнопки подключите геймпад."),true);sequence_.clear();return;}
    if(column==2&&targets()[row]==MenuCommand&&openingPadAvailable&&!openingPadAvailable(device)){
        emit feedbackChanged(loc("Сначала выберите этот геймпад для порта консоли."),true);sequence_.clear();return;
    }
    captureRow_=row;captureColumn_=column;captureDevice_=device;
    emit feedbackChanged(loc(column==1?"Нажмите клавишу или сочетание.":"Нажмите кнопку геймпада."));
    refresh();timer_->start();if(column==2)input_.beginCapture(captureDevice_,0);
}
void MenuControlsPage::stop(){const bool pad=captureColumn_==2;captureRow_=-1;captureColumn_=0;
    if(timer_)timer_->stop();
    if(pad&&input_.capturing())input_.cancelCapture();
    if(table_&&devices_)refresh();
}
void MenuControlsPage::advance(){
    const int column=captureColumn_;stop();emit feedbackChanged({});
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
        emit feedbackChanged(loc("Эта клавиша или сочетание зарезервированы."),true);return true;
    }
    assignKey(targets()[captureRow_],chord,!sequence_.isEmpty());
    advance();return true;
}

void MenuControlsPage::cancelCapture(){stop();sequence_.clear();emit feedbackChanged({});}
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

void MenuControlsPage::assignSelected(){sequence_.clear();begin(table_->currentRow(),table_->currentColumn());}
void MenuControlsPage::startSequence(){
    stop();sequence_.clear();for(int row=0;row<table_->rowCount();++row)sequence_.append(row);
    begin(0,table_->currentColumn()==2?2:1);
}
void MenuControlsPage::skipCapture(){if(canSkip())advance();}
void MenuControlsPage::clearSelected(int column){clear(table_->currentRow(),column);}
bool MenuControlsPage::hasSelection()const{return table_->currentRow()>=0;}
void MenuControlsPage::resetDefaults(){
    cancelCapture();keys_=InputManager::defaultMenuMapping();draft()=keys_;
    if(assignOpeningKey)assignOpeningKey(InputManager::defaultCommandKey(MenuCommand),true);
    if(assignOpeningPad)assignOpeningPad(deviceKey(),{PadBinding::Automatic,0,0},true);
    refresh();
}
