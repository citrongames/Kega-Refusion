#include "ui/MenuControlsPage.h"
#include "ui/BindingTable.h"
#include "ui/ControlsPage.h"
#include "ui/ControllerDiagram.h"
#include "ui/InputDisplayPainter.h"
#include <QTabBar>
#include <QLabel>
#include <QComboBox>
#include "ui/GamepadControls.h"
#include "ui/GamepadMenu.h"
#include "ui/GamepadLibrary.h"
#include <QApplication>
#include <QTemporaryDir>
#include <QSettings>
#include <QTableWidget>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMenu>
#include <QEventLoop>
#include <QTimer>
#include <SDL.h>
#include <cstdio>
#include <stdexcept>
static void check(bool ok,const char* text){if(!ok)throw std::runtime_error(text);}
static void key(QWidget& widget,int code,Qt::KeyboardModifiers mods=Qt::NoModifier){
    QKeyEvent press(QEvent::KeyPress,code,mods),release(QEvent::KeyRelease,code,mods);
    QApplication::sendEvent(&widget,&press);QApplication::sendEvent(&widget,&release);
}
static void click(QTableWidget* table,int row,int column,QEvent::Type type,Qt::MouseButton button=Qt::LeftButton){
    table->scrollToItem(table->item(row,column));
    const QPoint p=table->visualItemRect(table->item(row,column)).center();
    QMouseEvent event(type,p,table->viewport()->mapToGlobal(p),button,button,Qt::NoModifier);QApplication::sendEvent(table->viewport(),&event);
}
static void checkTrainerDiagram(const QString& preview) {
    ControllerDiagram diagram;
    diagram.setControllerType(ControllerType::HeartBeat);
    diagram.setTargets(InputManager::gameTargets(ConsoleProfile::MegaDrive, false, ControllerType::HeartBeat));
    int hit = -1;
    QObject::connect(&diagram, &ControllerDiagram::targetDoubleClicked, [&](int id) { hit = id; });
    const struct { int bit; QPointF center; } buttons[] = {
        {4,{350,377}}, {5,{350,589}}, {6,{247,483}}, {7,{454,483}}, {3,{349,704}},
        {10,{714,464}}, {9,{1060,464}}, {8,{714,643}}, {11,{1060,643}},
        {1,{1326,589}}, {0,{1503,457}}, {-1,{887,460}}, {-1,{887,644}}
    };
    for (auto size : {QSize(320,270), QSize(730,362)}) {
        diagram.resize(size);
        const QRectF area = QRectF(diagram.rect()).adjusted(8,34,-8,-28);
        const auto scale = qMin(area.width()/1774,area.height()/887);
        for (const auto& button : buttons) {
            hit = -1;
            const auto pt = area.center() + (button.center - QPointF(887,443.5))*scale;
            QMouseEvent click(QEvent::MouseButtonDblClick,pt,diagram.mapToGlobal(pt),
                              Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(&diagram, &click);
            check(hit == button.bit, "wrong HeartBeat control on double-click");
        }
    }
    if (!preview.isEmpty()) {
        diagram.setPressedMask(0xfff);
        diagram.grab().save(preview+"/heartbeat-settings.png");
        QImage osd(730,220,QImage::Format_ARGB32_Premultiplied);
        osd.fill(QColor(48,48,48));
        QPainter painter(&osd);
        InputDisplayState state;
        auto& trainer = state.players[0];
        trainer.device = InputDisplayDevice::HeartBeat;
        trainer.x = 60;
        painter.translate(10,10);
        InputDisplayPainter::paintRow(painter,state,2);
        trainer.x = 128;
        trainer.y = 107;
        trainer.buttons = (1u<<9)|(1u<<8)|(1u<<1)|(1u<<7);
        painter.translate(0,83);
        InputDisplayPainter::paintRow(painter,state,2);
        painter.translate(152,-83);
        InputDisplayPainter::paintRow(painter,state,6.6);
        painter.end();
        osd.save(preview+"/heartbeat-osd.png");
    }
}
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);
try{
    checkTrainerDiagram(argc==2 ? QString::fromLocal8Bit(argv[1]) : QString());
    QTemporaryDir tmp;InputManager input(tmp.filePath("input.ini"));
    const int device=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_UNKNOWN,2,12,1);check(device>=0,"virtual controller");
    auto* pad=SDL_JoystickOpen(device);input.poll();QString id;for(const auto& d:input.devices())if(d.instanceId==SDL_JoystickInstanceID(pad))id=d.key;
    check(!id.isEmpty(),"virtual device not listed");
    input.setHeartBeat(true);
    {
        ControlsPage page(input);
        page.resize(880,620);
        page.show();
        QApplication::processEvents();
        const auto* type = page.findChild<QComboBox*>("deviceTypeBox");
        const auto* table = page.findChild<QTableWidget*>("gameMappingTable");
        check(type && type->currentData().toInt()==int(ControllerType::HeartBeat) &&
              table && table->rowCount()==11, "auto trainer missing in controller settings");
        if (argc==2) page.grab().save(QString::fromLocal8Bit(argv[1])+"/heartbeat-controls.png");
    }
    input.setHeartBeat(false);
    auto player=input.mapping(ConsoleProfile::MegaDrive,0);player.deviceKey=id;input.setMapping(ConsoleProfile::MegaDrive,0,player);
    {
        MenuControlsPage dialog(input);dialog.resize(700,470);dialog.show();QApplication::processEvents();
        auto* devices=dialog.findChild<QComboBox*>("menuControlDevice");check(devices&&devices->findData(id)>=0,"fixture pad missing");
        check(devices->currentData()==QStringLiteral("auto"),"automatic gamepad must be selected by default");
        check(devices->currentText().contains(input.devices().first().name),"automatic gamepad label omits resolved device");
        // Refreshing the list must preserve Auto, not turn it into an explicit device.
        input.devicesChanged();check(devices->currentData()==QStringLiteral("auto"),"device refresh lost Auto selection");
        devices->setCurrentIndex(devices->findData(id));
        input.devicesChanged();check(devices->currentData()==id,"device refresh lost explicit selection");
        if(argc==2)dialog.grab().save(QString::fromLocal8Bit(argv[1])+"/menu-controls-desktop.png");
        auto* table=dialog.findChild<QTableWidget*>("menuControlBindings");check(table,"desktop binding table missing");
        click(table,1,1,QEvent::MouseButtonPress);key(*table,Qt::Key_K);
        check(table->item(1,1)->text().contains("Up"),"single click began capture");
        click(table,1,1,QEvent::MouseButtonDblClick);key(*table,Qt::Key_K,Qt::ControlModifier);
        check(table->item(1,1)->text().contains("Ctrl+K"),"keyboard chord not captured");
        dialog.hide();
    }
    check(input.menuMapping().keyboardBinding(4,0)==Qt::Key_Up,"cancel saved draft");
    {
        MenuControlsPage dialog(input);dialog.resize(700,470);dialog.show();QApplication::processEvents();
        auto* devices=dialog.findChild<QComboBox*>("menuControlDevice");check(devices&&devices->findData(id)>=0,"fixture pad missing");devices->setCurrentIndex(devices->findData(id));auto* table=dialog.findChild<QTableWidget*>();
        click(table,1,2,QEvent::MouseButtonDblClick);key(*table,Qt::Key_Z);check(input.capturing(),"keyboard completed pad capture");
        SDL_JoystickSetVirtualButton(pad,6,1);input.poll();SDL_JoystickSetVirtualButton(pad,6,0);input.poll();
        check(!input.capturing(),"pad capture did not complete");
        click(table,5,1,QEvent::MouseButtonDblClick);key(*table,Qt::Key_K,Qt::ControlModifier);
        click(table,5,1,QEvent::MouseButtonPress,Qt::MiddleButton);
        check(table->item(5,1)->text()==QString::fromUtf8("—"),"middle click did not clear both slots");
        click(table,6,1,QEvent::MouseButtonDblClick);key(*table,Qt::Key_Escape);
        check(!dialog.capturing()&&table->item(6,1)->text().contains("Esc"),"navigation must allow Escape");
        dialog.apply();
    }
    check(input.menuMapping(id).padBinding(4,0)==PadBinding{PadBinding::Automatic,0,0}&&input.menuMapping(id).padBinding(4,1)==PadBinding{PadBinding::Button,6,0},"pad draft not applied as alternative");
    check(!input.menuMapping().keyboardBinding(0,0),"clear not saved");
    input.setMenuMapping(id,InputManager::defaultMenuMapping());
    {
        ControlsPage page(input);page.resize(800,650);page.show();QApplication::processEvents();
        auto* tabs=page.findChild<QTabBar*>("mappingTabs");check(tabs&&tabs->count()==4,"controls tab count");
        check(tabs->tabData(tabs->count()-2).toInt()==-1&&tabs->tabData(tabs->count()-1).toInt()==-2,"interface tab must follow Commands");
        check(!page.findChild<QPushButton*>("menuControlsButton"),"obsolete dialog button remains");
        tabs->setCurrentIndex(tabs->count()-1);auto* nav=page.findChild<MenuControlsPage*>();
        check(nav&&nav->isVisible()&&!nav->isWindow(),"interface editor is not embedded");
        check(nav->findChildren<QPushButton*>().isEmpty(),"interface tab has a separate action row");
        check(page.findChild<QPushButton*>("assignBinding")->isVisible(),"shared action row hidden in interface tab");
        auto* table=nav->findChild<QTableWidget*>("menuControlBindings");
        check(table->alternatingRowColors()&&table->selectionBehavior()==QAbstractItemView::SelectRows,"binding table style differs");
        check(dynamic_cast<BindingCellDelegate*>(table->itemDelegate()),"interface tab uses different capture renderer");
        auto* commandTable=page.findChild<QTableWidget*>("commandMappingTable");
        check(table->columnWidth(1)==commandTable->columnWidth(1)&&table->rowHeight(0)==commandTable->rowHeight(0),"binding dimensions differ from Commands");
        if(argc==2){page.grab().save(QString::fromLocal8Bit(argv[1])+"/interface-tab.png");
            tabs->setCurrentIndex(tabs->count()-2);QApplication::processEvents();page.grab().save(QString::fromLocal8Bit(argv[1])+"/commands-tab.png");
            tabs->setCurrentIndex(tabs->count()-1);}

        click(table,1,1,QEvent::MouseButtonDblClick);key(*table,Qt::Key_H);
        check(input.menuMapping().keyboardBinding(4,1)==0,"tab saved before Apply");
        const auto state=page.viewState();check(state.interfaceControls,"interface tab not remembered");
        tabs->setCurrentIndex(0);page.setViewState(state);check(nav->isVisible(),"interface tab restore");
        check(page.apply()&&input.menuMapping().keyboardBinding(4,1)==Qt::Key_H,"parent Apply did not save menu draft");
        click(table,1,1,QEvent::MouseButtonDblClick);check(nav->capturing(),"keyboard capture did not begin");
        tabs->setCurrentIndex(tabs->count()-2);check(!nav->capturing()&&!input.capturing(),"switching tab left capture running");
        for(auto* candidate:page.findChildren<QTableWidget*>())if(candidate!=table)
            for(int row=0;row<candidate->rowCount();++row){auto* cell=candidate->item(row,0);
                check(!cell||cell->data(Qt::UserRole).toInt()!=MenuCommand,"opening command duplicated in Commands");}
        tabs->setCurrentIndex(tabs->count()-1);
        check(!nav->findChild<QLabel*>("menuCommandLink"),"obsolete shortcut link remains");
        auto* devices=nav->findChild<QComboBox*>("menuControlDevice");devices->setCurrentIndex(devices->findData(id));
        auto assignKey=[&](int row,int code){click(table,row,1,QEvent::MouseButtonDblClick);key(*table,code);};
        // Opening is the original command, including cross-profile game/hotkey conflict removal.
        assignKey(0,Qt::Key_H);
        check(!table->item(1,1)->text().contains("H"),"opening did not remove navigation key conflict");
        assignKey(0,Qt::Key_H);
        check(!table->item(0,1)->text().contains(" / "),"same opening key created duplicate");
        assignKey(0,Qt::Key_J);assignKey(0,Qt::Key_K);
        check(table->item(0,1)->text()=="J / K","third opening key must evict oldest");
        assignKey(1,Qt::Key_J);
        check(table->item(0,1)->text()=="K","navigation did not remove opening key conflict");
        const int pauseKey=input.commandKey(PauseCommand);
        check(pauseKey!=0,"fixture pause key");assignKey(0,pauseKey);
        check(page.apply(),"opening command keyboard apply failed");
        check(input.commandKey(MenuCommand)==Qt::Key_K&&input.commandKey(MenuCommand,1)==pauseKey,"opening is not existing MenuCommand");
        check(!input.commandKey(PauseCommand),"opening did not remove command key conflict");
        const int gameKey=input.mapping(ConsoleProfile::MegaDrive,0).keyboardBinding(0,0);
        check(gameKey!=0,"fixture game key");assignKey(0,gameKey);check(page.apply(),"game conflict apply");
        check(!input.mapping(ConsoleProfile::MegaDrive,0).keyboardBinding(0,0),"opening did not remove game key conflict");
        auto assignPad=[&](int row,int button){click(table,row,2,QEvent::MouseButtonDblClick);
            check(input.capturing(),"opening pad capture did not begin");
            SDL_JoystickSetVirtualButton(pad,button,1);input.poll();
            SDL_JoystickSetVirtualButton(pad,button,0);input.poll();};
        assignPad(0,0);assignPad(0,0);
        check(!table->item(0,2)->text().contains(" / "),"same opening pad created duplicate");
        check(table->item(5,2)->text()==QString::fromUtf8("—"),"opening did not remove Auto navigation conflict");
        check(page.apply(),"opening pad apply failed");
        check(input.mapping(ConsoleProfile::MegaDrive,0).padBinding(MenuCommand,0)==PadBinding{PadBinding::Button,0,0},"opening pad not stored in command profile");
        check(input.mapping(ConsoleProfile::MegaDrive,0).padBinding(0,0).kind==PadBinding::None,"opening did not remove Auto game conflict");
        assignPad(5,0);
        check(table->item(0,2)->text()==QString::fromUtf8("—"),"navigation did not remove opening pad conflict");
        check(page.apply(),"reverse pad conflict apply failed");
        check(!input.menuMapping(id).pad.contains(MenuCommand),"opening command leaked into navigation store");
        // Assign All replaces alternatives, rather than appending to them.
        table->setCurrentCell(0,1);
        page.findChild<QPushButton*>("assignSequence")->click();
        check(nav->capturing(),"Assign All did not start at opening row");key(*table,Qt::Key_L);nav->cancelCapture();
        check(page.apply()&&input.commandKey(MenuCommand)==Qt::Key_L&&!input.commandKey(MenuCommand,1),"Assign All retained opening alternatives");
        page.hide();
    }
    input.setMenuMapping(id,InputManager::defaultMenuMapping());
    GamepadMenu menu;menu.setInputManager(&input);GamepadControls controls(input,menu);menu.resize(1280,720);menu.show();
    QObject::connect(&menu,&GamepadMenu::activated,[](QAction* action){action->trigger();});
    menu.openPage(menu.findChild<QMenu*>("gamepadControls"));menu.findChild<QAction*>("gamepadNavigationControlsAction")->trigger();
    check(menu.activePage()==menu.findChild<QMenu*>("gamepadNavigationControls"),"couch navigation controls missing");
    menu.openPage(menu.findChild<QMenu*>("gamepadControlSources"));
    check(menu.activePage()->actions().size()==2,"UI binding source includes mouse");menu.activePage()->actions()[1]->trigger();
    menu.openPage(menu.findChild<QMenu*>("gamepadControlButtons"));
    check(menu.activePage()->actions().size()==9,"UI action list count");
    if(argc==2){QEventLoop settle;QTimer::singleShot(350,&settle,&QEventLoop::quit);settle.exec();menu.grab().save(QString::fromLocal8Bit(argv[1])+"/menu-controls-couch.png");}
    menu.activePage()->actions()[1]->trigger();
    menu.activePage()->actions().first()->trigger();
    QKeyEvent down(QEvent::KeyPress,Qt::Key_J,Qt::ControlModifier),up(QEvent::KeyRelease,Qt::Key_J,Qt::ControlModifier);
    menu.handleKey(&down);menu.handleKey(&up);menu.findChild<QAction*>("gamepadBindingAccept")->trigger();
    check(input.menuMapping().keyboardBinding(4,1)==(int(Qt::ControlModifier)|Qt::Key_J),"couch keyboard mapping not applied");
    auto m=input.menuMapping(id);input.assignMenuKey(m,0,Qt::Key_K,true);input.setMenuMapping(id,m);menu.useKeyboard();
    check(menu.confirmLabel()=="K","keyboard hint not refreshed");
    QKeyEvent custom(QEvent::KeyPress,Qt::Key_K,Qt::NoModifier);check(menu.keyNavigation(custom)==int(MenuNavigation::Confirm),"couch dispatch ignores custom key");
    menu.hide();SDL_JoystickClose(pad);SDL_JoystickDetachVirtual(device);
    std::puts("menu controls UI passed: drafts, source isolation, mouse gestures, couch editor, hints");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"menu controls UI failed: %s\n",e.what());return 1;}}
