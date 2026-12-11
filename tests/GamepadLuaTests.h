#pragma once
#include "ui/GamepadScripts.h"
#include "ui/LuaScriptsDialog.h"
#include "ui/ScriptPanelManager.h"
#include <QLineEdit>
#include <QCheckBox>

static void testGamepadLua(const QString& dataPath) {
    QWidget host;host.resize(1280,800);host.show();
    GamepadMenu menu(&host);menu.resize(host.size());menu.show();
    QObject::connect(&menu,&GamepadMenu::activated,&host,[](QAction* action){action->trigger();});
    QSettings settings(QDir(dataPath).filePath("couch-lua.ini"),QSettings::IniFormat);menu.configureLibrary(settings,dataPath);
    LuaScriptsDialog scripts(&host);scripts.setScriptsDirectoryProvider([&]{return dataPath;});
    ScriptPanelManager panels(&host);panels.setGamepadMode(true);
    GamepadScripts adapter(menu,scripts,panels);
    auto settle=[] {QApplication::processEvents();QApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QApplication::processEvents();};
    auto wait=[&](auto predicate){QElapsedTimer clock;clock.start();while(!predicate()&&clock.elapsed()<5000){settle();QThread::msleep(2);}require(predicate(),"couch Lua async operation timed out");};
    QList<ScriptCommand> commands;QList<ScriptUiEvent> events;bool reject=false;
    QObject::connect(&scripts,&LuaScriptsDialog::commandRequested,&host,[&](const ScriptCommand& c){commands.append(c);});
    QObject::connect(&panels,&ScriptPanelManager::eventRequested,&host,[&](const ScriptUiEvent& e){events.append(e);if(reject)panels.rejectEvent(e);});
    const QString file=QDir(dataPath).filePath("couch.lua");QFile source(file);require(source.open(QIODevice::WriteOnly),"script fixture");source.write("print('couch')");source.close();
    adapter.open();auto* root=child<QMenu>(menu,"gamepadScripts");
    child<QAction>(menu,"gamepadScriptOpen")->trigger();require(menu.filePicker()->isVisible(),"Lua picker absent");
    emit menu.filePicker()->fileSelected(file);
    wait([&]{return scripts.scriptViews().size()==1&&scripts.scriptViews().first().canRemove;});settle();
    auto* detail=child<QMenu>(menu,"gamepadScript");menu.openPage(detail);
    require(!child<QAction>(*detail,"gamepadScriptRun")->isEnabled(),"Lua started without game");
    scripts.setExecutionAvailable(true);settle();child<QAction>(*detail,"gamepadScriptRun")->trigger();
    wait([&]{return commands.size()==1;});const auto id=commands.first().id;
    require(commands.first().source=="print('couch')"&&commands.first().path==file,"couch bypassed shared source loader");
    scripts.applyUpdates({{id,file,ScriptStatus::Running}});settle();
    require(child<QAction>(*detail,"gamepadScriptRestart")->isEnabled(),"restart unavailable");
    child<QAction>(*detail,"gamepadScriptRestart")->trigger();wait([&]{return commands.size()==2;});
    require(commands.last().id==id,"restart created a duplicate script");scripts.applyUpdates({{id,file,ScriptStatus::Running}});settle();
    child<QAction>(*detail,"gamepadScriptStop")->trigger();require(commands.last().action==ScriptAction::Stop,"stop did not use shared command");
    scripts.applyUpdates({{id,file,ScriptStatus::Stopped}});settle();
    child<QAction>(*detail,"gamepadScriptRemove")->trigger();settle();require(scripts.scriptViews().isEmpty()&&menu.activePage()==root,"removal left stale script page");

    auto control=[](const char* id,int parent,ScriptUiKind kind,const char* text,const QVariant& value=QVariant{}){ScriptUiControl c;c.id=id;c.parent=parent;c.kind=kind;c.text=text;c.value=value;return c;};
    ScriptUiSnapshot snapshot{1,5,{{1,9,7,0,"Tool & window",{
        control("group",-1,ScriptUiKind::Group,"Options"),
        control("click",0,ScriptUiKind::Button,"Run & count"),
        control("flag",0,ScriptUiKind::Checkbox,"HUD",false),
        control("name",-1,ScriptUiKind::Text,"Name","Original"),
        control("number",-1,ScriptUiKind::Number,"Step",0.125),
        control("mode",-1,ScriptUiKind::Select,"Mode",1),
        control("label",-1,ScriptUiKind::Label,"Ready"),
        control("graph",-1,ScriptUiKind::Graph,"Samples")}}}};
    auto& w=snapshot.windows[0];w.controls[4].step=.001;w.controls[5].items={"First","Second"};w.controls[7].points={0,1,2};
    panels.applySnapshot(snapshot);settle();
    auto* desktop=child<QWidget>(host,"luaScriptPanel");require(!desktop->isVisible(),"couch script opened desktop window");
    auto* windows=child<QMenu>(menu,"gamepadScriptWindows");menu.openPage(windows);auto* page=child<QMenu>(*windows,"gamepadScriptWindow");menu.openPage(page);
    auto action=[&](const char* id){for(auto* a:page->actions())if(a->property("scriptControl").toString()==id)return a;return static_cast<QAction*>(nullptr);};
    require(!action("graph")&&action("label")&&!action("label")->isEnabled(),"unsupported graph or label treatment");
    require(GamepadMenu::actionCaption(action("click"))=="Run & count","script mnemonic stripped literal text");
    action("click")->trigger();require(events.size()==1&&events.last().kind==ScriptUiEventKind::Click,"button event missing");
    action("flag")->trigger();settle();require(events.last().value.toBool()&&action("flag")->isChecked(),"checkbox event missing");
    ++snapshot.revision;panels.applySnapshot(snapshot);settle();require(action("flag")->isChecked(),"unacknowledged value reverted");
    w.acknowledged=events.last().sequence;++snapshot.revision;panels.applySnapshot(snapshot);settle();require(!action("flag")->isChecked(),"acknowledged value did not reconcile");
    reject=true;action("flag")->trigger();settle();require(!action("flag")->isChecked(),"rejected change did not reconcile");reject=false;
    emit menu.adjusted(action("number"),1);settle();require(events.last().value.toDouble()==.126,"numeric increment lost precision");
    auto* choices=action("mode")->menu();menu.openPage(choices);choices->actions()[1]->trigger();settle();require(events.last().value.toInt()==2&&menu.activePage()==page,"select event or Back failed");
    QTimer::singleShot(20,&menu,[&]{require(menu.filePicker()->isVisible(),"text keyboard missing");emit menu.filePicker()->fileSelected("Edited");});
    action("name")->trigger();settle();require(events.last().control=="name"&&events.last().value=="Edited","text edit not delivered");
    const auto count=events.size();
    QTimer::singleShot(20,&menu,[&]{++snapshot.epoch;++snapshot.revision;panels.applySnapshot(snapshot);settle();emit menu.filePicker()->fileSelected("Stale edit");});
    action("name")->trigger();settle();require(events.size()==count,"old text edit crossed timeline epoch");
    // Values update in place; a held confirm survives an unrelated label update.
    menu.openPage(page);for(int i=0;i<20&&menu.selectedAction()!=action("click");++i)menu.navigate(MenuNavigation::Down);require(menu.selectedAction()==action("click"),"button cannot be selected");
    auto* click=action("click");menu.setConfirmPressed(true);w.controls[6].text="Changed";++snapshot.revision;panels.applySnapshot(snapshot);settle();
    require(action("click")==click,"value update rebuilt controls");menu.setConfirmPressed(false);require(events.size()==count+1,"value refresh swallowed held confirm");
    w.controls[0].enabled=false;++snapshot.revision;panels.applySnapshot(snapshot);settle();require(!action("click")->isEnabled(),"disabled parent bypassed");
    w.controls[0].enabled=true;++snapshot.revision;panels.applySnapshot(snapshot);settle();
    panels.setGamepadMode(false);settle();require(desktop->isVisible(),"desktop panels not restored");
    child<QCheckBox>(*desktop,"flag")->click();panels.setGamepadMode(true);settle();require(!desktop->isVisible()&&action("flag")->isChecked(),"mode change lost shared value");
    w.run++;++snapshot.revision;panels.applySnapshot(snapshot);settle();
    require(menu.activePage()==windows,"script replacement retained old page");
    page=child<QMenu>(*windows,"gamepadScriptWindow");desktop=child<QWidget>(host,"luaScriptPanel");menu.openPage(page);
    const auto objectCount=menu.findChildren<QObject*>().size();
    for(int i=0;i<300;++i){w.controls[6].text=QString::number(i);++snapshot.revision;panels.applySnapshot(snapshot);settle();}
    require(menu.findChildren<QObject*>().size()==objectCount,"panel refresh accumulated objects");
    menu.hide();const auto hiddenLabel=action("label")->text();w.controls[6].text="Hidden change";++snapshot.revision;panels.applySnapshot(snapshot);settle();
    require(action("label")->text()==hiddenLabel,"hidden Lua menu refreshed unnecessarily");menu.show();adapter.open();menu.openPage(windows);menu.openPage(page);require(action("label")->text()=="Hidden change","reopened menu stale");
    if(const auto out=qEnvironmentVariable("KEGA_LUA_COUCH_SCREENSHOT");!out.isEmpty()) {
        QElapsedTimer animation;animation.start();while(animation.elapsed()<600){settle();QThread::msleep(5);}
        menu.grab().save(out);
    }
    require(!page->findChild<QAction*>("gamepadScriptCloseWindow"),"couch menu retained Close window");
    desktop->close();settle();require(events.last().kind==ScriptUiEventKind::Close&&menu.activePage()==windows,"desktop close did not retire submenu");
    panels.rejectEvent(events.last());settle();require(!desktop->isVisible(),"rejected couch close displayed native window");
    snapshot.windows.clear();++snapshot.revision;panels.applySnapshot(snapshot);settle();require(windows->findChildren<QMenu*>().isEmpty(),"stopped script retained window menus");
    std::puts("PASS couch Lua: file picker, lifecycle, shared controls, pending/ack/rejection, epochs, native modes, bounded reuse");
}

static void testGamepadLuaSession(const QString& corePath,const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"),QSettings::IniFormat);
    settings.setValue("ui/startInGamepadMode",true);settings.setValue("achievements/enabled",false);settings.setValue("updates/checkOnStartup",false);settings.sync();
    QByteArray rom(65536,0);qToBigEndian<quint32>(0xffff00,rom.data());
    for(int i=1;i<64;++i)qToBigEndian<quint32>(i==1?0x200:0x300,rom.data()+4*i);
    rom.replace(0x100,16,"SEGA MEGA DRIVE ");rom[0x1f0]='U';qToBigEndian<quint32>(65535,rom.data()+0x1a4);
    rom.replace(0x200,24,QByteArray::fromHex("46fc270033fc800400c0000433fc814400c0000446fc200060fe"));rom.replace(0x300,2,QByteArray::fromHex("4e73"));
    auto write=[&](const char* name,const QByteArray& data){const auto path=QDir(dataPath).filePath(name);QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write(data)==data.size(),"Lua session fixture");return path;};
    const auto romPath=write("lua-ui.md",rom);
    const auto script=write("tool.lua",R"(
local count=0
local w=assert(ui.window('Couch tool',{
 {type='button',id='click',text='Count'},
 {type='checkbox',id='enabled',text='HUD',value=true},
 {type='label',id='status',text='Ready'}
}))
assert(ui.on(w,function(e)
 if e.event=='click' then count=count+1;assert(ui.set(w,'status','Count '..count));print('count '..count) end
end))
)");
    EmulationSession session(corePath,dataPath);MainWindow window(session,dataPath,true);window.resize(1280,800);window.show();window.activateWindow();
    auto settle=[](int ms=50){QElapsedTimer c;c.start();while(c.elapsed()<ms){QApplication::processEvents();QThread::msleep(1);}};
    auto wait=[&](auto predicate,const char* why){QElapsedTimer c;c.start();while(!predicate()&&c.elapsed()<10000)settle(5);require(predicate(),why);};
    int frames=0;QObject::connect(&session,&EmulationSession::videoFrameReady,&window,[&]{++frames;});
    window.openRom(romPath);wait([&]{return session.hasGame()&&frames>5;},"Lua UI test game load");
    child<QAction>(window,"luaScriptsAction")->trigger();auto* menu=child<GamepadMenu>(window,"gamepadMenu");
    require(menu->activePage()==child<QMenu>(*menu,"gamepadScripts"),"Lua menu action opened desktop dialog");
    auto* scripts=child<LuaScriptsDialog>(window,"luaScriptsDialog");require(!scripts->isVisible(),"desktop scripts dialog visible in couch mode");
    child<QAction>(*menu,"gamepadScriptOpen")->trigger();emit menu->filePicker()->fileSelected(script);
    wait([&]{return scripts->scriptViews().size()==1&&!window.findChildren<QWidget*>("luaScriptPanel").isEmpty()&&scripts->scriptViews().first().canRestart;},"Lua file did not start automatically");
    auto* scriptPage=child<QMenu>(*menu,"gamepadScript");
    const auto scriptId=scripts->scriptViews().first().id;
    scripts->addScript(script,true);settle();
    require(scripts->scriptViews().size()==1&&scripts->scriptViews().first().id==scriptId&&scripts->scriptViews().first().canRestart,"reselecting running script restarted or duplicated it");
    auto* windows=child<QMenu>(*menu,"gamepadScriptWindows");menu->openPage(windows);auto* page=child<QMenu>(*windows,"gamepadScriptWindow");menu->openPage(page);
    auto button=[&]{for(auto* a:page->actions())if(a->property("scriptControl")=="click")return a;return static_cast<QAction*>(nullptr);};
    for(int i=0;i<20&&menu->selectedAction()!=button();++i)menu->navigate(MenuNavigation::Down);
    require(menu->selectedAction()==button(),"real Lua button navigation");
    VirtualControlsPad pad;settle(150);pad.button(0,true);settle();pad.button(0,false);
    wait([&]{return scripts->logMessages().join("\n").contains("count 1");},"real controller did not invoke Lua callback while menu-paused");
    require(!menu->internalWinId(),"Lua submenu split the shared video surface");
    auto* desktop=child<QWidget>(window,"luaScriptPanel");require(!desktop->isVisible(),"Lua spawned a desktop window in couch mode");
    child<QAction>(window,"gamepadModeAction")->trigger();settle();require(desktop->isVisible(),"desktop Lua tool was not restored");
    child<QAction>(window,"gamepadModeAction")->trigger();settle();require(!desktop->isVisible(),"desktop Lua tool survived couch transition");
    child<QAction>(window,"luaScriptsAction")->trigger();menu->openPage(scriptPage);child<QAction>(*scriptPage,"gamepadScriptStop")->trigger();
    wait([&]{return scripts->scriptViews().first().canRun&&!menu->findChild<QMenu*>("gamepadScriptWindow");},"stop left stale Lua submenu");
    child<QAction>(*menu,"gamepadScriptOpen")->trigger();emit menu->filePicker()->fileSelected(script);
    wait([&]{return scripts->scriptViews().first().canRestart;},"reopening stopped script did not start it");
    window.openRom(romPath);wait([&]{return scripts->scriptViews().first().canRun;},"game change did not stop old script");
    child<QAction>(window,"luaScriptsAction")->trigger();require(!menu->findChild<QMenu*>("gamepadScriptWindow"),"new game retained old script window");
    session.closeGame();session.shutdown();
    std::puts("PASS couch Lua real core: load/run, actual SDL poll callback while menu-paused, desktop/couch, stop, game change");
}
