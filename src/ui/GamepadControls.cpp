#include "GamepadControls.h"
#include "GamepadMenu.h"
#include "input/BindingEditor.h"
#include "input/ControllerChoices.h"
#include "i18n/Localization.h"
#include <QMenu>
#include <QAction>
#include <QApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <algorithm>
namespace { QString loc(const char* text){return Localization::text(QString::fromUtf8(text));} }
GamepadControls::GamepadControls(InputManager& input,GamepadMenu& menu,std::function<bool()> hardwareLocked):QObject(&menu),hardwareLocked_(std::move(hardwareLocked)),input_(input),menu_(menu){
    auto page=[&](const char* title,const char* name){auto* p=new QMenu(loc(title),&menu);p->setObjectName(name);return p;};
    root_=page("Управление","gamepadControls");playerMenu_=page("Игрок","gamepadControlPlayer");
    devices_=page("Геймпад","gamepadControlDevices");buttons_=page("Кнопки","gamepadControlButtons");
    commands_=page("Команды","gamepadControlCommands");options_=page("Назначение","gamepadControlBinding");
    capture_=page("Назначение","gamepadControlCapture");
    adapters_=page("Адаптер контроллеров","gamepadControlAdapters");
    types_=page("Устройство","gamepadControlTypes");sources_=page("Назначение","gamepadControlSources");
    mouseButtons_=page("Кнопка мыши","gamepadControlMouseButtons");
    menu_.keyInterceptor=[this](QKeyEvent* event){return captureKey(event);};
    menu_.installEventFilter(this);
    captureTimer_.setSingleShot(true);captureTimer_.setInterval(10000);
    connect(&captureTimer_,&QTimer::timeout,this,[this]{stopCapture();waiting_->setText(loc("Назначение отменено или время ожидания истекло."));accept_->setEnabled(false);retry_->setEnabled(true);});
    for(int player=0;player<int(MaxControllerPlayers);++player){
        auto* a=root_->addAction(QString());players_.push_back(a);a->setProperty("gamepadOpensPage",true);
        connect(a,&QAction::triggered,this,[this,player]{navigationEditing_=false;player_=player;menu_.openPage(playerMenu_);});
    }
    navigationPage_=page("Управление интерфейсом","gamepadNavigationControls");
    auto* navigation=root_->addAction(loc("Управление интерфейсом"));navigation->setProperty("gamepadOpensPage",true);navigation->setObjectName("gamepadNavigationControlsAction");
    connect(navigation,&QAction::triggered,this,[this]{navigationEditing_=true;
        if(sourceKind_==Source::Mouse)sourceKind_=Source::Pad;
        const auto devices=input_.devices();if(navigationDevice_.isEmpty()&&!devices.isEmpty())navigationDevice_=devices.first().key;
        menu_.openPage(navigationPage_);});
    navigationPage_->addMenu(devices_);navigationPage_->addMenu(sources_);navigationPage_->addMenu(buttons_);
    auto* defaults=navigationPage_->addAction(loc("По умолчанию"));connect(defaults,&QAction::triggered,this,[this]{
        auto m=input_.menuMapping(navigationDevice_);const auto defaults=InputManager::defaultMenuMapping();
        if(sourceKind_==Source::Keyboard){m.keyboard=defaults.keyboard;m.keyboardSecondary=defaults.keyboardSecondary;}
        else{m.pad=defaults.pad;m.padSecondary=defaults.padSecondary;}
        input_.setMenuMapping(navigationDevice_,m);refreshNavigation();});
    adapter_=root_->addMenu(adapters_);
#ifndef Q_OS_ANDROID
    background_=root_->addAction(loc("Геймпад работает в фоне"));background_->setCheckable(true);
    connect(background_,&QAction::triggered,&input_,&InputManager::setBackgroundGamepadEnabled);
    mouseCapture_=root_->addAction(loc("Захватывать мышь"));mouseCapture_->setCheckable(true);
    connect(mouseCapture_,&QAction::triggered,&input_,&InputManager::setMouseCaptureEnabled);
#endif
    device_=playerMenu_->addMenu(devices_);deadzone_=playerMenu_->addAction(QString());deadzone_->setProperty("gamepadAdjustable",true);
    connect(deadzone_,&QAction::triggered,this,[this]{auto m=editableMapping(player_);m.deadzonePercent=m.deadzonePercent>=60?5:m.deadzonePercent+5;input_.setMapping(profile_,player_,m);refreshPlayer();});
    connect(&menu_,&GamepadMenu::adjusted,this,&GamepadControls::adjust);
#ifdef Q_OS_ANDROID
    connect(&menu_,&GamepadMenu::touchValueChanged,this,[this](QAction* a,double value) {
        if(input_.profile()!=profile_ || (a!=deadzone_ && a!=sensitivity_))return;
        auto m=editableMapping(player_);
        if(a==deadzone_)m.deadzonePercent=qRound(value);
        else if(profile_==ConsoleProfile::Pico||m.aimSource==AimSource::Mouse)m.mouseSensitivity=qRound(value);
        else m.analogSensitivity=qRound(value);
        input_.setMapping(profile_,player_,m);
        refreshPlayer();
    });
#endif
    type_=playerMenu_->addMenu(types_);
    sixButton_=playerMenu_->addAction(loc("6 кнопок"));sixButton_->setCheckable(true);sixButton_->setObjectName("gamepadControlSixButton");
    connect(sixButton_,&QAction::triggered,this,[this](bool on){auto m=editableMapping(player_);m.sixButton=on;applyHardware(m);});
    secondGun_=playerMenu_->addAction(loc("Второй Justifier"));secondGun_->setCheckable(true);secondGun_->setObjectName("gamepadControlSecondGun");
    connect(secondGun_,&QAction::triggered,this,[this](bool on){if(locked())return;auto m=editableMapping(2);m.connected=on;m.controllerType=ControllerType::Justifier;
        // A newly enabled second gun cannot share the same physical mouse.
        if(on && m.aimSource==AimSource::Mouse)m.aimSource=AimSource::LeftStick;
        input_.setMapping(profile_,2,m);refreshRoot();refreshPlayer();});
    aim_=playerMenu_->addAction(QString());aim_->setObjectName("gamepadControlAim");aim_->setProperty("gamepadAdjustable",true);
    connect(aim_,&QAction::triggered,this,[this]{adjust(aim_,1);});
#ifdef Q_OS_ANDROID
    touchButtons_=playerMenu_->addMenu(loc("Кнопка при касании"));
    connect(&menu_,&GamepadMenu::pageOpened,this,[this](QMenu* page) {
        if (page!=touchButtons_) return;
        touchButtons_->clear();
        const auto type=profile_==ConsoleProfile::Pico ? ControllerType::Mouse : input_.controllerType(player_);
        const auto system=profile_==ConsoleProfile::Pico ? ConsoleProfile::MegaDrive : profile_;
        auto targets=InputManager::gameTargets(system,true,type);
        targets.append(-1);
        const int chosen=input_.touchTarget(profile_,player_,type);
        for (const int id:targets) {
            auto* action=touchButtons_->addAction(id<0?loc("Нет"):InputManager::targetName(system,id,type));
            action->setCheckable(true);
            action->setChecked(chosen==id);
            connect(action,&QAction::triggered,this,[this,type,id] {
                input_.setTouchTarget(profile_,player_,type,id);
                for (auto* item:touchButtons_->actions()) item->setChecked(item==sender());
                refreshPlayer();
            });
        }
    });
#endif
    crosshair_=playerMenu_->addAction(loc("Показывать прицел"));crosshair_->setCheckable(true);
    connect(crosshair_,&QAction::triggered,this,[this](bool on){auto m=editableMapping(player_);m.showCrosshair=on;input_.setMapping(profile_,player_,m);refreshPlayer();});
    sensitivity_=playerMenu_->addAction(QString());sensitivity_->setProperty("gamepadAdjustable",true);
    connect(sensitivity_,&QAction::triggered,this,[this]{adjust(sensitivity_,1);});
    source_=playerMenu_->addMenu(sources_);
    playerMenu_->addMenu(buttons_);playerMenu_->addMenu(commands_);
    auto* assign=options_->addAction(loc("Назначить"));assign->setProperty("gamepadOpensPage",true);connect(assign,&QAction::triggered,this,[this]{sequence_.clear();if(sourceKind_==Source::Mouse){menu_.openPage(mouseButtons_);return;}menu_.openPage(capture_);startCapture();});
    auto* clear=options_->addAction(loc("Очистить"));connect(clear,&QAction::triggered,this,&GamepadControls::clearBinding);
    waiting_=capture_->addAction(QString());waiting_->setEnabled(false);
#ifndef Q_OS_ANDROID
    menu_.setActionHint(waiting_,QStringLiteral("Esc — ")+loc("Отмена"));
#endif
    accept_=capture_->addAction(loc("Применить"));accept_->setObjectName("gamepadBindingAccept");connect(accept_,&QAction::triggered,this,&GamepadControls::applyCaptured);
    retry_=capture_->addAction(loc("Повторить"));connect(retry_,&QAction::triggered,this,&GamepadControls::startCapture);
    connect(&menu_,&GamepadMenu::pageOpened,this,[this](QMenu* page){
        if(page==navigationPage_)refreshNavigation();else if(page==root_){navigationEditing_=false;refreshRoot();}else if(page==playerMenu_)refreshPlayer();else if(page==devices_)populateDevices();
        else if(page==adapters_)populateAdapters();else if(page==types_)populateTypes();else if(page==sources_)populateSources();else if(page==mouseButtons_)populateMouseButtons();
        else if(page==buttons_||page==commands_)populateBindings(page,page==commands_);else if(page==options_)refreshOptions();
    });
    connect(&menu_,&GamepadMenu::pageClosed,this,[this](QMenu* page){if(page==capture_){stopCapture();sequence_.clear();}});
    connect(&input_,&InputManager::bindingCaptured,this,&GamepadControls::captured);
    connect(&input_,&InputManager::captureCancelled,this,[this]{if(!waitingForInput_)return;waitingForInput_=false;
        waiting_->setText(loc("Назначение отменено или время ожидания истекло."));accept_->setEnabled(false);retry_->setEnabled(true);});
    connect(&input_,&InputManager::devicesChanged,this,[this]{
        if(!menu_.isVisible())return;
        if(menu_.activePage()==devices_)populateDevices();else if(menu_.activePage()==navigationPage_)refreshNavigation();else if(menu_.activePage()==playerMenu_)refreshPlayer();
    });
    connect(&input_,&InputManager::configurationChanged,this,[this]{
        if(menu_.isVisible() && input_.profile()!=profile_){stopCapture();sequence_.clear();menu_.resetSelection();profile_=input_.profile();}
    });
    menu_.addEntry(root_->menuAction(),1);
}
PlayerMapping GamepadControls::editableMapping(int player) const {
    if(navigationEditing_)return input_.menuMapping(navigationDevice_);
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
    if(profile_==ConsoleProfile::MegaDrive&&input_.adapter()==ControllerAdapter::None&&input_.controllerType(1)==ControllerType::Justifier&&input_.isConnected(1)&&input_.isConnected(2))count=std::max(count,3);
    for(int p=0;p<players_.size();++p){players_[p]->setText(loc("Игрок %1").arg(p+1));players_[p]->setVisible(p<count);}
    for(const auto& choice:ControllerChoices::adapters(profile_,input_.jcart()))if(choice.second==int(input_.adapter()))adapter_->setText(loc("Адаптер контроллеров")+": "+choice.first);
    adapter_->setVisible(profile_==ConsoleProfile::MegaDrive||profile_==ConsoleProfile::MasterSystem);adapter_->setEnabled(!locked());
    menu_.setActionHint(adapter_,locked()?loc("Недоступно во время записи ввода или сетевого управления устройствами."):QString());
#ifndef Q_OS_ANDROID
    background_->setChecked(input_.backgroundGamepadEnabled());mouseCapture_->setChecked(input_.mouseCaptureEnabled());
#endif
}
QString GamepadControls::targetName(int target)const{return navigationEditing_?InputManager::menuTargetName(target):target>=16?BindingEditor::commandName(target):InputManager::targetName(profile_,target,input_.controllerType(player_));}
QString GamepadControls::bindingName(int target)const{
    const auto m=editableMapping(player_);const auto key=selectedDevice();QStringList names;
    if(sourceKind_==Source::Keyboard){for(int slot=0;slot<2;++slot){int k=target>=16?input_.commandKey(target,slot):m.keyboardBinding(target,slot);if(k)names.push_back(BindingEditor::keyName(target,k));}return names.isEmpty()?QStringLiteral("—"):names.join(QStringLiteral(" / "));}
    if(sourceKind_==Source::Mouse){for(int slot=0;slot<2;++slot){int b=m.mouseBinding(input_.controllerType(player_),target,slot);if(b)names.push_back(loc(b==Qt::LeftButton?"Левая кнопка":b==Qt::RightButton?"Правая кнопка":b==Qt::MiddleButton?"Средняя кнопка":b==Qt::BackButton?"Кнопка мыши 4":"Кнопка мыши 5"));}return names.isEmpty()?QStringLiteral("—"):names.join(QStringLiteral(" / "));}
    for(int slot=0;slot<2;++slot)if(m.padBinding(target,slot).kind!=PadBinding::None)names.push_back(input_.bindingName(navigationEditing_?ConsoleProfile::MegaDrive:profile_,key,target,m.padBinding(target,slot)));
    return names.isEmpty()?QStringLiteral("—"):names.join(QStringLiteral(" / "));
}
void GamepadControls::refreshPlayer(){
    devices_->setTitle(loc("Геймпад"));sources_->setTitle(loc("Назначение"));
    playerMenu_->setProperty("gamepadHeading",loc("Игрок %1").arg(player_+1));
    const auto m=input_.mapping(profile_,player_);QString name=m.deviceKey=="auto"?loc("Авто"):m.deviceKey=="none"?loc("Нет"):m.deviceKey;
    for(const auto& d:input_.devices())if(d.key==(m.deviceKey=="auto"?input_.assignedDeviceKey(player_):m.deviceKey)){name=m.deviceKey=="auto"?loc("Авто")+" ("+d.name+")":d.name;break;}
    device_->setText(loc("Геймпад")+QStringLiteral(": ")+name);
    deadzone_->setText(loc("Мёртвая зона")+QStringLiteral(": %1%").arg(m.deadzonePercent));
    const auto type=input_.controllerType(player_);const bool gun=isLightgun(type),analog=isAnalogController(type);
    type_->setVisible(profile_!=ConsoleProfile::Pico&&!chained());type_->setEnabled(!locked());
    QString typeName=loc("Геймпад");
    switch(type){case ControllerType::HeartBeat:typeName="HeartBeat Catalyst";break;case ControllerType::LightPhaser:typeName="Light Phaser";break;case ControllerType::Menacer:typeName="Menacer";break;case ControllerType::Justifier:typeName="Justifier";break;case ControllerType::Mouse:typeName="MD Mouse";break;case ControllerType::Paddle:typeName="SMS Paddle";break;case ControllerType::SportsPad:typeName="Sports Pad";break;default:break;}
    type_->setText(loc("Устройство")+": "+(m.connected?typeName:loc("Нет")));
    sixButton_->setVisible(m.connected&&profile_==ConsoleProfile::MegaDrive&&type==ControllerType::Pad);sixButton_->setChecked(m.sixButton);sixButton_->setEnabled(!locked());
    secondGun_->setVisible(profile_==ConsoleProfile::MegaDrive&&input_.adapter()==ControllerAdapter::None&&player_==1&&m.connected&&type==ControllerType::Justifier);
    secondGun_->setChecked(input_.isConnected(2));secondGun_->setEnabled(!locked());
    aim_->setVisible(m.connected&&(gun||analog));aim_->setText(loc(gun?"Прицеливание":"Движение")+": "+loc(m.aimSource==AimSource::Mouse?"Мышь":"Левый стик"));
#ifdef Q_OS_ANDROID
    const bool picoMouse=profile_==ConsoleProfile::Pico && player_==0;
    const bool hasTouch=picoMouse || (m.connected && (gun||analog) && m.aimSource==AimSource::Mouse);
    touchButtons_->menuAction()->setVisible(hasTouch);
    if(hasTouch) {
        const auto device=picoMouse ? ControllerType::Mouse : type;
        const int id=input_.touchTarget(profile_,player_,device);
        const auto system=picoMouse ? ConsoleProfile::MegaDrive : profile_;
        touchButtons_->setTitle(loc(picoMouse?"Касание мыши Pico":"Кнопка при касании")+": "+
            (id<0?loc("Нет"):InputManager::targetName(system,id,device)));
    }
#endif
    crosshair_->setVisible(m.connected&&gun);crosshair_->setChecked(m.showCrosshair);
    const bool mouseSpeed=profile_==ConsoleProfile::Pico||m.aimSource==AimSource::Mouse;
    menu_.setTouchRange(deadzone_,m.deadzonePercent,5,60,5,loc("Мёртвая зона"),QString::number(m.deadzonePercent)+"%");
    const int speed=mouseSpeed?m.mouseSensitivity:m.analogSensitivity;
    const auto speedName=loc(mouseSpeed?"Скорость мыши":"Скорость стика");
    menu_.setTouchRange(sensitivity_,speed,25,400,25,speedName,QString::number(speed)+"%");
    sensitivity_->setVisible(m.connected&&(isRelativeController(type)||profile_==ConsoleProfile::Pico));
    sensitivity_->setText(speedName+QStringLiteral(": %1%").arg(speed));
    if(sourceKind_==Source::Mouse&&!(gun||analog))sourceKind_=Source::Pad;
    source_->setText(loc("Назначение")+": "+loc(sourceKind_==Source::Keyboard?"Клавиатура":sourceKind_==Source::Mouse?"Мышь":"Геймпад"));
    commands_->menuAction()->setVisible(sourceKind_!=Source::Mouse);
    for(auto* a:{type_,sixButton_,secondGun_})menu_.setActionHint(a,locked()?loc("Недоступно во время записи ввода или сетевого управления устройствами."):QString());
}
void GamepadControls::setDevice(const QString& key){if(navigationEditing_){navigationDevice_=key;populateDevices();refreshNavigation();return;}auto m=editableMapping(player_);m.deviceKey=key;input_.setMapping(profile_,player_,m);populateDevices();refreshPlayer();}
void GamepadControls::populateDevices(){
    devices_->clear();const auto current=navigationEditing_?navigationDevice_:input_.mapping(profile_,player_).deviceKey;
    auto add=[&](const QString& name,const QString& key){auto* a=devices_->addAction(name);a->setCheckable(true);a->setChecked(current==key);connect(a,&QAction::triggered,this,[this,key]{setDevice(key);});};
    QString autoName=loc("Авто");for(const auto& d:input_.devices())if(d.key==input_.assignedDeviceKey(player_)){autoName+=" ("+d.name+")";break;}
    if(!navigationEditing_){add(autoName,"auto");add(loc("Нет"),"none");}for(const auto& d:input_.devices())add(d.name,d.key);
}
void GamepadControls::populateBindings(QMenu* page,bool commands){
    page->clear();const auto m=input_.mapping(profile_,player_);
    auto targets=navigationEditing_?InputManager::menuTargets():commands?BindingEditor::commands:InputManager::gameTargets(profile_,m.sixButton,input_.controllerType(player_));
#ifdef Q_OS_ANDROID
    if(commands&&!navigationEditing_)targets.removeAll(FullscreenCommand);
#endif
    auto* all=page->addAction(loc("Назначить всё"));all->setProperty("gamepadOpensPage",true);all->setVisible(sourceKind_!=Source::Mouse);connect(all,&QAction::triggered,this,[this,targets]{sequence_=targets;if(sequence_.isEmpty())return;target_=sequence_.first();menu_.openPage(capture_);startCapture();});
    for(int target:targets){auto* a=page->addAction(targetName(target)+QStringLiteral(": ")+bindingName(target));a->setProperty("bindingTarget",target);a->setProperty("gamepadOpensPage",true);
        connect(a,&QAction::triggered,this,[this,target]{target_=target;menu_.openPage(options_);});}
}
void GamepadControls::refreshOptions(){
    options_->setProperty("gamepadHeading",targetName(target_));
    menu_.setActionHint(options_->actions().first(),bindingName(target_));
    for(auto* page:{buttons_,commands_})for(auto* a:page->actions())if(a->property("bindingTarget").isValid()){
        const int t=a->property("bindingTarget").toInt();a->setText(targetName(t)+QStringLiteral(": ")+bindingName(t));
    }
}
void GamepadControls::clearBinding(){
    if(sourceKind_==Source::Keyboard){applyKey(0);refreshOptions();return;}
    auto m=editableMapping(player_);
    if(navigationEditing_){m.setPadBinding(target_,0,{});m.setPadBinding(target_,1,{});input_.setMenuMapping(navigationDevice_,m);refreshOptions();return;}
    if(sourceKind_==Source::Mouse){m.setMouseBinding(input_.controllerType(player_),target_,0,0);m.setMouseBinding(input_.controllerType(player_),target_,1,0);input_.setMapping(profile_,player_,m);refreshOptions();return;}m.setPadBinding(target_,0,{});m.setPadBinding(target_,1,{});input_.setMapping(profile_,player_,m);refreshOptions();}
void GamepadControls::stopCapture(){qApp->removeEventFilter(this);captureTimer_.stop();waitingForInput_=false;pending_={};pendingKey_=0;if(input_.capturing())input_.cancelCapture();}
void GamepadControls::startCapture(){
#ifndef Q_OS_ANDROID
    menu_.setActionHint(waiting_,navigationEditing_&&sourceKind_==Source::Keyboard?QString():QStringLiteral("Esc — ")+loc("Отмена"));
#endif
    stopCapture();qApp->installEventFilter(this);capture_->setProperty("gamepadHeading",targetName(target_));accept_->setEnabled(false);retry_->setEnabled(false);
    if(sourceKind_==Source::Keyboard){waiting_->setText(loc("Нажмите клавишу или сочетание, затем подтвердите назначение."));waitingForInput_=true;captureTimer_.start();return;}
    captureDevice_=selectedDevice();
    if(captureDevice_.isEmpty()){waiting_->setText(loc("Для назначения кнопки подключите геймпад."));retry_->setEnabled(true);return;}
    waiting_->setText(loc("Нажмите кнопку, затем подтвердите назначение."));waitingForInput_=true;input_.beginCapture(captureDevice_,player_);
}
void GamepadControls::captured(const PadBinding& binding){
    if(sourceKind_!=Source::Pad||!waitingForInput_||menu_.activePage()!=capture_)return;
    if(navigationEditing_){pendingNavigation_=input_.menuMapping(captureDevice_);input_.assignMenuPad(pendingNavigation_,captureDevice_,target_,binding,!sequence_.isEmpty());}
    waitingForInput_=false;pending_=binding;waiting_->setText(InputManager::bindingName(binding));accept_->setEnabled(true);retry_->setEnabled(true);
    // The captured button must be released before it can confirm or leave this page.
    input_.setMenuNavigation(false);input_.setMenuNavigation(true,menu_.window()->isActiveWindow());
    if(menu_.selectedAction()==waiting_)menu_.navigate(MenuNavigation::Down);
}
void GamepadControls::applyCaptured(){
    if(sourceKind_==Source::Keyboard){
        if(!pendingKey_ || !heldKeys_.isEmpty() || input_.profile()!=profile_)return;
        applyKey(pendingKey_);pendingKey_=0;refreshOptions();
        if(!sequence_.isEmpty()){sequence_.removeFirst();if(!sequence_.isEmpty()){target_=sequence_.first();startCapture();return;}}
        menu_.navigate(MenuNavigation::Back);return;
    }
    if(pending_.kind==PadBinding::None)return;
    if(navigationEditing_){
        bool available=false;for(const auto& device:input_.devices())available|=device.key==captureDevice_;
        if(!available){pending_={};accept_->setEnabled(false);waiting_->setText(loc("Геймпад недоступен. Повторите назначение."));return;}
        input_.setMenuMapping(captureDevice_,pendingNavigation_);pending_={};refreshOptions();
        if(!sequence_.isEmpty()){sequence_.removeFirst();if(!sequence_.isEmpty()){target_=sequence_.first();startCapture();return;}}
        menu_.navigate(MenuNavigation::Back);return;
    }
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

bool GamepadControls::locked() const { return input_.profile()!=profile_ || (hardwareLocked_ && hardwareLocked_()); }
bool GamepadControls::jcartPlayer() const {return input_.jcart()&&player_>=int(input_.jcartPlayerBase())&&player_<int(input_.jcartPlayerBase()+2);}
bool GamepadControls::chained() const {return profile_==ConsoleProfile::MegaDrive&&input_.adapter()==ControllerAdapter::None&&player_==2&&!jcartPlayer();}
bool GamepadControls::applyHardware(PlayerMapping m){
    if(locked()){refreshPlayer();return false;}
    if(m.connected && m.aimSource==AimSource::Mouse && (isLightgun(m.controllerType)||isAnalogController(m.controllerType)) && input_.adapter()==ControllerAdapter::None && !jcartPlayer()){
        for(int p=0;p<int(MaxControllerPlayers);++p)if(p!=player_&&input_.isConnected(p)){
            auto other=input_.mapping(profile_,p);auto type=input_.controllerType(p);
            if(other.aimSource==AimSource::Mouse&&(isLightgun(type)||isAnalogController(type)))m.aimSource=AimSource::LeftStick;
        }
    }
    input_.setMapping(profile_,player_,m);refreshRoot();refreshPlayer();return true;
}
void GamepadControls::populateAdapters(){
    adapters_->clear();for(const auto& c:ControllerChoices::adapters(profile_,input_.jcart())){
        auto* a=adapters_->addAction(c.first);a->setData(c.second);a->setCheckable(true);a->setChecked(int(input_.adapter())==c.second);a->setEnabled(!locked());
        connect(a,&QAction::triggered,this,[this,value=c.second]{if(locked())return;input_.setAdapter(profile_,ControllerAdapter(value));refreshRoot();populateAdapters();});
    }
}
void GamepadControls::populateTypes(){
    types_->clear();const auto m=input_.mapping(profile_,player_);
    for(const auto& c:ControllerChoices::devices(profile_,player_,input_.adapter(),jcartPlayer())){
        auto* a=types_->addAction(c.first);a->setData(c.second);a->setCheckable(true);a->setChecked(c.second==(m.connected?int(input_.controllerType(player_)):-1));a->setEnabled(!locked()&&!chained());
        connect(a,&QAction::triggered,this,[this,value=c.second]{auto next=editableMapping(player_);next.connected=value>=0;
            if(value>=0&&input_.adapter()==ControllerAdapter::None&&!jcartPlayer())next.controllerType=ControllerType(value);
            if(applyHardware(next))populateTypes();});
    }
}
void GamepadControls::populateSources(){
    sources_->clear();const auto type=input_.controllerType(player_);
    for(auto source:{Source::Pad,Source::Keyboard,Source::Mouse}){
        if(source==Source::Mouse&&(navigationEditing_||(!isLightgun(type)&&!isAnalogController(type))))continue;
        auto* a=sources_->addAction(loc(source==Source::Pad?"Геймпад":source==Source::Keyboard?"Клавиатура":"Мышь"));
        a->setData(int(source));a->setCheckable(true);a->setChecked(sourceKind_==source);
        connect(a,&QAction::triggered,this,[this,source]{sourceKind_=source;if(navigationEditing_)refreshNavigation();else refreshPlayer();menu_.navigate(MenuNavigation::Back);});
    }
}
void GamepadControls::adjust(QAction* action,int direction){
    if(input_.profile()!=profile_)return;
    auto m=editableMapping(player_);
    if(action==deadzone_)m.deadzonePercent=std::clamp(m.deadzonePercent+direction*5,5,60);
    else if(action==sensitivity_){auto& v=(profile_==ConsoleProfile::Pico||m.aimSource==AimSource::Mouse)?m.mouseSensitivity:m.analogSensitivity;v=std::clamp(v+direction*25,25,400);}
    else if(action==aim_){
        m.aimSource=m.aimSource==AimSource::Mouse?AimSource::LeftStick:AimSource::Mouse;
        if(m.aimSource==AimSource::Mouse){
            for(int p=0;p<int(MaxControllerPlayers);++p)if(p!=player_&&input_.isConnected(p)){
                auto other=editableMapping(p);auto type=input_.controllerType(p);
                if(other.aimSource==AimSource::Mouse&&(isLightgun(type)||isAnalogController(type))){
                    menu_.setActionHint(aim_,loc("Одна мышь управляет одним устройством. Для другого выберите левый стик."));return;
                }
            }
        }
        menu_.setActionHint(aim_,{});
    }else return;
    input_.setMapping(profile_,player_,m);refreshPlayer();
}
void GamepadControls::populateMouseButtons(){
    mouseButtons_->clear();mouseButtons_->setProperty("gamepadHeading",targetName(target_));
    const int buttons[]={Qt::LeftButton,Qt::RightButton,Qt::MiddleButton,Qt::BackButton,Qt::ForwardButton};
    const char* names[]={"Левая кнопка","Правая кнопка","Средняя кнопка","Кнопка мыши 4","Кнопка мыши 5"};
    for(int i=0;i<5;++i){auto* a=mouseButtons_->addAction(loc(names[i]));connect(a,&QAction::triggered,this,[this,button=buttons[i]]{
        if(input_.profile()!=profile_)return;
        auto m=editableMapping(player_);const auto type=input_.controllerType(player_);
        for(int t:InputManager::gameTargets(profile_,m.sixButton,type))if(t!=target_){
            int first=m.mouseBinding(type,t,0),second=m.mouseBinding(type,t,1);if(first==button)first=0;if(second==button)second=0;if(!first){first=second;second=0;}
            m.setMouseBinding(type,t,0,first);m.setMouseBinding(type,t,1,second);
        }
        const auto v=BindingEditor::updatedKeys(m.mouseBinding(type,target_,0),m.mouseBinding(type,target_,1),button,false);
        m.setMouseBinding(type,target_,0,v[0]);m.setMouseBinding(type,target_,1,v[1]);input_.setMapping(profile_,player_,m);refreshOptions();menu_.navigate(MenuNavigation::Back);
    });}
}
void GamepadControls::applyKey(int key){
    if(navigationEditing_){auto m=input_.menuMapping(navigationDevice_);input_.assignMenuKey(m,target_,key,!sequence_.isEmpty());input_.setMenuMapping(navigationDevice_,m);return;}
    QMap<int,QVector<int>> commands;
    for(int c:BindingEditor::commands)commands[c]={input_.commandKey(c,0),input_.commandKey(c,1)};
    const auto current=editableMapping(player_);
    const auto selected=target_>=16?commands[target_]:QVector<int>{current.keyboardBinding(target_,0),current.keyboardBinding(target_,1)};
    if(key && sequence_.isEmpty() && selected.contains(key))return;
    // Commands are global; a new command removes that exact key from every profile.
    // Game keys remove conflicts only from active players of this profile.
    if(key)for(int profile=0;profile<5;++profile){
        if(target_<16&&profile!=int(profile_))continue;
        for(int player=0;player<int(MaxControllerPlayers);++player){
            if(target_<16&&player!=player_&&!input_.isConnected(player))continue;
            auto m=input_.ordinaryMapping(ConsoleProfile(profile),player);
            m.connected=input_.mapping(ConsoleProfile(profile),player).connected;
            QSet<int> targets;for(auto it=m.keyboard.cbegin();it!=m.keyboard.cend();++it)targets.insert(it.key());for(auto it=m.keyboardSecondary.cbegin();it!=m.keyboardSecondary.cend();++it)targets.insert(it.key());
            bool changed=false;for(int t:targets){if(profile==int(profile_)&&player==player_&&t==target_)continue;changed=BindingEditor::removeKey(m,t,key)||changed;}
            if(changed)input_.setMapping(ConsoleProfile(profile),player,m);
        }
    }
    if(key)for(int c:BindingEditor::commands)if(c!=target_){auto& v=commands[c];v.removeAll(key);v.removeAll(0);while(v.size()<2)v.append(0);}
    const auto keys=BindingEditor::updatedKeys(selected[0],selected[1],key,!sequence_.isEmpty());
    if(target_>=16)commands[target_]=keys;
    else {auto m=editableMapping(player_);m.setKeyboardBinding(target_,0,keys[0]);m.setKeyboardBinding(target_,1,keys[1]);input_.setMapping(profile_,player_,m);}
    input_.setCommandKeyBindings(commands);
}
void GamepadControls::updateCaptureReady(){
    if(pendingKey_ && heldKeys_.isEmpty()){accept_->setEnabled(true);retry_->setEnabled(true);if(menu_.selectedAction()==waiting_)menu_.navigate(MenuNavigation::Down);}
}
bool GamepadControls::captureKey(QKeyEvent* event){
    if(!menu_.isVisible())return false;
    const bool page=menu_.activePage()==capture_;
    const int key=InputManager::keyboardKey(*event);
    if(event->type()==QEvent::KeyRelease && heldKeys_.contains(key)){
        if(!event->isAutoRepeat())heldKeys_.remove(key);
        if(page)updateCaptureReady();
        return true;
    }
    if(page && pendingKey_ && !heldKeys_.isEmpty()){event->accept();return true;}
    if(!page || !waitingForInput_)return false;
    if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
    if(event->type()!=QEvent::KeyPress)return true;
    if(event->isAutoRepeat()||heldKeys_.contains(key))return true;
    heldKeys_.insert(key);
    if(key==Qt::Key_Escape&&(!navigationEditing_||sourceKind_!=Source::Keyboard)){menu_.navigate(MenuNavigation::Back);return true;}
    // A selected pad cell never accepts a keyboard binding or keyboard navigation.
    if(sourceKind_!=Source::Keyboard)return true;
    if(key==Qt::Key_Control||key==Qt::Key_Shift||key==Qt::Key_Alt||key==Qt::Key_AltGr||key==Qt::Key_Meta||key==Qt::Key_unknown)return true;
    const auto modifiers=event->modifiers()&~Qt::KeypadModifier;
    const int chord=navigationEditing_||target_>=16?InputManager::keyboardChord(*event):key;
    if(!navigationEditing_&&target_<16&&modifiers!=Qt::NoModifier){waiting_->setText(loc("Для кнопки игры назначьте одну клавишу без Ctrl, Alt или Shift."));return true;}
    if(!navigationEditing_&&InputManager::reservedKeyboardKey(chord)){waiting_->setText(loc("Эта клавиша или сочетание зарезервированы."));return true;}
    pendingKey_=chord;waitingForInput_=false;captureTimer_.stop();waiting_->setText(QKeySequence(chord).toString(QKeySequence::NativeText));
    menu_.cancelPress();updateCaptureReady();return true;
}
GamepadControls::~GamepadControls(){menu_.keyInterceptor={};stopCapture();}
bool GamepadControls::eventFilter(QObject* object,QEvent* event){
    if(object==&menu_&&event->type()==QEvent::Hide)heldKeys_.clear();
    if(event->type()==QEvent::ApplicationDeactivate){heldKeys_.clear();if(waitingForInput_||pendingKey_||pending_.kind!=PadBinding::None){stopCapture();sequence_.clear();accept_->setEnabled(false);retry_->setEnabled(true);waiting_->setText(loc("Назначение отменено."));}}
    return false;
}

QString GamepadControls::selectedDevice()const{return navigationEditing_?navigationDevice_:input_.assignedDeviceKey(player_);}
void GamepadControls::refreshNavigation(){
    QString name=loc("Нет");for(const auto& d:input_.devices())if(d.key==navigationDevice_)name=d.name;
    devices_->setTitle(loc("Геймпад")+QStringLiteral(": ")+name);
    sources_->setTitle(loc("Назначение")+QStringLiteral(": ")+loc(sourceKind_==Source::Keyboard?"Клавиатура":"Геймпад"));
}
