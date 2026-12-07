#include "GamepadControls.h"
#include "GamepadMenu.h"
#include "input/BindingEditor.h"
#include "i18n/Localization.h"
#include <QMenu>
#include <QAction>
#include <algorithm>
namespace { QString loc(const char* text){return Localization::text(QString::fromUtf8(text));} }
GamepadControls::GamepadControls(InputManager& input,GamepadMenu& menu):QObject(&menu),input_(input),menu_(menu){
    auto page=[&](const char* title,const char* name){auto* p=new QMenu(loc(title),&menu);p->setObjectName(name);return p;};
    root_=page("Управление","gamepadControls");playerMenu_=page("Игрок","gamepadControlPlayer");
    devices_=page("Геймпад","gamepadControlDevices");buttons_=page("Кнопки","gamepadControlButtons");
    commands_=page("Команды","gamepadControlCommands");options_=page("Назначение","gamepadControlBinding");
    capture_=page("Назначение","gamepadControlCapture");
    for(int player=0;player<int(MaxControllerPlayers);++player){
        auto* a=root_->addAction(QString());players_.push_back(a);
        connect(a,&QAction::triggered,this,[this,player]{player_=player;menu_.openPage(playerMenu_);});
    }
    background_=root_->addAction(loc("Геймпад работает в фоне"));background_->setCheckable(true);
    connect(background_,&QAction::triggered,&input_,&InputManager::setBackgroundGamepadEnabled);
    mouseCapture_=root_->addAction(loc("Захватывать мышь"));mouseCapture_->setCheckable(true);
    connect(mouseCapture_,&QAction::triggered,&input_,&InputManager::setMouseCaptureEnabled);
    device_=playerMenu_->addMenu(devices_);deadzone_=playerMenu_->addAction(QString());deadzone_->setProperty("gamepadAdjustable",true);
    connect(deadzone_,&QAction::triggered,this,[this]{auto m=editableMapping(player_);m.deadzonePercent=m.deadzonePercent>=60?5:m.deadzonePercent+5;input_.setMapping(profile_,player_,m);refreshPlayer();});
    connect(&menu_,&GamepadMenu::adjusted,this,[this](QAction* action,int direction){if(action!=deadzone_)return;
        auto m=editableMapping(player_);m.deadzonePercent=std::clamp(m.deadzonePercent+direction*5,5,60);input_.setMapping(profile_,player_,m);refreshPlayer();});
    playerMenu_->addMenu(buttons_);playerMenu_->addMenu(commands_);
    auto* assign=options_->addAction(loc("Назначить"));connect(assign,&QAction::triggered,this,[this]{sequence_.clear();menu_.openPage(capture_);startCapture();});
    auto* clear=options_->addAction(loc("Очистить"));connect(clear,&QAction::triggered,this,&GamepadControls::clearBinding);
    waiting_=capture_->addAction(QString());waiting_->setEnabled(false);
    menu_.setActionHint(waiting_,QStringLiteral("Esc — ")+loc("Отмена"));
    accept_=capture_->addAction(loc("Применить"));accept_->setObjectName("gamepadBindingAccept");connect(accept_,&QAction::triggered,this,&GamepadControls::applyCaptured);
    retry_=capture_->addAction(loc("Повторить"));connect(retry_,&QAction::triggered,this,&GamepadControls::startCapture);
    connect(&menu_,&GamepadMenu::pageOpened,this,[this](QMenu* page){
        if(page==root_)refreshRoot();else if(page==playerMenu_)refreshPlayer();else if(page==devices_)populateDevices();
        else if(page==buttons_||page==commands_)populateBindings(page,page==commands_);else if(page==options_)refreshOptions();
    });
    connect(&menu_,&GamepadMenu::pageClosed,this,[this](QMenu* page){if(page==capture_){stopCapture();sequence_.clear();}});
    connect(&input_,&InputManager::bindingCaptured,this,&GamepadControls::captured);
    connect(&input_,&InputManager::captureCancelled,this,[this]{if(!waitingForInput_)return;waitingForInput_=false;
        waiting_->setText(loc("Назначение отменено или время ожидания истекло."));accept_->setEnabled(false);retry_->setEnabled(true);});
    connect(&input_,&InputManager::devicesChanged,this,[this]{
        if(!menu_.isVisible())return;
        if(menu_.activePage()==devices_)populateDevices();else if(menu_.activePage()==playerMenu_)refreshPlayer();
    });
    menu_.addEntry(root_->menuAction(),1);
}
PlayerMapping GamepadControls::editableMapping(int player) const {
    auto mapping=input_.ordinaryMapping(profile_,player);
    // setMapping expects the active adapter connection, but ordinary device
    // types must survive J-Cart/movie overrides when editing only bindings.
    mapping.connected=input_.mapping(profile_,player).connected;
    return mapping;
}
void GamepadControls::refreshRoot(){
    profile_=input_.profile();root_->setProperty("gamepadHeading",loc("Управление")+QStringLiteral(" — ")+InputManager::profileName(profile_));
    int count=(profile_==ConsoleProfile::GameGear||profile_==ConsoleProfile::Pico)?1:int(adapterPlayerCount(input_.adapter()));
    if(input_.jcart())count=std::max(count,int(input_.jcartPlayerBase()+2));
    if(profile_==ConsoleProfile::MegaDrive&&input_.controllerType(1)==ControllerType::Justifier)count=std::max(count,3);
    for(int p=0;p<players_.size();++p){players_[p]->setText(loc("Игрок %1").arg(p+1));players_[p]->setVisible(p<count);}
    background_->setChecked(input_.backgroundGamepadEnabled());mouseCapture_->setChecked(input_.mouseCaptureEnabled());
}
QString GamepadControls::targetName(int target)const{return target>=16?BindingEditor::commandName(target):InputManager::targetName(profile_,target,input_.controllerType(player_));}
QString GamepadControls::bindingName(int target)const{
    const auto m=input_.mapping(profile_,player_);const auto key=input_.assignedDeviceKey(player_);QStringList names;
    for(int slot=0;slot<2;++slot)if(m.padBinding(target,slot).kind!=PadBinding::None)names.push_back(input_.bindingName(profile_,key,target,m.padBinding(target,slot)));
    return names.isEmpty()?QStringLiteral("—"):names.join(QStringLiteral(" / "));
}
void GamepadControls::refreshPlayer(){
    playerMenu_->setProperty("gamepadHeading",loc("Игрок %1").arg(player_+1));
    const auto m=input_.mapping(profile_,player_);QString name=m.deviceKey=="auto"?loc("Авто"):m.deviceKey=="none"?loc("Нет"):m.deviceKey;
    for(const auto& d:input_.devices())if(d.key==(m.deviceKey=="auto"?input_.assignedDeviceKey(player_):m.deviceKey)){name=m.deviceKey=="auto"?loc("Авто")+" ("+d.name+")":d.name;break;}
    device_->setText(loc("Геймпад")+QStringLiteral(": ")+name);
    deadzone_->setText(loc("Мёртвая зона")+QStringLiteral(": %1%").arg(m.deadzonePercent));
}
void GamepadControls::setDevice(const QString& key){auto m=editableMapping(player_);m.deviceKey=key;input_.setMapping(profile_,player_,m);populateDevices();refreshPlayer();}
void GamepadControls::populateDevices(){
    devices_->clear();const auto current=input_.mapping(profile_,player_).deviceKey;
    auto add=[&](const QString& name,const QString& key){auto* a=devices_->addAction(name);a->setCheckable(true);a->setChecked(current==key);connect(a,&QAction::triggered,this,[this,key]{setDevice(key);});};
    QString autoName=loc("Авто");for(const auto& d:input_.devices())if(d.key==input_.assignedDeviceKey(player_)){autoName+=" ("+d.name+")";break;}
    add(autoName,"auto");add(loc("Нет"),"none");for(const auto& d:input_.devices())add(d.name,d.key);
}
void GamepadControls::populateBindings(QMenu* page,bool commands){
    page->clear();const auto m=input_.mapping(profile_,player_);
    const auto targets=commands?BindingEditor::commands:InputManager::gameTargets(profile_,m.sixButton,input_.controllerType(player_));
    auto* all=page->addAction(loc("Назначить всё"));connect(all,&QAction::triggered,this,[this,targets]{sequence_=targets;if(sequence_.isEmpty())return;target_=sequence_.first();menu_.openPage(capture_);startCapture();});
    for(int target:targets){auto* a=page->addAction(targetName(target)+QStringLiteral(": ")+bindingName(target));a->setProperty("bindingTarget",target);
        connect(a,&QAction::triggered,this,[this,target]{target_=target;menu_.openPage(options_);});}
}
void GamepadControls::refreshOptions(){
    options_->setProperty("gamepadHeading",targetName(target_));
    menu_.setActionHint(options_->actions().first(),bindingName(target_));
    for(auto* page:{buttons_,commands_})for(auto* a:page->actions())if(a->property("bindingTarget").isValid()){
        const int t=a->property("bindingTarget").toInt();a->setText(targetName(t)+QStringLiteral(": ")+bindingName(t));
    }
}
void GamepadControls::clearBinding(){auto m=editableMapping(player_);m.setPadBinding(target_,0,{});m.setPadBinding(target_,1,{});input_.setMapping(profile_,player_,m);refreshOptions();}
void GamepadControls::stopCapture(){waitingForInput_=false;pending_={};if(input_.capturing())input_.cancelCapture();}
void GamepadControls::startCapture(){
    stopCapture();capture_->setProperty("gamepadHeading",targetName(target_));accept_->setEnabled(false);retry_->setEnabled(false);
    captureDevice_=input_.assignedDeviceKey(player_);
    if(captureDevice_.isEmpty()){waiting_->setText(loc("Для назначения кнопки подключите геймпад."));retry_->setEnabled(true);return;}
    waiting_->setText(loc("Нажмите кнопку, затем подтвердите назначение."));waitingForInput_=true;input_.beginCapture(captureDevice_,player_);
}
void GamepadControls::captured(const PadBinding& binding){
    if(!waitingForInput_||menu_.activePage()!=capture_)return;
    waitingForInput_=false;pending_=binding;waiting_->setText(InputManager::bindingName(binding));accept_->setEnabled(true);retry_->setEnabled(true);
    // The captured button must be released before it can confirm or leave this page.
    input_.setMenuNavigation(false);input_.setMenuNavigation(true,menu_.window()->isActiveWindow());
    if(menu_.selectedAction()==waiting_)menu_.navigate(MenuNavigation::Down);
}
void GamepadControls::applyCaptured(){
    if(pending_.kind==PadBinding::None)return;
    if(input_.profile()!=profile_||input_.assignedDeviceKey(player_)!=captureDevice_){
        pending_={};accept_->setEnabled(false);waiting_->setText(loc("Геймпад недоступен. Повторите назначение."));return;
    }
    QVector<PlayerMapping> mappings;QVector<QString> keys;QVector<QVector<int>> targets;
    for(int p=0;p<int(MaxControllerPlayers);++p){mappings.push_back(input_.mapping(profile_,p));keys.push_back(input_.assignedDeviceKey(p));
        targets.push_back(InputManager::gameTargets(profile_,mappings.last().sixButton,input_.controllerType(p)));}
    const auto changed=BindingEditor::assignPad(input_,profile_,player_,target_,captureDevice_,keys,targets,mappings,pending_,!sequence_.isEmpty());
    for(int p:changed){auto m=editableMapping(p);m.pad=mappings[p].pad;m.padSecondary=mappings[p].padSecondary;input_.setMapping(profile_,p,m);}
    pending_={};refreshOptions();
    if(!sequence_.isEmpty()){sequence_.removeFirst();if(!sequence_.isEmpty()){target_=sequence_.first();startCapture();return;}}
    menu_.navigate(MenuNavigation::Back);
}
