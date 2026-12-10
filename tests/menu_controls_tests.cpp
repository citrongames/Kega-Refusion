#include "ui/MenuControlsDialog.h"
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
    const QPoint p=table->visualItemRect(table->item(row,column)).center();
    QMouseEvent event(type,p,table->viewport()->mapToGlobal(p),button,button,Qt::NoModifier);QApplication::sendEvent(table->viewport(),&event);
}
int main(int argc,char** argv){QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);
try{
    QTemporaryDir tmp;InputManager input(tmp.filePath("input.ini"));
    const int device=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_UNKNOWN,2,12,1);check(device>=0,"virtual controller");
    auto* pad=SDL_JoystickOpen(device);input.poll();QString id;for(const auto& d:input.devices())if(d.instanceId==SDL_JoystickInstanceID(pad))id=d.key;
    check(!id.isEmpty(),"virtual device not listed");
    {
        MenuControlsDialog dialog(input);dialog.show();QApplication::processEvents();
        if(argc==2)dialog.grab().save(QString::fromLocal8Bit(argv[1])+"/menu-controls-desktop.png");
        auto* table=dialog.findChild<QTableWidget*>("menuControlBindings");check(table,"desktop binding table missing");
        click(table,0,1,QEvent::MouseButtonPress);key(*table,Qt::Key_K);
        check(table->item(0,1)->text().contains("Up"),"single click began capture");
        click(table,0,1,QEvent::MouseButtonDblClick);key(*table,Qt::Key_K,Qt::ControlModifier);
        check(table->item(0,1)->text().contains("Ctrl+K"),"keyboard chord not captured");
        dialog.reject();
    }
    check(input.menuMapping().keyboardBinding(4,0)==Qt::Key_Up,"cancel saved draft");
    {
        MenuControlsDialog dialog(input);dialog.show();QApplication::processEvents();auto* table=dialog.findChild<QTableWidget*>();
        click(table,0,2,QEvent::MouseButtonDblClick);key(*table,Qt::Key_Z);check(input.capturing(),"keyboard completed pad capture");
        SDL_JoystickSetVirtualButton(pad,6,1);input.poll();SDL_JoystickSetVirtualButton(pad,6,0);input.poll();
        check(!input.capturing(),"pad capture did not complete");
        click(table,4,1,QEvent::MouseButtonDblClick);key(*table,Qt::Key_K,Qt::ControlModifier);
        click(table,4,1,QEvent::MouseButtonPress,Qt::MiddleButton);
        check(table->item(4,1)->text()==QString::fromUtf8("—"),"middle click did not clear both slots");
        dialog.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    }
    check(input.menuMapping(id).padBinding(4,0)==PadBinding{PadBinding::Automatic,0,0}&&input.menuMapping(id).padBinding(4,1)==PadBinding{PadBinding::Button,6,0},"pad draft not applied as alternative");
    check(!input.menuMapping().keyboardBinding(0,0),"clear not saved");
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
