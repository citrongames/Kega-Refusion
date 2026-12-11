#pragma once
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScreen>
#include <QWindow>
#include <ctime>
#ifdef Q_OS_WIN
#include <psapi.h>
#endif

static qint64 acceptanceMemoryBytes() {
#ifdef Q_OS_WIN
    PROCESS_MEMORY_COUNTERS_EX memory{};memory.cb=sizeof(memory);
    return GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory),sizeof(memory))?qint64(memory.PrivateUsage):0;
#else
    QFile status("/proc/self/status");if(!status.open(QIODevice::ReadOnly))return 0;
    for(const auto& line:status.readAll().split('\n'))if(line.startsWith("VmRSS:"))return line.simplified().split(' ').value(1).toLongLong()*1024;
    return 0;
#endif
}


// Runs through MainWindow/EmulationSession, keeping all writes in the temporary
// test root. Optional retail media are opened in place, never copied or patched.
static void testCouchAcceptance(const QString& corePath,const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"),QSettings::IniFormat);
    settings.setValue("achievements/enabled",false);settings.setValue("updates/checkOnStartup",false);
    settings.setValue("view/blarggFilter",0);settings.setValue("ui/startInGamepadMode",true);
    // Explicit opt-in for compositor runs that do not reliably grant focus
    // to synthetic input. This exercises the existing background-input option.
    settings.setValue("input/backgroundGamepad",qEnvironmentVariableIsSet("KEGA_ACCEPTANCE_BACKGROUND"));settings.sync();
    const auto settle=[](int ms=80){QElapsedTimer t;t.start();while(t.elapsed()<ms){QApplication::processEvents();QThread::msleep(1);}};
    auto until=[&](auto predicate,const char* why){QElapsedTimer t;t.start();while(!predicate()&&t.elapsed()<20000)settle(5);require(predicate(),why);};
    auto write=[&](const QString& name,const QByteArray& bytes){auto path=QDir(dataPath).filePath(name);QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size(),"acceptance ROM fixture");return path;};
    QByteArray md(65536,0);qToBigEndian<quint32>(0xffff00,md.data());
    for(int i=1;i<64;++i)qToBigEndian<quint32>(i==1?0x200:0x300,md.data()+4*i);
    md.replace(0x100,16,"SEGA MEGA DRIVE ");md[0x1f0]='U';qToBigEndian<quint32>(65535,md.data()+0x1a4);
    md.replace(0x200,24,QByteArray::fromHex("46fc270033fc800400c0000433fc814400c0000446fc200060fe"));md.replace(0x300,2,QByteArray::fromHex("4e73"));
    const auto mdPath=write("acceptance.md",md),picoPath=write("acceptance.pco",picoFixture());
    QJsonArray games{QJsonObject{{"path",mdPath},{"profile",0}},QJsonObject{{"path",picoPath},{"profile",4}},QJsonObject{{"path",mdPath},{"profile",0}}};
    if(const auto manifest=qEnvironmentVariable("KEGA_ACCEPTANCE_MEDIA");!manifest.isEmpty()) {
        QFile f(manifest);require(f.open(QIODevice::ReadOnly),"acceptance manifest missing");const auto doc=QJsonDocument::fromJson(f.readAll()).object();
        QString error;require(DataFolders::save(dataPath,{{"bios",doc["bios"].toString()}},error),qPrintable(error));
        for(const auto& game:doc["games"].toArray())games.append(game);
        games.append(QJsonObject{{"path",mdPath},{"profile",0}});
    }
    EmulationSession session(corePath,dataPath);MainWindow window(session,dataPath,true);window.resize(1280,800);window.show();window.activateWindow();
    auto* menu=child<GamepadMenu>(window,"gamepadMenu");auto* view=window.findChild<GameView*>();auto* input=window.findChild<InputManager*>();
    input->setCommandKeys({{MenuCommand,Qt::Key_F10}});
    int frames=0,loads=0,completions=0;double fps=0;QStringList errors,discs;bool sides=false;
    QObject::connect(&session,&EmulationSession::videoFrameReady,&window,[&]{++frames;});
    QObject::connect(&session,&EmulationSession::gameLoaded,&window,[&](const QString&,double rate){++loads;fps=rate;});
    QObject::connect(&session,&EmulationSession::errorOccurred,&window,[&](const QString& e){errors<<e;});
    QObject::connect(&session,&EmulationSession::actionCompleted,&window,[&](const QString&){++completions;});
    QObject::connect(&session,&EmulationSession::discStateChanged,&window,[&](const QStringList& paths,int,bool,bool ld){discs=paths;sides=ld;});
    VirtualControlsPad pad;settle(180);
    auto tap=[&](int button){pad.button(button,true);settle(40);pad.button(button,false);settle(80);};
    auto openMenu=[&]{if(!menu->isVisible()){press(*view,Qt::Key_F10);settle();}require(menu->isVisible(),"menu failed to open after system change");};
    require(menu->library()->isVisible()&&menu->library()->rows().isEmpty(),"clean first launch did not open empty library");
    // Launch through controller polling, not QAction::trigger or direct activation.
    menu->library()->setRecent({mdPath});menu->library()->selectPage(GamepadLibrary::Page::Recent);settle();tap(0);
    until([&]{return session.hasGame()&&frames>5;},"real controller did not launch game from first library");
    require(!menu->isVisible(),"controller launch kept menu pause");
    for(const auto& value:games) {
        const auto game=value.toObject();const auto path=game["path"].toString();
        const int before=loads;errors.clear();window.openRom(path);
        until([&]{return loads>before||!errors.isEmpty();},"system load timed out");require(errors.isEmpty(),qPrintable(errors.join("; ")));
        const int startFrames=frames;until([&]{return frames>=startFrames+8;},"new system did not resume frames");
        require(int(input->profile())==game["profile"].toInt(),"loaded system has stale controls profile");
        require(!view->captureGameImage().isNull(),"new system has no game image");
        openMenu();menu->resetSelection();
        require(!menu->internalWinId(),"system UI split the shared video surface");
        const bool pico=game["profile"].toInt()==4,cd=game["disc"].toBool(),ld=game["ld"].toBool(),gg=game["profile"].toInt()==2;
        require(child<QAction>(window,"gamepadPicoAction")->isVisible()==pico,"Pico action stale after system change");
        require(child<QAction>(window,"gameGearLcd")->isVisible()==gg,"Game Gear shader action stale after system change");
        require(child<QMenu>(window,"discDriveMenu")->isEnabled()==(cd||ld),"disc action availability stale");
        require((!discs.isEmpty())==(cd||ld)&&sides==ld,"disc state belongs to previous game");
        if(ld)require(!child<QAction>(window,"changeDisc")->isVisible()&&!child<QAction>(window,"ejectDisc")->isVisible(),"MegaLD exposed ordinary tray");
        if(cd)require(child<QAction>(window,"ejectDisc")->isVisible()&&child<QAction>(window,"ejectDisc")->isEnabled(),"CD tray unavailable");
        // Controller directions must still be delivered by MainWindow's timer.
        auto* selected=menu->selectedAction();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_DOWN);settle(45);SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_CENTERED);settle(45);
        require(menu->selectedAction()!=selected,"controller lost navigation on system switch");
        const auto image=view->captureGameImage();settle(100);require(view->captureGameImage()==image,"local menu did not pause game image");
        const auto state=QDir(dataPath).filePath("acceptance-state.krs");QFile::remove(state);session.saveStateToFile(state);
        until([&]{return QFileInfo::exists(state)||!errors.isEmpty();},"system save timed out");require(errors.isEmpty(),qPrintable(errors.join("; ")));settle();
        const int actions=completions;session.loadStateFromFile(state);
        until([&]{return completions>actions||!errors.isEmpty();},"system load-state timed out");require(errors.isEmpty(),qPrintable(errors.join("; ")));
        openMenu();menu->resetSelection();menu->navigate(MenuNavigation::Back);settle();
        const int resumed=frames;until([&]{return frames>=resumed+5;},"game failed to resume after state/menu");
        std::printf("PASS system UI: %s profile=%d %.3f Hz discs=%lld sides=%d save/load/navigation/resume\n",qPrintable(QFileInfo(path).fileName()),int(input->profile()),fps,static_cast<long long>(discs.size()),sides);std::fflush(stdout);
    }
    openMenu();
    const auto screens=QGuiApplication::screens();
    for(auto* screen:screens) {
        window.setFullscreenMode(false);settle();window.windowHandle()->setScreen(screen);window.setGeometry(QRect(screen->availableGeometry().topLeft(),QSize(900,600)));settle();
        window.setFullscreenMode(true);settle(150);
        require(menu->isVisible()&&menu->size()==view->size()&&!window.menuBar()->isVisible(),"fullscreen screen transition lost overlay");
        window.activateWindow();menu->setFocus();settle();
        auto* first=menu->selectedAction();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_DOWN);settle(50);SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_CENTERED);settle();
        std::printf("DISPLAY INPUT active=%d focus=%s first=%s after=%s platform=%s\n",window.isActiveWindow(),qPrintable(QApplication::focusWidget()?QApplication::focusWidget()->objectName():QString()),qPrintable(first?first->text():QString()),qPrintable(menu->selectedAction()?menu->selectedAction()->text():QString()),qPrintable(QGuiApplication::platformName()));std::fflush(stdout);
        require(first!=menu->selectedAction(),"monitor transition lost controller input");
        require(!menu->internalWinId(),"menu became a separate native surface");
        std::printf("PASS display: %s %dx%d DPR=%.2f fullscreen/controller\n",qPrintable(screen->name()),screen->geometry().width(),screen->geometry().height(),window.devicePixelRatioF());
    }
    window.setFullscreenMode(false);settle();window.resize(1280,800);menu->resetSelection();
    auto* page=child<QMenu>(window,"gamepadImageMenu");
    // Warm up all reused pages before checking that repeated use has bounded objects.
    menu->openPage(page);menu->navigate(MenuNavigation::Back);settle();
    const auto count=window.findChildren<QWidget*>().size();const auto objects=window.findChildren<QObject*>().size();
    QElapsedTimer clock;clock.start();qint64 retainedAfterWarm=0;
    for(int batch=0;batch<3;++batch) {
        for(int i=0;i<200;++i){menu->openPage(page);menu->grab();menu->navigate(MenuNavigation::Down);menu->navigate(MenuNavigation::Back);if(i%10==0)settle(1);}
        settle(300);
        require(window.findChildren<QWidget*>().size()==count&&window.findChildren<QObject*>().size()==objects,"repeated menu transitions accumulated objects");
        const auto memory=acceptanceMemoryBytes();if(batch==0)retainedAfterWarm=memory;
        std::printf("MEMORY submenu cycles=%d bytes=%lld delta-after-warm=%lld\n",(batch+1)*200,static_cast<long long>(memory),static_cast<long long>(memory-retainedAfterWarm));
        require(!memory||memory-retainedAfterWarm<16*1024*1024,"submenu retained memory keeps growing after warmup");
    }
    std::printf("PASS resource reuse: 600 painted submenu cycles %.2f ms, %lld widgets / %lld objects stable\n",clock.nsecsElapsed()/1e6,static_cast<long long>(count),static_cast<long long>(objects));
    if(const auto output=qEnvironmentVariable("KEGA_ACCEPTANCE_SCREENSHOT");!output.isEmpty())require(window.grab().save(output),"acceptance screenshot failed");
    if(qEnvironmentVariableIsSet("KEGA_ACCEPTANCE_PERFORMANCE")) {
        struct PaintCounter:QObject {int count=0;bool eventFilter(QObject*,QEvent* e)override{if(e->type()==QEvent::Paint)++count;return false;}} paints;
        menu->installEventFilter(&paints);menu->library()->installEventFilter(&paints);
        quint64 emulatedFrames=0;
        auto connection=QObject::connect(&session,&EmulationSession::runTimerChanged,&window,[&](quint64 f,quint64){emulatedFrames=f;});
        auto cpuSeconds=[] {
#ifdef Q_OS_WIN
            FILETIME created,exited,kernel,user;
            if(!GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user))return 0.0;
            return double((quint64(kernel.dwHighDateTime)<<32)+kernel.dwLowDateTime+(quint64(user.dwHighDateTime)<<32)+user.dwLowDateTime)*1e-7;
#else
            return double(std::clock())/CLOCKS_PER_SEC;
#endif
        };
        session.setRunTimerEnabled(true);session.setFastForwardFactor(32);
        auto* mode=child<QAction>(window,"gamepadModeAction");
        for(bool fast:{false,true}) {
            session.setFastForward(fast);
            for(int round=0;round<3;++round)for(bool couch:{false,true}) {
                if(mode->isChecked()!=couch)mode->trigger();
                if(menu->isVisible()) {menu->resetSelection();menu->navigate(MenuNavigation::Back);}
                window.activateWindow();view->setFocus();settle(250);paints.count=0;
                const auto before=emulatedFrames;const auto cpu=cpuSeconds();QElapsedTimer sample;sample.start();settle(1000);
                std::printf("PERF mode=%s speed=%s round=%d frames/s=%.2f process-CPU-ms=%.2f hidden-menu-paints=%d\n",couch?"couch":"desktop",fast?"fast":"normal",round,
                    double(emulatedFrames-before)*1000/sample.elapsed(),1000.0*(cpuSeconds()-cpu),paints.count);
                require(paints.count==0,"hidden couch UI kept repainting");
            }
        }
        session.setFastForward(false);QObject::disconnect(connection);session.setRunTimerEnabled(false);
        if(!mode->isChecked())mode->trigger();
    }
    session.closeGame();until([&]{return !session.hasGame()&&menu->library()->isVisible();},"close game did not return to library");
    require(!child<QAction>(window,"gamepadPicoAction")->isVisible()&&!child<QMenu>(window,"discDriveMenu")->isEnabled(),"closed system left device UI enabled");
    session.shutdown();std::puts("PASS couch acceptance transitions");
}
