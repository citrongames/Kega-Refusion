#include <QTreeWidget>
#include "ui/NetplaySettingsPage.h"
#include "ui/NetplayLobby.h"
#include <QTcpServer>
#include "UiPresentationTrace.h"
#include "core/EmulationSession.h"
#include "PicoFixture.h"
#include "core/MovieTape.h"
#include "pico/accessory_port.h"
#include "ui/PicoWindows.h"
#include "i18n/Localization.h"
#include "ui/DebugDialogs.h"
#include "ui/DebugWatchDialog.h"
#include "ui/ControlsPage.h"
#include "ui/ControllerDiagram.h"
#include "ui/MainWindow.h"
#include "ui/GameView.h"
#include "ui/GamepadMenu.h"
#include "ui/GamepadControls.h"
#include "core/DataFolders.h"
#include "ui/GamepadLibrary.h"
#include "ui/OsdPalette.h"
#include <QStyleHints>
#include "input/InputManager.h"
#include "input/ControllerType.h"
#include "input/ControllerTopology.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QColor>
#include <QCryptographicHash>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMouseEvent>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLWidget>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QTabBar>
#include <QTimer>
#include <QThread>
#include <SDL.h>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

#include <algorithm>
#include <cstdio>
#include <functional>
#include <stdexcept>

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class T> T* child(QObject& parent, const char* name) {
    auto* found = parent.findChild<T*>(QString::fromLatin1(name));
    require(found, name);
    return found;
}

QString shaderSettingsPrefix(const QString& path) {
    return QStringLiteral("view/shaderParameters/%1/").arg(QString::fromLatin1(
        QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex()));
}

void testShaderMigration() {
    require(QGuiApplication::platformName() != QLatin1String("offscreen") &&
            QGuiApplication::platformName() != QLatin1String("minimal"),
            "--shader-migration requires a native Qt platform");
    QTemporaryDir data;
    require(data.isValid(), "shader settings directory unavailable");
    const QString settingsPath = QDir(data.path()).filePath(QStringLiteral("settings.ini"));
    const QString oldPreset = QStringLiteral(":/shaders/gdapt.glslp");
    const QString newPreset = QStringLiteral(":/shaders/refusion-dither.glslp");
    const QString customPreset = QDir(data.path()).filePath(QStringLiteral("gdapt.glslp"));
    const QString oldPrefix = shaderSettingsPrefix(oldPreset);
    const QString newPrefix = shaderSettingsPrefix(newPreset);
    const QString customPrefix = shaderSettingsPrefix(customPreset);
    ShaderPreset defaults;
    QString error;
    require(ShaderPreset::load(newPreset, defaults, error), qPrintable(error));
    require(defaults.parameters.size() == 1 &&
            defaults.parameters[0].id == QLatin1String("DITHER_STRENGTH"),
            "built-in dither strength parameter is missing");
    {
        QFile source(QDir(data.path()).filePath(QStringLiteral("custom.glsl")));
        require(source.open(QIODevice::WriteOnly), "custom shader fixture unavailable");
        require(source.write(R"(#pragma parameter MODE "Custom control" 0.25 0.0 1.0 0.05
#if defined(VERTEX)
attribute vec4 VertexCoord;
attribute vec4 TexCoord;
uniform mat4 MVPMatrix;
varying vec2 vTexCoord;
void main() { gl_Position = MVPMatrix * VertexCoord; vTexCoord = TexCoord.xy; }
#elif defined(FRAGMENT)
uniform sampler2D Texture;
varying vec2 vTexCoord;
void main() { gl_FragColor = texture2D(Texture, vTexCoord); }
#endif
)") > 0, "custom shader fixture write failed");
        QFile preset(customPreset);
        require(preset.open(QIODevice::WriteOnly) &&
                preset.write("shaders = 1\nshader0 = custom.glsl\n") > 0,
                "custom preset fixture write failed");
    }
    {
        QSettings settings(settingsPath, QSettings::IniFormat);
        settings.setValue(QStringLiteral("view/shaderPreset"), oldPreset);
        settings.setValue(QStringLiteral("view/blarggFilter"), 4);
        settings.setValue(QStringLiteral("view/aspect"), 2);
        settings.setValue(QStringLiteral("view/integer"), true);
        settings.setValue(QStringLiteral("view/osd"), false);
        settings.setValue(QStringLiteral("files/shaderDirectory"), data.path());
        settings.setValue(oldPrefix + QStringLiteral("MODE"), 1.0);
        settings.setValue(oldPrefix + QStringLiteral("PWR"), 10.0);
        settings.setValue(oldPrefix + QStringLiteral("DITHER_STRENGTH"), 0.2);
        settings.setValue(customPrefix + QStringLiteral("MODE"), 0.75);
        settings.sync();
    }
    {
        EmulationSession session(QString(), data.path());
        MainWindow window(session, data.path(), true);
        auto* view = window.findChild<GameView*>();
        require(view && view->aspectMode() == GameView::AspectMode::Stretch,
                "saved aspect 2 no longer selects stretch");
        require(view && view->shaderPreset() == newPreset,
                "retired built-in selection did not migrate");
        QAction* dither = child<QAction>(window, "shaderDither");
        QAction* rgb = child<QAction>(window, "blargg4");
        QAction* off = child<QAction>(window, "shaderOff");
        require(dither->isChecked() && !rgb->isChecked() && !off->isChecked() &&
                dither->text() == QLatin1String("Dither blending"),
                "migrated shader menu selection is incorrect");
        require(view->shaderParameters().size() == defaults.parameters.size() &&
                view->shaderParameters()[0].value == defaults.parameters[0].value,
                "retired shader parameters leaked into the new shader");
        QAction* lcd = child<QAction>(window, "gameGearLcd");
        require(!lcd->isVisible(), "LCD ghosting is visible without a Game Gear game");
        session.gameGearChanged(true);
        lcd->trigger();
        require(lcd->isVisible() && lcd->isChecked() && dither->isChecked(),
                "Game Gear LCD ghosting did not combine with GLSL");
        rgb->trigger();
        require(!lcd->isChecked(), "Blargg did not disable LCD ghosting");
        lcd->trigger();
        require(lcd->isChecked() && !rgb->isChecked() && !off->isChecked(),
                "LCD ghosting did not replace Blargg");
        off->trigger();
        require(off->isChecked() && !lcd->isChecked(), "Off did not clear LCD ghosting");
        session.gameGearChanged(false);
        require(!lcd->isVisible(), "LCD ghosting stayed visible after leaving Game Gear");
        rgb->trigger();
        require(rgb->isChecked() && !dither->isChecked() && view->shaderPreset().isEmpty(),
                "Blargg did not clear the built-in shader");
        dither->trigger();
        require(dither->isChecked() && !rgb->isChecked() && view->shaderPreset() == newPreset,
                "built-in shader did not clear Blargg");
        off->trigger();
        require(off->isChecked() && !dither->isChecked() && view->shaderPreset().isEmpty(),
                "Off did not clear the built-in shader");
        dither->trigger();
        QString parameterFailure;
        bool inspected = false;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>(QStringLiteral("shaderParametersDialog"));
            if (!dialog) {
                parameterFailure = QStringLiteral("shader parameter dialog did not open");
                if (auto* active = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                    active->reject();
            } else {
                auto* strength = dialog->findChild<QDoubleSpinBox*>(QStringLiteral("DITHER_STRENGTH"));
                if (!strength) parameterFailure = QStringLiteral("dither strength editor is missing");
                else strength->setValue(0.35);
                dialog->accept();
            }
            inspected = true;
        });
        child<QAction>(window, "shaderParameters")->trigger();
        require(inspected && parameterFailure.isEmpty(), qPrintable(parameterFailure));
        require(qAbs(view->shaderParameters()[0].value - 0.35f) < 0.00001f,
                "parameter editor did not update the built-in shader");
    }
    {
        QSettings settings(settingsPath, QSettings::IniFormat);
        require(settings.value(QStringLiteral("view/shaderPreset")).toString() == newPreset &&
                settings.value(QStringLiteral("view/blarggFilter")).toInt() == 0,
                "migrated selection was not persisted exclusively");
        require(qAbs(settings.value(newPrefix + QStringLiteral("DITHER_STRENGTH")).toFloat() - 0.35f) < 0.00001f,
                "edited dither strength was not saved under its own preset");
        require(!settings.contains(oldPrefix + QStringLiteral("MODE")) &&
                !settings.contains(oldPrefix + QStringLiteral("PWR")) &&
                !settings.contains(oldPrefix + QStringLiteral("DITHER_STRENGTH")),
                "retired built-in parameter group was not removed");
        require(settings.value(customPrefix + QStringLiteral("MODE")).toDouble() == 0.75 &&
                settings.value(QStringLiteral("view/aspect")).toInt() == 2 &&
                settings.value(QStringLiteral("view/integer")).toBool() &&
                !settings.value(QStringLiteral("view/osd")).toBool() &&
                settings.value(QStringLiteral("files/shaderDirectory")).toString() == data.path(),
                "shader migration changed unrelated settings");
    }
    {
        EmulationSession session(QString(), data.path());
        MainWindow window(session, data.path(), true);
        auto* view = window.findChild<GameView*>();
        require(view && view->shaderPreset() == newPreset &&
                child<QAction>(window, "shaderDither")->isChecked() &&
                qAbs(view->shaderParameters()[0].value - 0.35f) < 0.00001f,
                "new shader selection and parameters did not survive restart");
    }
    {
        QSettings settings(settingsPath, QSettings::IniFormat);
        settings.setValue(QStringLiteral("view/shaderPreset"), customPreset);
        settings.setValue(oldPrefix + QStringLiteral("MODE"), 0.5);
        settings.sync();
    }
    {
        EmulationSession session(QString(), data.path());
        MainWindow window(session, data.path(), true);
        auto* view = window.findChild<GameView*>();
        require(view && view->shaderPreset() == customPreset &&
                child<QAction>(window, "shaderCustom")->isChecked() &&
                !child<QAction>(window, "shaderDither")->isChecked() &&
                view->shaderParameters().size() == 1 &&
                view->shaderParameters()[0].id == QLatin1String("MODE") &&
                view->shaderParameters()[0].value == 0.75f,
                "external gdapt.glslp path or parameters were migrated");
    }
    {
        QSettings settings(settingsPath, QSettings::IniFormat);
        require(settings.value(QStringLiteral("view/shaderPreset")).toString() == customPreset &&
                settings.value(customPrefix + QStringLiteral("MODE")).toDouble() == 0.75 &&
                settings.value(oldPrefix + QStringLiteral("MODE")).toDouble() == 0.5,
                "custom selection triggered built-in parameter cleanup");
        settings.setValue(QStringLiteral("view/shaderPreset"), QString());
        settings.setValue(QStringLiteral("view/blarggFilter"), 3);
        settings.sync();
    }
    {
        EmulationSession session(QString(), data.path());
        MainWindow window(session, data.path(), true);
        require(child<QAction>(window, "blargg3")->isChecked() &&
                !child<QAction>(window, "shaderDither")->isChecked(),
                "unchanged Blargg preference was not restored");
    }
}

struct VirtualControlsPad {
    int index = -1;
    SDL_Joystick* joystick = nullptr;
    VirtualControlsPad() {
        index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_UNKNOWN, 2, 12, 1);
        require(index >= 0, "virtual controls pad could not be attached");
        joystick = SDL_JoystickOpen(index);
        require(joystick != nullptr, "virtual controls pad could not be opened");
    }
    ~VirtualControlsPad() {
        if (joystick) SDL_JoystickClose(joystick);
        if (index >= 0) SDL_JoystickDetachVirtual(index);
    }
    void button(int button, bool pressed) {
        require(SDL_JoystickSetVirtualButton(joystick, button, pressed ? 1 : 0) == 0,
                "virtual controls button update failed");
    }
};

void press(QWidget& target, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
           bool repeat = false) {
    QKeyEvent event(QEvent::KeyPress, key, modifiers, QString(), repeat);
    QApplication::sendEvent(&target, &event);
}

void testPicoWorkspace(const QString& corePath,const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"),QSettings::IniFormat);
    if(qEnvironmentVariableIsSet("KEGA_PICO_TEST_RU")){settings.setValue("ui/language","ru");settings.sync();Localization::initialize(QCoreApplication::arguments().value(1),dataPath);require(Localization::currentLanguage()=="ru","Pico Russian catalog");}
    settings.setValue("achievements/enabled",false);settings.setValue("ui/startInGamepadMode",true);settings.sync();
    const auto rom=picoFixture();const auto hash=QCryptographicHash::hash(rom,QCryptographicHash::Sha256);
    const QString path=QDir(dataPath).filePath("workspace.pco");
    QFile file(path);require(file.open(QIODevice::WriteOnly)&&file.write(rom)==rom.size(),"workspace fixture");file.close();
    const auto zones=DataFolders::path(dataPath,"pico-zones");QDir().mkpath(zones);
    QFile zoneFile(QDir(zones).filePath(hash.toHex()+".pico-zones.json"));require(zoneFile.open(QIODevice::WriteOnly),"zone file");
    zoneFile.write(R"({"version":1,"coordinate_space":"raw-pen-10bit","book":{"bounds":[60,760,413,1011],"last_page":2},"pages":[{"page":0,"rectangles":[{"id":1,"bounds":[100,800,200,900]},{"id":2,"bounds":[220,800,320,900]}]},{"page":1,"hardware_page":2,"rectangles":[]}]})");zoneFile.close();
    EmulationSession session(corePath,dataPath);MainWindow window(session,dataPath,true);window.resize(1280,800);window.show();window.activateWindow();
    auto* pico=window.findChild<PicoWindows*>();auto* input=window.findChild<InputManager*>();auto* view=window.findChild<GameView*>();auto* menu=window.findChild<GamepadMenu*>();
    auto settle=[](int ms=80){QElapsedTimer t;t.start();while(t.elapsed()<ms){QApplication::processEvents();QThread::msleep(1);}};
    auto wait=[&](auto condition,const char* why){QElapsedTimer t;t.start();while(!condition()&&t.elapsed()<6000)settle(5);require(condition(),why);};
    auto tap=[&](int key){press(*view,key);QKeyEvent up(QEvent::KeyRelease,key,Qt::NoModifier);QApplication::sendEvent(view,&up);settle();};
    window.openRom(path);wait([&]{return session.hasGame()&&pico->workspaceVisible();},"Pico workspace missing");settle();
    require(!menu->isVisible(),"ordinary menu covers Pico workspace");
    for(auto* dialog:window.findChildren<QDialog*>())if(dialog->windowTitle().contains("Pico"))require(!dialog->isWindow(),"Pico opened a native tool window in couch mode");
    require(view->gameRect().right()<=view->width()-pico->workspaceWidth()+1,"Pico panel covers game viewport");
    auto* next=child<QPushButton>(window,"picoNextPage");wait([&]{return next->isEnabled();},"Pico zones not loaded");
    auto* panel=child<QWidget>(window,"picoWorkspace");
    auto* picoToggle=child<QAction>(window,"gamepadPicoAction");
    require(picoToggle->isCheckable()&&!picoToggle->menu()&&picoToggle->isChecked(),"Pico menu is not a single checked switch");
    pico->showTablet();input->systemMenuRequested();settle();
    require(menu->isVisible()&&picoToggle->isChecked(),"suspended panel lost checked state");
    picoToggle->trigger();require(!picoToggle->isChecked()&&!pico->workspaceOpen(),"Pico switch did not close panels");
    picoToggle->trigger();settle();require(pico->workspaceVisible()&&!menu->isVisible(),"Pico switch did not reopen panels");
    require(child<QPushButton>(window,"picoPanelTab1")->isChecked(),"Pico switch forgot active tab");
    auto* backArrow=child<QPushButton>(window,"picoHidePanels");require(backArrow->text().isEmpty(),"Pico back arrow has an unwanted caption");
    backArrow->click();require(!picoToggle->isChecked(),"back arrow did not uncheck Pico switch");
    picoToggle->trigger();pico->showBook();settle();
    QDir().mkpath("build/pico-couch");window.grab().save("build/pico-couch/book.png");
    auto* panelWidth=child<QSlider>(window,"picoPanelWidth");panelWidth->setValue(60);settle();
    const int commonWidth=pico->workspaceWidth();
    pico->showTablet();settle();require(panelWidth->value()==60&&pico->workspaceWidth()==commonWidth,"tablet changed common panel width");
    pico->showDevices();settle();require(panelWidth->value()==60&&pico->workspaceWidth()==commonWidth,"devices changed common panel width");
    pico->showBook();settle();require(panelWidth->value()==60&&pico->workspaceWidth()==commonWidth,"book changed common panel width");
    panelWidth->setValue(50);settle();
    auto verifyDeviceNavigation=[&](const char* description){
        pico->showDevices();settle();
        auto* deviceRoot=child<QPushButton>(window,"picoDirection0")->parentWidget();
        QList<QAbstractButton*> wanted;
        for(auto* b:deviceRoot->findChildren<QAbstractButton*>())if(b->isVisibleTo(panel)&&b->isEnabled())wanted.append(b);
        QAbstractButton* chosen=nullptr;QList<QMetaObject::Connection> connections;
        for(auto* b:wanted)connections.append(QObject::connect(b,&QAbstractButton::pressed,&window,[&,b]{chosen=b;}));
        auto expectSelected=[&](const char* name){chosen=nullptr;pico->confirm(true);pico->cancelWorkspaceInput();if(chosen!=child<QPushButton>(window,name))std::fprintf(stderr,"%s expected %s, selected %s\n",description,name,chosen?qPrintable(chosen->objectName()):"none");require(chosen==child<QPushButton>(window,name),"direction pad neighbour is not the expected visible button");};
        pico->navigate(MenuNavigation::Down);expectSelected("picoDirection0");
        pico->navigate(MenuNavigation::Down);expectSelected("picoDirection2");
        pico->navigate(MenuNavigation::Right);expectSelected("picoDirection3");
        pico->navigate(MenuNavigation::Right);expectSelected("picoDirection4");
        pico->navigate(MenuNavigation::Left);expectSelected("picoDirection3");
        pico->navigate(MenuNavigation::Down);expectSelected("picoDirection1");
        pico->navigate(MenuNavigation::Left);expectSelected("picoDirection1");
        pico->navigate(MenuNavigation::Right);expectSelected("picoDirection1");
        if(QString::fromLatin1(description)=="phone") {
            pico->navigate(MenuNavigation::Down);expectSelected("picoAccessory1");
            pico->navigate(MenuNavigation::Right);expectSelected("picoAccessory2");
            pico->navigate(MenuNavigation::Down);expectSelected("picoAccessory5");
            pico->navigate(MenuNavigation::Down);expectSelected("picoAccessory8");
            pico->navigate(MenuNavigation::Down);expectSelected("picoAccessory0");
            pico->navigate(MenuNavigation::Down);expectSelected("picoAccessory12");
            pico->navigate(MenuNavigation::Up);expectSelected("picoAccessory0");
        }
#ifdef Q_OS_WIN
        if(QString::fromLatin1(description)=="phone" && QGuiApplication::platformName()=="windows") {
            // Go through Windows child-window hit testing, not QWidget::childAt
            // plus direct events: native transparent overlays can differ here.
            auto nativeHover=[&](QWidget* target) {
                HWND hwnd=reinterpret_cast<HWND>(window.winId());
                const QPoint local=target->mapTo(&window,target->rect().center());
                POINT point{LONG(local.x()*window.devicePixelRatioF()),LONG(local.y()*window.devicePixelRatioF())};
                ClientToScreen(hwnd,&point);
                for(int depth=0;depth<32;++depth) {
                    POINT childPoint=point;ScreenToClient(hwnd,&childPoint);
                    HWND next=ChildWindowFromPointEx(hwnd,childPoint,CWP_SKIPINVISIBLE|CWP_SKIPDISABLED|CWP_SKIPTRANSPARENT);
                    if(!next||next==hwnd)break;hwnd=next;
                }
                POINT client=point;ScreenToClient(hwnd,&client);
                SendMessageW(hwnd,WM_MOUSEMOVE,0,MAKELPARAM(client.x,client.y));settle(30);
            };
            auto toggleFullscreen=[&]{press(*view,Qt::Key_Return,Qt::AltModifier);QKeyEvent up(QEvent::KeyRelease,Qt::Key_Return,Qt::AltModifier);QApplication::sendEvent(view,&up);settle(150);};
            for(bool fullscreen:{false,true}) {
                if(fullscreen)toggleFullscreen();
                require(window.isFullScreen()==fullscreen,"native hover fullscreen setup");
                for(const char* name:{"picoAccessory9","picoAccessory1","picoAccessory0","picoDirection4","picoAccessory9","picoPanelTab0"}) {
                auto* target=child<QPushButton>(window,name);nativeHover(target);
                if(target->objectName().startsWith("picoPanelTab")) {
                    pico->confirm(true);pico->confirm(false);settle();require(target->isChecked(),"native pointer cannot leave phone for tab");pico->showDevices();settle();
                } else expectSelected(name);
                }
                std::printf("PASS Windows native hover (%s): phone 9 -> controls -> tab\n",fullscreen?"fullscreen":"windowed");
            }
            toggleFullscreen();require(!window.isFullScreen(),"native hover fullscreen restore");
        }
#endif
        QSet<QAbstractButton*> reached;QList<QList<MenuNavigation>> paths{{}};
        for(int i=0;i<paths.size();++i){
            pico->showDevices();pico->navigate(MenuNavigation::Down);
            for(auto nav:paths[i])pico->navigate(nav);
            chosen=nullptr;pico->confirm(true);pico->cancelWorkspaceInput();
            if(!chosen||reached.contains(chosen))continue;
            reached.insert(chosen);
            require(!window.findChild<QWidget*>("picoFocusRing"),"selection overlay must not cover Pico controls");
            for(auto nav:{MenuNavigation::Left,MenuNavigation::Right,MenuNavigation::Up,MenuNavigation::Down}){auto path=paths[i];path.append(nav);paths.append(path);}
        }
        for(const auto& c:connections)QObject::disconnect(c);
        for(auto* b:wanted)if(!reached.contains(b)){std::fprintf(stderr,"Unreachable %s control: %s (%s)\n",description,qPrintable(b->objectName()),qPrintable(b->text()));require(false,"device controls unreachable with arrows");}
        require(reached.size()==wanted.size(),"device navigation coverage mismatch");
        std::printf("PASS %s directional navigation: %d controls\n",description,int(reached.size()));
        pico->showDevices();
    };
    input->setBackgroundGamepadEnabled(true);bool navigationLeak=false;
    unsigned mask=0;QObject::connect(input,&InputManager::maskChanged,&window,[&](unsigned player,unsigned value){if(!player){mask=value;if(pico->workspaceNavigating()&&value)navigationLeak=true;}});
    // Horizontal input on the header stays on the header; confirming retains it.
    pico->navigate(MenuNavigation::Right);pico->confirm(true);pico->confirm(false);settle();
    require(child<QPushButton>(window,"picoPanelTab1")->isChecked(),"header right jumped out of tabs");
    pico->navigate(MenuNavigation::Right);pico->confirm(true);pico->confirm(false);settle();
    require(child<QPushButton>(window,"picoPanelTab2")->isChecked(),"header order changed after switch");
    pico->navigate(MenuNavigation::Left);pico->confirm(true);pico->confirm(false);settle();
    require(child<QPushButton>(window,"picoPanelTab1")->isChecked(),"header left jumped down");
    pico->showBook();settle();
    // Down/up returns to the active tab rather than an arbitrary nearby widget.
    pico->navigate(MenuNavigation::Down);pico->navigate(MenuNavigation::Up);pico->confirm(true);pico->confirm(false);
    require(pico->workspaceNavigating(),"header confirmation accidentally entered pen control");pico->showBook();settle();
    tap(Qt::Key_Down);require(mask==0,"panel navigation leaked into game");
    pico->navigate(MenuNavigation::Down);pico->navigate(MenuNavigation::Down);
    auto* zoom=child<QSlider>(window,"picoZoom");pico->navigate(MenuNavigation::Right);
    require(zoom->value()==125,"zoom not reachable in navigation order");
    pico->navigate(MenuNavigation::Left);require(zoom->value()==100,"zoom adjustment failed");
    auto mouseAt=[&](QWidget* target,QEvent::Type type,Qt::MouseButton button=Qt::NoButton,Qt::MouseButtons held=Qt::NoButton){
        const QPoint global=target->mapToGlobal(target->rect().center());
        QWidget* hit=panel->childAt(panel->mapFromGlobal(global));require(hit,"mouse hit missing on Pico panel");
        require(hit==target||target->isAncestorOf(hit),"focus overlay blocks native hit testing");
        QMouseEvent event(type,QPointF(hit->mapFromGlobal(global)),QPointF(global),button,held,Qt::NoModifier);QApplication::sendEvent(hit,&event);
    };
    auto click=[&](QWidget* target){mouseAt(target,QEvent::MouseMove);mouseAt(target,QEvent::MouseButtonPress,Qt::LeftButton,Qt::LeftButton);mouseAt(target,QEvent::MouseButtonRelease,Qt::LeftButton);settle();};
    auto* tabletTab=child<QPushButton>(window,"picoPanelTab1");
    mouseAt(tabletTab,QEvent::MouseMove);pico->confirm(true);pico->confirm(false);settle();
    require(tabletTab->isChecked(),"mouse hover could not take over keyboard-selected tab");
    for(int tab=0;tab<2;++tab) {
        click(child<QPushButton>(window,tab?"picoPanelTab1":"picoPanelTab0"));
        auto* surface=child<QWidget>(window,tab?"picoTabletSurface":"picoBookSurface");
        zoom->setValue(100);settle();const QSize originalSize=surface->size();
        click(surface);require(pico->workspacePenActive(),"click did not activate free pen");
        require(zoom->value()==100&&surface->size()==originalSize,"page/tablet shrank when clicked at minimum zoom");
        auto* returnButton=child<QPushButton>(window,"picoControlPen");click(returnButton);
        require(pico->workspaceNavigating(),"mouse return from pen failed");
        require(surface->size()==originalSize,"page/tablet size changed on return");
    }
    click(child<QPushButton>(window,"picoPanelTab0"));
    int movieMode=0;QObject::connect(&session,&EmulationSession::movieStatusChanged,&window,[&](int mode,const QString&,quint64,quint64,double){movieMode=mode;});
    const auto movie=QDir(dataPath).filePath("workspace.krm");session.startMovieRecording(movie);wait([&]{return movieMode==1;},"movie start");
    require(!window.findChild<QPushButton*>("picoChooseZone"),"obsolete zone stepping control remains");
    child<QPushButton>(window,"picoControlPen")->click();settle();
    pico->movePen(.017,-.023);press(*view,Qt::Key_Return);settle(120);
    require(mask&(1u<<8),"menu Confirm did not press pen");
    QKeyEvent confirmUp(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(view,&confirmUp);settle();
    tap(Qt::Key_Escape);require(pico->workspaceVisible()&&pico->workspaceNavigating(),"Back did not release free book cursor");
    next->click();wait([&]{return session.picoPage()==2;},"page not reaching running core");settle(100);
    child<QPushButton>(window,"picoControlPen")->click();settle();require(pico->workspacePenActive(),"pen focus");window.grab().save("build/pico-couch/pen-control.png");
    auto mapping=input->mapping(ConsoleProfile::Pico,0);mapping.setKeyboardBinding(8,0,Qt::Key_J);input->setMapping(ConsoleProfile::Pico,0,mapping);
    pico->movePen(.1,-.1);press(*view,Qt::Key_J);settle(150);require(mask&(1u<<8),"existing pen binding not honored");
    QKeyEvent up(QEvent::KeyRelease,Qt::Key_J,Qt::NoModifier);QApplication::sendEvent(view,&up);settle();require(!(mask&(1u<<8)),"pen binding stuck");
    int movements=0;double penDx=0,penDy=0;
    QObject::connect(input,&InputManager::picoPenMoved,&window,[&](double dx,double dy){++movements;penDx+=dx;penDy+=dy;});
    auto releaseKey=[&](int key,Qt::KeyboardModifiers modifiers=Qt::NoModifier){QKeyEvent e(QEvent::KeyRelease,key,modifiers);QApplication::sendEvent(view,&e);settle();};
    // No controller is present: the held menu key must move continuously without OS repeats.
    press(*view,Qt::Key_Left);settle(150);require(penDx<-.02&&movements>2&&mask==0,"keyboard menu direction did not move isolated pen");
    releaseKey(Qt::Key_Left);int stopped=movements;settle(100);require(movements==stopped,"released keyboard pen kept moving");
    auto menuMapping=input->menuMapping();input->assignMenuKey(menuMapping,7,Qt::Key_L,true);input->setMenuMapping({},menuMapping);
    // Deliberately overlap a gameplay binding. The panel owns its navigation key.
    mapping.setKeyboardBinding(0,0,Qt::Key_L);input->setMapping(ConsoleProfile::Pico,0,mapping);
    double startX=penDx;press(*view,Qt::Key_L);settle(120);require(penDx>startX+.02&&mask==0,"remapped menu key leaked or did not move");releaseKey(Qt::Key_L);
    stopped=movements;press(*view,Qt::Key_Right);settle(80);releaseKey(Qt::Key_Right);require(movements==stopped,"old menu key still moves pen");
    input->assignMenuKey(menuMapping,7,int(Qt::ControlModifier)|int(Qt::Key_L),true);input->setMenuMapping({},menuMapping);
    QKeyEvent chordDown(QEvent::KeyPress,Qt::Key_L,Qt::ControlModifier);QApplication::sendEvent(view,&chordDown);settle(100);
    require(movements>stopped,"menu chord did not move pen");releaseKey(Qt::Key_Control);stopped=movements;settle(100);
    require(movements==stopped,"modifier release left pen moving");releaseKey(Qt::Key_L);
    input->setMenuMapping({},InputManager::defaultMenuMapping());
    const int joyIndex=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,6,16,1);
    require(joyIndex>=0,"virtual pen controller");auto* joy=SDL_JoystickOpen(joyIndex);settle(200);

    SDL_JoystickSetVirtualAxis(joy,2,26000);settle(150);require(movements>2,"right stick did not move Pico pen");
    SDL_JoystickSetVirtualAxis(joy,2,0);settle();
    auto setDpadRight=[&](bool down){
        if(SDL_IsGameController(joyIndex))SDL_JoystickSetVirtualButton(joy,SDL_CONTROLLER_BUTTON_DPAD_RIGHT,down?1:0);
        else SDL_JoystickSetVirtualHat(joy,0,down?SDL_HAT_RIGHT:SDL_HAT_CENTERED);
    };
    startX=penDx;setDpadRight(true);settle(150);
    require(penDx>startX+.02&&mask==0,"menu D-pad did not move isolated pen");
    setDpadRight(false);settle();stopped=movements;settle(100);require(movements==stopped,"released D-pad kept moving pen");
    const QString penDevice=input->assignedDeviceKey(0);require(!penDevice.isEmpty(),"pen device assignment");
    menuMapping=input->menuMapping(penDevice);PadBinding direction;direction.kind=PadBinding::Button;direction.index=3;
    input->assignMenuPad(menuMapping,penDevice,5,direction,true);input->setMenuMapping(penDevice,menuMapping);
    mapping.setPadBinding(0,0,direction);input->setMapping(ConsoleProfile::Pico,0,mapping);
    double startY=penDy;SDL_JoystickSetVirtualButton(joy,3,1);settle(150);
    require(penDy>startY+.02&&mask==0,"remapped menu pad direction leaked or did not move");
    SDL_JoystickSetVirtualButton(joy,3,0);settle();
    input->setMenuMapping(penDevice,InputManager::defaultMenuMapping());
    SDL_JoystickSetVirtualButton(joy,0,1);settle(100);
    require((mask&(1u<<8))&&!(mask&1u),"menu Confirm did not exclusively press pen");
    SDL_JoystickSetVirtualButton(joy,1,1);settle(100);
    require(pico->workspaceNavigating()&&mask==0,"gamepad Back did not exit pen/release contact");
    SDL_JoystickSetVirtualButton(joy,0,0);SDL_JoystickSetVirtualButton(joy,1,0);settle();
    child<QPushButton>(window,"picoControlPen")->click();settle();
    menuMapping=input->menuMapping(penDevice);input->assignMenuKey(menuMapping,8,Qt::Key_K,true);
    input->setMenuMapping(penDevice,menuMapping);tap(Qt::Key_K);require(pico->workspaceNavigating(),"remapped keyboard Back did not exit pen");
    input->setMenuMapping(penDevice,InputManager::defaultMenuMapping());
    child<QPushButton>(window,"picoControlPen")->click();settle();

    // Leaving free control with a held direction must not resurrect it on re-entry.
    press(*view,Qt::Key_Up);settle(60);pico->returnToWorkspaceNavigation();settle();
    stopped=movements;settle(100);require(movements==stopped,"pen moved after returning to navigation");
    releaseKey(Qt::Key_Up);child<QPushButton>(window,"picoControlPen")->click();settle(100);
    require(movements==stopped,"old pen key survived routing change");

    session.stopMovie();wait([&]{return movieMode==0&&!session.movieFileOperationPending()&&QFileInfo::exists(movie);},"movie save");
    MovieTape tape;QString error;require(tape.load(movie,error),qPrintable(error));bool gotPage=false,gotPen=false,gotFreePen=false;int nearFrames=0;
    for(quint64 frame=0;frame<tape.size();++frame){MovieInput in;require(tape.inputAt(frame,in),"read Pico movie");gotPage|=in.pico[1]==2;gotPen|=(in.pico[2]&3)==3;gotFreePen|=(in.pico[2]&3)==3&&qFromLittleEndian<quint16>(in.pico.data()+4)>235&&qFromLittleEndian<quint16>(in.pico.data()+4)<250;if(in.pico[2]&2)++nearFrames;}
    require(gotPage&&gotPen&&gotFreePen&&nearFrames>5,"page/free pen absent from canonical recording");
    session.playMovie(movie);wait([&]{return movieMode==2;},"Pico playback start");settle(200);session.stopMovie();wait([&]{return movieMode==0;},"Pico playback stop");
    // One menu press returns from pen control directly to the panel.
    tap(Qt::Key_Escape);require(pico->workspaceNavigating()&&!menu->isVisible(),"pen exit did not return to panel");
    input->systemMenuRequested();settle();require(menu->isVisible()&&!pico->workspaceVisible(),"main menu did not suspend Pico workspace");
    const int before=movements;SDL_JoystickSetVirtualAxis(joy,2,26000);settle(120);require(movements==before,"pen moved through menu");SDL_JoystickSetVirtualAxis(joy,2,0);
    tap(Qt::Key_Escape);require(!menu->isVisible()&&pico->workspaceVisible(),"Pico workspace not restored");
    const auto devicesMovie=QDir(dataPath).filePath("devices.krm");session.startMovieRecording(devicesMovie);wait([&]{return movieMode==1;},"device movie start");
    pico->showDevices();require(pico->workspaceNavigating(),"device navigation");
    pico->setGame(hash,0x80000100u);pico->showDevices();settle();
    require(panelWidth->value()==50,"keyboard reset common width");
    verifyDeviceNavigation("keyboard");window.grab().save("build/pico-couch/keyboard.png");
    auto* hidePanels=child<QPushButton>(window,"picoHidePanels");
    require(hidePanels->mapTo(panel,QPoint(hidePanels->width(),0)).x()<=panel->width(),"header controls exceed panel width");
    auto* shift=child<QPushButton>(window,"picoKey12");shift->click();require(shift->isChecked(),"virtual shift latch");
    auto* key=child<QPushButton>(window,"picoKey1c");int releases=0;QObject::connect(key,&QPushButton::released,&window,[&]{++releases;});
    QMouseEvent down(QEvent::MouseButtonPress,QPointF(key->rect().center()),QPointF(key->mapToGlobal(key->rect().center())),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(key,&down);require(shift->isChecked(),"mouse navigation cleared virtual Shift");
    QMouseEvent release(QEvent::MouseButtonRelease,QPointF(key->rect().center()),QPointF(key->mapToGlobal(key->rect().center())),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(key,&release);
    pico->confirm(true);settle(120);require(key->isDown(),"controller did not hold virtual key");pico->setWorkspaceSuspended(true);require(!key->isDown()&&releases>=2,"virtual key stuck when closing panel");pico->setWorkspaceSuspended(false);
    pico->setGame(hash,0x80000000u|SPE_ACCESSORY_PHONE_KEYPAD13);pico->showDevices();settle();verifyDeviceNavigation("phone");window.grab().save("build/pico-couch/phone.png");
    require(child<QPushButton>(window,"picoAccessory0")->text()=="0", "phone numbering");
    auto* phoneKey=child<QPushButton>(window,"picoAccessory0");phoneKey->pressed();settle(100);phoneKey->released();settle();
    session.stopMovie();wait([&]{return movieMode==0&&!session.movieFileOperationPending()&&QFileInfo::exists(devicesMovie);},"device movie save");
    MovieTape deviceTape;require(deviceTape.load(devicesMovie,error),qPrintable(error));bool keyboardRecorded=false,phoneRecorded=false;
    for(quint64 frame=0;frame<deviceTape.size();++frame){MovieInput in;deviceTape.inputAt(frame,in);keyboardRecorded|=in.pico[17]==0x1c&&in.pico[20]==1&&in.pico[18]==0x12;phoneRecorded|=in.pico[8]&1;}
    require(keyboardRecorded&&phoneRecorded,"virtual keyboard/phone not recorded");
    // Free logical banks reflow; controller-shaped layouts retain their positions.
    auto* deviceRoot=child<QPushButton>(window,"picoDirection0")->parentWidget();
    QScrollArea* deviceScroll=nullptr;for(auto* area:panel->findChildren<QScrollArea*>())if(area->widget()==deviceRoot)deviceScroll=area;
    require(deviceScroll,"device scroll container missing");
    require(deviceScroll->horizontalScrollBarPolicy()==Qt::ScrollBarAlwaysOff&&deviceScroll->verticalScrollBarPolicy()==Qt::ScrollBarAlwaysOff,"native bars remain in Pico couch panels");
    for(auto profile:{SPE_ACCESSORY_BANK16_HIGH_FIRST,SPE_ACCESSORY_BANK16_LOW_FIRST,SPE_ACCESSORY_RHYTHM24}){
        pico->setGame(hash,0x80000000u|profile);pico->showDevices();panelWidth->setValue(40);settle();
        QSet<int> narrowRows;
        for(int i=0;i<24;++i){auto* button=child<QPushButton>(window,qPrintable(QString("picoAccessory%1").arg(i)));if(button->isVisibleTo(panel)){narrowRows.insert(button->y());require(button->parentWidget()->rect().contains(button->geometry()),"adaptive button clipped by its group");}}
        require(deviceScroll->horizontalScrollBar()->maximum()==0,"free buttons overflow narrow panel horizontally");
        panelWidth->setValue(75);settle();QSet<int> wideRows;
        for(int i=0;i<24;++i){auto* button=child<QPushButton>(window,qPrintable(QString("picoAccessory%1").arg(i)));if(button->isVisibleTo(panel))wideRows.insert(button->y());}
        require(wideRows.size()<narrowRows.size(),"free button bank did not reflow when widened");
    }
    pico->setGame(hash,0x80000000u|SPE_ACCESSORY_BANK16_HIGH_FIRST);panelWidth->setValue(40);pico->showDevices();settle();
    verifyDeviceNavigation("bank16");window.grab().save("build/pico-couch/adaptive-buttons.png");
    pico->setGame(hash,0x80000100u);pico->showDevices();settle();
    require(deviceScroll->horizontalScrollBar()->maximum()>0,"fixed keyboard unexpectedly reflowed");
    auto* leftKey=child<QPushButton>(window,"picoKey15");auto* rightKey=child<QPushButton>(window,"picoKey4d");
    require(leftKey->y()==rightKey->y()&&leftKey->x()<rightKey->x(),"fixed keyboard row order changed");
    panelWidth->setValue(50);settle();
    pico->setGame(hash,0x80000400u);pico->showDevices();settle();verifyDeviceNavigation("mouse");
    double mouseX=0;unsigned mouseButtons=0;
    QObject::connect(pico,&PicoWindows::mouseMotion,&window,[&](double dx,double){mouseX+=dx;});
    QObject::connect(pico,&PicoWindows::mouseButtonsChanged,&window,[&](unsigned bits){mouseButtons=bits;});
    child<QPushButton>(window,"picoControlMouse")->click();settle();require(pico->workspaceMouseActive(),"Pico mouse mode missing");pico->movePen(.1,0);require(mouseX==40,"Pico mouse relative routing");
    pico->showDevices();child<QPushButton>(window,"picoMouseButton0")->pressed();require(mouseButtons==1,"Pico mouse button");pico->cancelWorkspaceInput();require(mouseButtons==0,"Pico mouse release");
    pico->setGame(hash,0x80000800u);pico->showDevices();settle();verifyDeviceNavigation("voice");
    pico->showTablet();settle();window.grab().save("build/pico-couch/tablet.png");
    const int widgetCount=window.findChildren<QWidget*>().size();QElapsedTimer timing;timing.start();
    for(int i=0;i<100;++i){pico->showDevices();pico->showTablet();pico->showBook();}
    const double ms=timing.nsecsElapsed()/1e6;settle();require(window.findChildren<QWidget*>().size()==widgetCount,"workspace widgets accumulate");
    pico->setWorkspaceTheme(false);settle();window.grab().save("build/pico-couch/light.png");
    for(const QSize size:{QSize(1280,720),QSize(1280,800),QSize(1920,1080),QSize(3840,2160)}){window.resize(size);settle();require(panel->geometry().right()<view->width(),"panel exceeds viewport");}
    child<QPushButton>(window,"picoHidePanels")->click();settle();require(pico->workspaceWidth()==0,"hidden panel reserves space");
    pico->setWorkspaceTheme(true);
    child<QAction>(window,"gamepadModeAction")->trigger();settle();require(!pico->workspaceVisible(),"desktop left couch panel visible");
    auto* desktopBook=child<QDialog>(window,"picoDesktopBook");
    auto* desktopTablet=child<QDialog>(window,"picoDesktopTablet");
    auto* desktopDevices=child<QDialog>(window,"picoDesktopDevices");
    auto* modeAction=child<QAction>(window,"gamepadModeAction");
    const std::array<QDialog*,3> desktopWindows{desktopBook,desktopTablet,desktopDevices};
    const char* actions[]={"picoBookAction","picoTabletAction","picoDevicesAction"};
    for(int i=0;i<3;++i) {
        auto* dialog=desktopWindows[i];
        require(dialog->isWindow()&&!panel->isAncestorOf(dialog),"desktop Pico window embedded in couch tree");
        require(dialog->windowFlags().testFlag(Qt::WindowTitleHint)&&dialog->windowFlags().testFlag(Qt::WindowCloseButtonHint)&&!dialog->windowFlags().testFlag(Qt::FramelessWindowHint),"desktop Pico window lost title/close flags");
        require(dialog->palette().color(QPalette::Window)==window.palette().color(QPalette::Window),"couch palette leaked into desktop");
        auto* action=child<QAction>(window,actions[i]);
        if(!dialog->isVisible())action->trigger();
        require(dialog->isVisible(),"desktop menu did not show Pico window");
        action->trigger();require(!dialog->isVisible(),"desktop menu did not hide Pico window");
        action->trigger();require(dialog->isVisible(),"desktop menu did not reopen Pico window");
#ifdef Q_OS_WIN
        if(QGuiApplication::platformName()=="windows") {
            const auto style=GetWindowLongPtrW(reinterpret_cast<HWND>(dialog->winId()),GWL_STYLE);
            require((style&WS_CAPTION)==WS_CAPTION&&(style&WS_SYSMENU),"native Pico title bar missing");
        }
#endif
    }
    desktopBook->resize(650,480);desktopBook->move(30,40);desktopTablet->resize(520,370);desktopTablet->move(100,110);
    auto* desktopZones=desktopBook->findChild<QCheckBox*>();desktopZones->setChecked(false);
    desktopDevices->close();settle();
    const auto bookGeometry=desktopBook->geometry(),tabletGeometry=desktopTablet->geometry();
    const auto desktopFont=desktopBook->font();const auto desktopPalette=desktopBook->palette();
    const int bothTreesCount=window.findChildren<QWidget*>().size();
    for(int pass=0;pass<6;++pass) {
        modeAction->trigger();tap(Qt::Key_Escape);pico->showBook();settle();
        require(!desktopBook->isVisible()&&!desktopTablet->isVisible()&&!desktopDevices->isVisible(),"desktop windows visible in couch mode");
        require(child<QWidget>(*panel,"picoBookSurface")!=child<QWidget>(*desktopBook,"picoBookSurface"),"Pico presentations share surface");
        panelWidth->setValue(50+pass);zoom->setValue(150+pass*25);pico->setWorkspaceTheme(pass%2==0);pico->showDevices();settle();
        require(desktopBook->geometry()==bookGeometry&&desktopTablet->geometry()==tabletGeometry,"couch resized desktop Pico windows");
        require(desktopBook->font()==desktopFont&&desktopBook->palette()==desktopPalette&&!desktopZones->isChecked(),"couch changed desktop appearance/state");
        modeAction->trigger();settle();
        require(desktopBook->isVisible()&&desktopTablet->isVisible()&&!desktopDevices->isVisible(),"desktop visibility not restored");
        require(desktopBook->geometry()==bookGeometry&&desktopTablet->geometry()==tabletGeometry,"desktop geometry not restored");
        require(window.findChildren<QWidget*>().size()==bothTreesCount,"Pico presentation switches accumulate widgets");
    }
    modeAction->trigger();tap(Qt::Key_Escape);pico->showBook();settle();
    // Change the cartridge device profile while desktop widgets are inactive.
    pico->setGame(hash,0x80000000u|SPE_ACCESSORY_PHONE_KEYPAD13);settle();
    modeAction->trigger();settle();pico->showDevices();settle();
    require(child<QPushButton>(*desktopDevices,"picoAccessory12")->isVisible()&&child<QPushButton>(*desktopDevices,"picoAccessory12")->text()==Localization::text("Звонить"),"inactive desktop retained previous cartridge controls");
    require(!child<QComboBox>(*desktopDevices,"picoKeyboardLegends")->isVisible(),"inactive desktop retained keyboard from previous cartridge");
    modeAction->trigger();tap(Qt::Key_Escape);pico->showBook();settle();
    SDL_JoystickClose(joy);SDL_JoystickDetachVirtual(joyIndex);
    if(!qEnvironmentVariable("KEGA_PICO_COUCH_ROM").isEmpty()) {
        QString folderError;require(DataFolders::save(dataPath,{{"pico-zones",qEnvironmentVariable("KEGA_PICO_COUCH_ZONES")},{"pico-pages",qEnvironmentVariable("KEGA_PICO_COUCH_PAGES")}},folderError),qPrintable(folderError));
        window.resize(1280,800);window.openRom(qEnvironmentVariable("KEGA_PICO_COUCH_ROM"));settle(3000);pico->showBook();settle(1000);window.grab().save("build/pico-couch/real-game.png");
        pico->showDevices();settle();window.grab().save("build/pico-couch/real-devices.png");
        for(auto* b:panel->findChildren<QPushButton*>())if(b->isVisibleTo(panel)&&b->objectName().startsWith("picoAccessory"))
            require(b->parentWidget()->rect().contains(b->geometry()),"real cartridge button clipped");
    }
    session.closeGame();wait([&]{return !pico->active();},"Pico unload");require(!pico->workspaceVisible()&&pico->workspaceWidth()==0,"unload retained panel");
    require(!navigationLeak,"background gamepad leaked through panel navigation");
    require(!picoToggle->isVisible(),"Pico switch remained visible without a Pico game");
    for(int pass=0;pass<4;++pass){modeAction->trigger();settle();require(!pico->workspaceVisible(),"empty Pico presentation became visible");for(auto* dialog:desktopWindows)require(!dialog->isVisible(),"old desktop window reopened without Pico game");}
    std::printf("PASS Pico desktop/couch: separate native windows, menu toggles, retained geometry/style/visibility, device change, unload, bounded widget count %d\n",bothTreesCount);

    panelWidth->setValue(61);window.close();settings.sync();
    require(settings.value("ui/picoPanelWidth").toInt()==61,"panel width was not saved on exit");
    {
        EmulationSession restoredSession(corePath,dataPath);MainWindow restored(restoredSession,dataPath,true);
        require(restored.findChild<PicoWindows*>()->workspaceWidthPercent()==61,"panel width was not restored by a new window");
    }
    std::printf("PASS Pico workspace: page/pen movie (%llu frames), replay, menu directions/right stick, Confirm/Back, mouse takeover, stable zoom, rows, remaps/chords/releases, navigation isolation, resize/themes, 300 switches %.2f ms, %d widgets stable\n",(unsigned long long)tape.size(),ms,widgetCount);
    session.shutdown();
}

void testPicoWindowInput(const QString& corePath, const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("achievements/enabled", false);
    settings.sync();
    const QString path = QDir(dataPath).filePath("input-fixture.pco");
    QFile file(path);
    const auto rom = picoFixture();
    require(file.open(QIODevice::WriteOnly) && file.write(rom) == rom.size(), "Pico input fixture write");
    file.close();
    EmulationSession session(corePath, dataPath);
    MainWindow window(session, dataPath, true);
    window.show();
    auto* input = window.findChild<InputManager*>();
    auto* pico = window.findChild<PicoWindows*>();
    require(input && pico, "Pico input objects missing");
    unsigned mask = 0;
    QObject::connect(input, &InputManager::maskChanged, &window,
        [&](unsigned player, unsigned bits) { if (!player) mask = bits; });
    window.openRom(path);
    QElapsedTimer clock; clock.start();
    while ((!session.hasGame() || !pico->active()) && clock.elapsed() < 5000) {
        QApplication::processEvents(); QThread::msleep(2);
    }
    require(session.hasGame() && pico->active(), "Pico fixture did not load");
    const auto settle = [] {
        QElapsedTimer timer; timer.start();
        while (timer.elapsed() < 60) { QApplication::processEvents(); QThread::msleep(1); }
    };
    auto mapping = input->mapping(ConsoleProfile::Pico, 0);
    mapping.setKeyboardBinding(4, 0, Qt::Key_Up);
    input->setMapping(ConsoleProfile::Pico, 0, mapping);
    input->setBackgroundGamepadEnabled(true);
    pico->showDevices();
    int checked = 0;
    for (auto* dialog : window.findChildren<QDialog*>()) {
        if (!pico->ownsWindow(dialog)) continue;
        dialog->show(); dialog->activateWindow(); settle();
        require(QApplication::activeWindow() == dialog, "Pico test window did not activate");
        int clicks = 0;
        for (auto* button : dialog->findChildren<QPushButton*>()) {
            require(button->focusPolicy() == Qt::NoFocus, "Pico button accepts keyboard focus");
            QObject::connect(button, &QPushButton::clicked, dialog, [&] { ++clicks; });
        }
        press(*dialog, Qt::Key_Up);
        require(mask & (1u << 4), "Pico window blocked gameplay keyboard");
        QKeyEvent release(QEvent::KeyRelease, Qt::Key_Up, Qt::NoModifier);
        QApplication::sendEvent(dialog, &release);
        require(!(mask & (1u << 4)), "Pico window lost keyboard release");
        for (int key : {Qt::Key_Tab, Qt::Key_Return, Qt::Key_Space}) {
            press(*dialog, key);
            QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
            QApplication::sendEvent(dialog, &up);
        }
        require(!clicks, "Pico gameplay keys activated a widget");
        for (auto* button : dialog->findChildren<QPushButton*>()) QObject::disconnect(button, nullptr, dialog, nullptr);
        ++checked;
    }
    require(checked == 3, "not all Pico windows tested");
    pico->setGame(QCryptographicHash::hash(rom, QCryptographicHash::Sha256), 0x80000100u);
    pico->showDevices();
    QDialog* devices = nullptr;
    for (auto* candidate : window.findChildren<QDialog*>())
        if (pico->ownsWindow(candidate) && candidate->findChild<QCheckBox*>()) devices = candidate;
    require(devices, "Pico keyboard window missing");
    devices->activateWindow(); settle();
    press(*devices, Qt::Key_Up);
    require(mask & (1u << 4), "Pico pad key before keyboard capture");
    auto* physical = devices->findChild<QCheckBox*>();
    physical->setChecked(true);
    require(!(mask & (1u << 4)), "keyboard capture left a gameplay key held");
    press(*devices, Qt::Key_Up);
    require(!(mask & (1u << 4)), "accessory keyboard leaked into pad mapping");
    press(*devices, Qt::Key_Escape);
    require(!pico->keyboardInput(), "Escape did not release Pico keyboard capture");
    press(*devices, Qt::Key_Up);
    require(mask & (1u << 4), "pad mapping did not resume after keyboard capture");
    QDialog other(&window);
    QLineEdit edit(&other); other.show(); other.activateWindow(); edit.setFocus(); settle();
    press(edit, Qt::Key_Up);
    require(!(mask & (1u << 4)), "non-Pico window forwarded keyboard gameplay input");
    QKeyEvent letter(QEvent::KeyPress, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
    QApplication::sendEvent(&edit, &letter);
    require(edit.text() == "a", "non-Pico window lost normal keyboard editing");
    other.close();
    session.closeGame(); settle();
}

void testControlsSystem(const QString& corePath, const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath(QStringLiteral("settings.ini")), QSettings::IniFormat);
    settings.setValue(QStringLiteral("achievements/enabled"), false);
    settings.sync();

    QByteArray z80(32768, char(0));
    const auto program = QByteArray::fromHex("f331f0df2100c03418fd");
    z80.replace(0, program.size(), program);
    z80.replace(0x7ff0, 8, "TMR SEGA");
    z80[0x7fff] = char(0x4c);
    QByteArray gg = z80;
    gg[0x7fff] = char(0x6c);
    QByteArray sg = z80;
    sg.replace(0x7ff0, 8, QByteArray(8, char(0)));
    const auto writeRom = [&](const QString& name, const QByteArray& bytes) {
        const QString path = QDir(dataPath).filePath(name);
        QFile file(path);
        require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(),
                "controls system ROM fixture write failed");
        return path;
    };
    const QString smsPath = writeRom(QStringLiteral("master.sms"), z80);
    const QString ggPath = writeRom(QStringLiteral("handheld.gg"), gg);
    const QString sgPath = writeRom(QStringLiteral("early.sg"), sg);

    EmulationSession session(corePath, dataPath);
    MainWindow window(session, dataPath, true);
    window.show();
    QApplication::processEvents();
    auto* input = window.findChild<InputManager*>();
    require(input, "controls system input manager unavailable");
    int loaded = 0, closed = 0, errors = 0;
    QObject::connect(&session, &EmulationSession::gameLoaded, &window,
                     [&](const QString&, double, const QString&, ConsoleProfile) { ++loaded; });
    QObject::connect(&session, &EmulationSession::gameClosed, &window, [&] { ++closed; });
    QObject::connect(&session, &EmulationSession::errorOccurred, &window,
                     [&](const QString& message) {
        ++errors;
        std::fprintf(stderr, "%s\n", qPrintable(message));
    });
    const auto waitFor = [&](const std::function<bool()>& predicate, const char* message) {
        QElapsedTimer timer;
        timer.start();
        while (!predicate() && timer.elapsed() < 5000) {
            QApplication::processEvents();
            QThread::msleep(2);
        }
        require(predicate(), message);
    };
    const auto inspect = [&](ConsoleProfile expected, int expectedPlayer,
                             int selectPlayer, int selectProfile) {
        bool inspected = false;
        QString failure;
        QTimer::singleShot(0, &window, [&] {
            auto* dialog = window.findChild<QDialog*>(QStringLiteral("emulatorSettingsDialog"));
            auto* navigation = dialog ? dialog->findChild<QListWidget*>(QStringLiteral("settingsNavigation")) : nullptr;
            if (!navigation) {
                failure = QStringLiteral("controls system settings dialog missing");
            } else {
                navigation->setCurrentRow(7);
                QApplication::processEvents();
                auto* profile = dialog->findChild<QComboBox*>(QStringLiteral("profileBox"));
                auto* player = dialog->findChild<QComboBox*>(QStringLiteral("playerBox"));
                if (!profile || !player) {
                    failure = QStringLiteral("controls system selector missing");
                } else if (profile->currentData().toInt() != int(expected) ||
                           player->currentData().toInt() != expectedPlayer) {
                    failure = QStringLiteral("controls opened on wrong system or port");
                } else {
                    if (selectPlayer >= 0) {
                        const int index = player->findData(selectPlayer);
                        if (index < 0) failure = QStringLiteral("remembered port unavailable");
                        else player->setCurrentIndex(index);
                    }
                    if (selectProfile >= 0) {
                        const int index = profile->findData(selectProfile);
                        if (index < 0) failure = QStringLiteral("manual system unavailable");
                        else profile->setCurrentIndex(index);
                    }
                }
            }
            inspected = true;
            if (dialog) dialog->reject();
            else if (auto* active = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                active->reject();
        });
        child<QAction>(window, "emulatorSettingsAction")->trigger();
        require(inspected && failure.isEmpty(), qPrintable(failure));
    };
    const auto open = [&](const QString& path, int expectedCount, ConsoleProfile expected) {
        window.openRom(path);
        waitFor([&] { return loaded == expectedCount || errors; },
                "controls system ROM load timed out");
        require(errors == 0 && input->profile() == expected,
                "loaded ROM selected wrong input system");
    };

    inspect(ConsoleProfile::MegaDrive, 0, -1, -1);
    open(smsPath, 1, ConsoleProfile::MasterSystem);
    {
        const int primary = int(Qt::ControlModifier) | int(Qt::ShiftModifier) | Qt::Key_K;
        const int alternate = Qt::Key_F12;
        input->setCommandKeyBindings({{FastForwardCommand, {primary, alternate}},
                                      {RewindCommand, {Qt::Key_F11}}});
        const QString primaryText = QKeySequence(primary).toString(QKeySequence::NativeText);
        const auto actions = window.findChildren<QAction*>();
        require(std::any_of(actions.cbegin(), actions.cend(), [&](const QAction* action) {
            return action->text().section(QLatin1Char('\t'), 1) == primaryText;
        }), "menu did not show the primary shortcut alone");
        auto* view = window.findChild<GameView*>();
        require(view, "running game view is missing");
        window.activateWindow();
        view->setFocus();
        QApplication::processEvents();
        require(window.isActiveWindow() && view->hasFocus(),
                "running game view did not receive keyboard focus");
        const auto release = [&](int key, Qt::KeyboardModifiers modifiers) {
            QKeyEvent event(QEvent::KeyRelease, key, modifiers);
            QApplication::sendEvent(view, &event);
        };
        press(*view, Qt::Key_Return, Qt::AltModifier);
        require(window.isFullScreen(), "Alt+Enter did not enter fullscreen");
        release(Qt::Key_Return, Qt::AltModifier);
        press(*view, Qt::Key_Return, Qt::AltModifier);
        require(!window.isFullScreen(), "Alt+Enter did not leave fullscreen");
        release(Qt::Key_Return, Qt::AltModifier);
        window.activateWindow();
        view->setFocus();
        QApplication::processEvents();
        const auto pressChord = [&] {
            press(*view, Qt::Key_Control, Qt::ControlModifier);
            press(*view, Qt::Key_Shift, Qt::ControlModifier | Qt::ShiftModifier);
            require(!view->fastForwardActive(), "modifier alone triggered held command");
            press(*view, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
            require(view->fastForwardActive(), "Ctrl+Shift+K did not hold fast forward");
        };
        pressChord();
        release(Qt::Key_Shift, Qt::ControlModifier);
        require(!view->fastForwardActive(),
                "held command stayed active after its modifier was released first");
        release(Qt::Key_K, Qt::ControlModifier);
        release(Qt::Key_Control, Qt::NoModifier);
        pressChord();
        release(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        require(!view->fastForwardActive(),
                "held command stayed active after its primary key was released");
        release(Qt::Key_Shift, Qt::ControlModifier);
        release(Qt::Key_Control, Qt::NoModifier);

        press(*view, alternate);
        require(view->fastForwardActive(), "secondary shortcut did not start fast forward");
        press(*view, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        release(alternate, Qt::ControlModifier | Qt::ShiftModifier);
        require(view->fastForwardActive(), "releasing one shortcut stopped the other");
        release(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        require(!view->fastForwardActive(), "releasing both shortcuts left fast forward active");

        // Opening the menu must preserve its latch so the next click can turn it off.
        for (const char* name : {"fastForwardAction", "rewindAction"}) {
            auto* action = child<QAction>(window, name);
            QMenu* menu = nullptr;
            for (auto* candidate : window.findChildren<QMenu*>())
                if (candidate->actions().contains(action)) { menu = candidate; break; }
            require(menu && action->isEnabled(), "held command menu unavailable");
            action->trigger();
            require(action->isChecked(), "menu did not latch held command");
            menu->popup(window.mapToGlobal(QPoint(20, 40)));
            QApplication::processEvents();
            require(action->isChecked(), "opening menu cleared held command latch");
            action->trigger();
            require(!action->isChecked(), "second menu click did not disable command");
            menu->hide();
            window.activateWindow();
            view->setFocus();
            QApplication::processEvents();

            const int command = action == child<QAction>(window, "fastForwardAction")
                ? FastForwardCommand : RewindCommand;
            const int key = command == FastForwardCommand ? alternate : Qt::Key_F11;
            action->trigger();
            press(*view, key);
            require(!action->isChecked(), "keyboard hold did not take over menu latch");
            release(key, Qt::NoModifier);
            if (command == FastForwardCommand)
                require(!view->fastForwardActive(), "keyboard release left menu acceleration active");
            action->trigger();
            input->commandChanged(command, true);
            require(!action->isChecked(), "gamepad hold did not take over menu latch");
            input->commandChanged(command, false);
            if (command == FastForwardCommand)
                require(!view->fastForwardActive(), "gamepad release left menu acceleration active");
        }
        auto* fast = child<QAction>(window, "fastForwardAction");
        auto* rewind = child<QAction>(window, "rewindAction");
        bool rewinding = false;
        const auto rewindConnection = QObject::connect(&session, &EmulationSession::rewindingChanged,
            &window, [&](bool active) { rewinding = active; });
        for (int latest : {FastForwardCommand, RewindCommand}) {
            auto* oldAction = latest == FastForwardCommand ? rewind : fast;
            auto* newAction = latest == FastForwardCommand ? fast : rewind;
            oldAction->trigger();
            newAction->trigger();
            require(newAction->isChecked() && !oldAction->isChecked(),
                    "latest menu mode did not uncheck the opposite mode");
            require(view->fastForwardActive() == (latest == FastForwardCommand),
                    "menu modes disagreed with acceleration status");
            newAction->trigger();

            oldAction->trigger();
            const int key = latest == FastForwardCommand ? alternate : Qt::Key_F11;
            press(*view, key);
            require(!oldAction->isChecked(), "keyboard did not cancel opposite menu latch");
            release(key, Qt::NoModifier);
            require(!view->fastForwardActive(), "cancelled menu acceleration revived on release");

            oldAction->trigger();
            input->commandChanged(latest, true);
            require(!oldAction->isChecked(), "gamepad did not cancel opposite menu latch");
            input->commandChanged(latest, false);
            require(!view->fastForwardActive(), "cancelled menu acceleration revived after gamepad release");
        }
        // Cross-source holds: the last activation wins in either direction.
        press(*view, alternate);
        input->commandChanged(RewindCommand, true);
        require(!view->fastForwardActive(), "gamepad rewind left keyboard acceleration active");
        waitFor([&] { return rewinding; }, "gamepad rewind did not reach the running core");
        input->commandChanged(RewindCommand, false);
        waitFor([&] { return !rewinding; }, "released rewind did not stop");
        require(!view->fastForwardActive(), "preempted keyboard hold revived");
        // Its second binding must work even while the cancelled key is still down.
        press(*view, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
        require(view->fastForwardActive(), "cancelled hold blocked a fresh alternate binding");
        release(alternate, Qt::ControlModifier | Qt::ShiftModifier);
        require(view->fastForwardActive(), "cancelled key release stopped the fresh binding");
        release(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);

        press(*view, Qt::Key_F11);
        waitFor([&] { return rewinding; }, "keyboard rewind did not reach the running core");
        input->commandChanged(FastForwardCommand, true);
        require(view->fastForwardActive(), "gamepad acceleration did not supersede keyboard rewind");
        waitFor([&] { return !rewinding; }, "superseded rewind stayed active in the core");
        input->commandChanged(FastForwardCommand, false);
        require(!view->fastForwardActive(), "released gamepad acceleration stayed active");
        release(Qt::Key_F11, Qt::NoModifier);
        QObject::disconnect(rewindConnection);
    }
    for (int key : {Qt::Key_F5, Qt::Key_F8}) {
        bool correctPicker = false;
        QTimer dismiss;
        dismiss.setSingleShot(true);
        QObject::connect(&dismiss, &QTimer::timeout, &window, [&] {
            if (auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget())) {
                correctPicker = picker->acceptMode() == (key == Qt::Key_F5
                    ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
                picker->reject();
            }
        });
        window.activateWindow();
        QApplication::processEvents();
        dismiss.start(0);
        press(window, key, Qt::ShiftModifier);
        require(correctPicker, "shifted quick-state key did not open the matching file picker");
    }

    inspect(ConsoleProfile::MasterSystem, 0, 1, -1);
    open(ggPath, 2, ConsoleProfile::GameGear);
    inspect(ConsoleProfile::GameGear, 0, -1, int(ConsoleProfile::MegaDrive));
    inspect(ConsoleProfile::GameGear, 0, -1, -1);
    open(sgPath, 3, ConsoleProfile::SG1000);
    inspect(ConsoleProfile::SG1000, 0, -1, -1);
    open(smsPath, 4, ConsoleProfile::MasterSystem);
    inspect(ConsoleProfile::MasterSystem, 1, -1, -1);
    session.closeGame();
    waitFor([&] { return closed == 1 || errors; }, "controls system close timed out");
    require(errors == 0, "controls system close failed");
    inspect(ConsoleProfile::MegaDrive, 0, -1, -1);
    session.shutdown();
}

void testControlsLayout(MainWindow& window) {
    VirtualControlsPad pad;
    auto* input = window.findChild<InputManager*>();
    require(input != nullptr, "window input manager is missing");
    input->poll();
    QString failure;
    bool inspected = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("emulatorSettingsDialog"));
        if (!dialog) {
            failure = QStringLiteral("settings dialog did not open");
            if (auto* active = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                active->reject();
            inspected = true;
            return;
        }
        const auto check = [&](bool okay, const QString& message) {
            if (!okay && failure.isEmpty()) failure = message;
        };
        check(!(dialog->windowFlags() & Qt::WindowMinMaxButtonsHint) &&
              dialog->windowFlags().testFlag(Qt::WindowCloseButtonHint),
              QStringLiteral("settings title-bar actions are incorrect"));
#ifdef Q_OS_WIN
        if (QGuiApplication::platformName() == QLatin1String("windows")) {
            const auto style = GetWindowLongPtrW(reinterpret_cast<HWND>(dialog->winId()), GWL_STYLE);
            check(!(style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)) && (style & WS_THICKFRAME),
                  QStringLiteral("native settings title-bar buttons or resize border are incorrect"));
        }
#endif
        const auto finish = [&] { inspected = true; dialog->reject(); };
        auto* navigation = dialog->findChild<QListWidget*>(QStringLiteral("settingsNavigation"));
        if (!navigation) { check(false, QStringLiteral("settings navigation missing")); finish(); return; }
        check(navigation->count()==11&&!dialog->findChild<QWidget*>("packsSettingsPage"),QStringLiteral("Packs page missing or eagerly created"));
        navigation->setCurrentRow(10);QApplication::processEvents();
        check(dialog->findChild<QWidget*>("packsSettingsPage")&&dialog->findChild<QTreeWidget*>("installedPacks"),QStringLiteral("Packs navigation did not create its page"));
        navigation->setCurrentRow(7);
        QApplication::processEvents();
        auto* viewport = dialog->findChild<QScrollArea*>(QStringLiteral("controlsPageViewport"));
        auto* profile = dialog->findChild<QComboBox*>(QStringLiteral("profileBox"));
        auto* player = dialog->findChild<QComboBox*>(QStringLiteral("playerBox"));
        auto* type = dialog->findChild<QComboBox*>(QStringLiteral("deviceTypeBox"));
        auto* tabs = dialog->findChild<QTabBar*>(QStringLiteral("mappingTabs"));
        auto* adapter = dialog->findChild<QComboBox*>(QStringLiteral("adapterBox"));
        auto* controls = dialog->findChild<ControlsPage*>();
        auto* diagram = dialog->findChild<ControllerDiagram*>();
        auto* gameTable = dialog->findChild<QTableWidget*>(QStringLiteral("gameMappingTable"));
        auto* commandTable = dialog->findChild<QTableWidget*>(QStringLiteral("commandMappingTable"));
        auto* buttons = dialog->findChild<QDialogButtonBox*>(QStringLiteral("settingsButtons"));
        auto* error = dialog->findChild<QLabel*>(QStringLiteral("settingsValidationError"));
        if (!viewport || !profile || !player || !type || !tabs || !adapter || !controls ||
            !diagram || !gameTable || !commandTable || !buttons || !error) {
            check(false, QStringLiteral("Controls page or settings footer is missing"));
            finish();
            return;
        }
        // Offscreen's virtual screen may be smaller than the normal desktop.
        // Measure the real page at the dialog's intended default 1100×720.
        dialog->resize(1100, 720);
        QApplication::processEvents();
        check(dialog->size() == QSize(1100, 720),
              QStringLiteral("standard settings geometry was not applied"));
        const auto outerFits = [&](const QString& kind) {
            QApplication::processEvents();
            check(viewport->verticalScrollBar()->maximum() == 0 &&
                  viewport->horizontalScrollBar()->maximum() == 0,
                  QStringLiteral("Controls page scrolls for %1").arg(kind));
        };
        const auto choose = [&](QComboBox* box, int value, const QString& label) {
            const int index = box->findData(value);
            check(index >= 0, QStringLiteral("%1 option is missing").arg(label));
            if (index >= 0) box->setCurrentIndex(index);
            QApplication::processEvents();
        };
        outerFits(QStringLiteral("default six-button pad"));
        check(tabs->count() == 4 && tabs->currentIndex() == 0,
              QStringLiteral("port and command tabs are missing"));
        check(gameTable && gameTable->verticalScrollBar()->maximum() == 0,
              QStringLiteral("default six-button pad button table scrolls"));

        const auto rowFor = [](QTableWidget* table, int target) {
            for (int row = 0; row < table->rowCount(); ++row)
                if (table->item(row, 0)->data(Qt::UserRole).toInt() == target) return row;
            return -1;
        };
        const auto clickCell = [&](QTableWidget* table, int row, int column,
                                   Qt::MouseButton button, bool doubleClick = false) {
            auto* item = table->item(row, column);
            check(item != nullptr, QStringLiteral("mapping cell is missing"));
            if (!item) return;
            table->scrollToItem(item);
            QApplication::processEvents();
            const QRect rect = table->visualItemRect(item);
            auto* view = table->viewport();
            const QPoint point = rect.center();
            check(rect.isValid() && view->rect().contains(point),
                  QStringLiteral("mapping cell is outside its viewport"));
            if (!rect.isValid() || !view->rect().contains(point)) return;
            const auto sendMouse = [&](QEvent::Type type, Qt::MouseButtons held) {
                QMouseEvent event(type, point, view->mapToGlobal(point),
                                  button, held, Qt::NoModifier);
                QApplication::sendEvent(view, &event);
            };
            sendMouse(QEvent::MouseButtonPress, button);
            sendMouse(QEvent::MouseButtonRelease, Qt::NoButton);
            if (doubleClick) {
                sendMouse(QEvent::MouseButtonDblClick, button);
                sendMouse(QEvent::MouseButtonRelease, Qt::NoButton);
            }
            QApplication::processEvents();
        };
        const auto sendKey = [&](int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            press(*controls, key, modifiers);
            QKeyEvent release(QEvent::KeyRelease, key, modifiers);
            QApplication::sendEvent(controls, &release);
        };
        // A manual capture matching Auto must become an explicit physical binding.
        const int autoRow = rowFor(gameTable, 0);
        check(autoRow >= 0, QStringLiteral("automatic gameplay row missing"));
        if (autoRow >= 0) {
            check(gameTable->item(autoRow, 2)->text() ==
                  Localization::text(QStringLiteral("Авто (%1)")).arg(InputManager::bindingName({PadBinding::Button, 0, 0})),
                  QStringLiteral("automatic gameplay binding does not identify its physical button"));
            QComboBox* device = nullptr;
            for (auto* box : controls->findChildren<QComboBox*>())
                if (box->findData(QStringLiteral("auto")) >= 0 && box->findData(QStringLiteral("none")) >= 0)
                    device = box;
            check(device && device->currentText().contains(input->devices().first().name),
                  QStringLiteral("automatic device does not identify its selected controller"));
            if (device) {
                device->setCurrentIndex(device->findData(QStringLiteral("none")));
                check(gameTable->item(autoRow, 2)->text() == Localization::text(QStringLiteral("Авто (%1)"))
                      .arg(Localization::text(QStringLiteral("Без геймпада"))),
                      QStringLiteral("automatic binding kept its old device label"));
                device->setCurrentIndex(device->findData(QStringLiteral("auto")));
            }
            clickCell(gameTable, autoRow, 2, Qt::LeftButton, true);
            pad.button(0, true); input->poll();
            pad.button(0, false); input->poll();
            check(gameTable->item(autoRow, 2)->text() == InputManager::bindingName({PadBinding::Button, 0, 0}),
                  QStringLiteral("manual capture matching Auto did not show the chosen button"));
        }
        const int first = rowFor(gameTable, 0);
        const int second = rowFor(gameTable, 1);
        check(first >= 0 && second >= 0, QStringLiteral("gameplay targets are missing"));
        if (first >= 0 && second >= 0) {
            auto* oldKey = gameTable->item(first, 1);
            auto* newKey = gameTable->item(second, 1);
            const QString previous = newKey->text();
            clickCell(gameTable, second, 1, Qt::LeftButton);
            sendKey(Qt::Key_X);
            check(newKey->text() == previous && oldKey->text() == QStringLiteral("X"),
                  QStringLiteral("one left click armed keyboard capture"));
            clickCell(gameTable, second, 1, Qt::RightButton, true);
            sendKey(Qt::Key_X);
            check(newKey->text() == previous && !input->capturing(),
                  QStringLiteral("right double-click armed keyboard capture"));
            clickCell(gameTable, second, 1, Qt::LeftButton, true);
            const QString oldPad = gameTable->item(second, 2)->text();
            pad.button(10, true); input->poll();
            pad.button(10, false); input->poll();
            check(newKey->text() == previous && gameTable->item(second, 2)->text() == oldPad,
                  QStringLiteral("keyboard-only capture accepted gamepad input"));
            sendKey(Qt::Key_X);
            check(oldKey->text() == QStringLiteral("—") &&
                  newKey->text() == (previous == QStringLiteral("—") ? QStringLiteral("X") : previous + QStringLiteral(" / X")),
                  QStringLiteral("new keyboard binding did not preserve its alternative or clear the previous target"));
            for (int key : {Qt::Key_Q, Qt::Key_E}) {
                clickCell(gameTable, second, 1, Qt::LeftButton, true);
                sendKey(key);
            }
            check(newKey->text() == QStringLiteral("Q / E"),
                  QStringLiteral("third keyboard binding did not evict the oldest alternative"));
            clickCell(gameTable, second, 1, Qt::LeftButton, true);
            sendKey(Qt::Key_Q);
            check(newKey->text() == QStringLiteral("Q / E"),
                  QStringLiteral("duplicate keyboard binding changed alternative order"));
            clickCell(gameTable, second, 1, Qt::MiddleButton);
            clickCell(gameTable, second, 1, Qt::LeftButton, true);
            sendKey(Qt::Key_X);
        }

        tabs->setCurrentIndex(tabs->count() - 2);
        QApplication::processEvents();
        const int pauseRow = rowFor(commandTable, PauseCommand);
        const int fastRow = rowFor(commandTable, FastForwardCommand);
        const int fullscreenRow = rowFor(commandTable, FullscreenCommand);
        const int hardResetRow = rowFor(commandTable, HardResetCommand);
        check(pauseRow >= 0 && fastRow >= 0 && fullscreenRow >= 0 && hardResetRow >= 0,
              QStringLiteral("keyboard command rows are missing"));
        if (first >= 0 && second >= 0 && pauseRow >= 0 && fastRow >= 0 &&
            fullscreenRow >= 0 && hardResetRow >= 0) {
            auto* pauseKey = commandTable->item(pauseRow, 1);
            const QString originalPause = pauseKey->text();
            auto* commandView = commandTable->viewport();
            clickCell(commandTable, pauseRow, 1, Qt::LeftButton);
            sendKey(Qt::Key_X);
            check(!input->capturing() && pauseKey->text() == originalPause,
                  QStringLiteral("one command click armed keyboard capture"));
            clickCell(commandTable, pauseRow, 1, Qt::RightButton, true);
            sendKey(Qt::Key_X);
            check(!input->capturing() && pauseKey->text() == originalPause,
                  QStringLiteral("right command double-click armed capture"));

            const auto waitingColor = [&](int row, int column) {
                commandTable->scrollToItem(commandTable->item(row, column));
                QApplication::processEvents();
                const QRect cell = commandTable->visualItemRect(commandTable->item(row, column));
                const QImage sample = commandView->grab(
                    QRect(cell.right() - 8, cell.center().y(), 2, 2)).toImage();
                const QColor color = sample.pixelColor(0, 0);
                return color.red() > color.green() + 60 && color.red() > color.blue() + 60;
            };
            clickCell(commandTable, pauseRow, 2, Qt::LeftButton, true);
            check(waitingColor(pauseRow, 2) && !waitingColor(pauseRow, 1),
                  QStringLiteral("waiting gamepad cell not visibly distinguished from keyboard"));
            sendKey(Qt::Key_Z);
            check(waitingColor(pauseRow, 2) && pauseKey->text() == originalPause,
                  QStringLiteral("gamepad-only capture accepted a keyboard key"));
            pad.button(11, true); input->poll();
            pad.button(11, false); input->poll();
            check(commandTable->item(pauseRow, 2)->text() != QStringLiteral("—"),
                  QStringLiteral("gamepad-only capture rejected gamepad input"));
            clickCell(commandTable, pauseRow, 2, Qt::MiddleButton);
            check(commandTable->item(pauseRow, 2)->text() == QStringLiteral("—") &&
                  !input->capturing(),
                  QStringLiteral("middle click did not clear command gamepad binding"));

            clickCell(commandTable, pauseRow, 1, Qt::LeftButton, true);
            sendKey(Qt::Key_Q);
            for (int button : {10, 11}) {
                clickCell(commandTable, pauseRow, 2, Qt::LeftButton, true);
                pad.button(button, true); input->poll();
                pad.button(button, false); input->poll();
            }
            const QString padBeforeKeyboardSequence = commandTable->item(pauseRow, 2)->text();
            clickCell(commandTable, pauseRow, 1, Qt::LeftButton);
            child<QPushButton>(*controls, "assignSequence")->click();
            check(waitingColor(pauseRow, 1) && !waitingColor(pauseRow, 2),
                  QStringLiteral("sequence ignored selected keyboard source"));
            pad.button(11, true); input->poll();
            pad.button(11, false); input->poll();
            check(waitingColor(pauseRow, 1),
                  QStringLiteral("keyboard sequence accepted gamepad input"));
            sendKey(Qt::Key_P);
            QApplication::processEvents();
            check(!waitingColor(pauseRow, 1) && waitingColor(fastRow, 1),
                  QStringLiteral("keyboard sequence did not advance to its next row"));
            check(pauseKey->text() == QStringLiteral("P") &&
                  commandTable->item(pauseRow, 2)->text() == padBeforeKeyboardSequence,
                  QStringLiteral("keyboard sequence did not replace only the accepted source alternatives"));
            controls->cancelCapture();

            clickCell(commandTable, pauseRow, 2, Qt::LeftButton);
            child<QPushButton>(*controls, "assignSequence")->click();
            check(waitingColor(pauseRow, 2) && !waitingColor(pauseRow, 1),
                  QStringLiteral("sequence ignored selected gamepad source"));
            sendKey(Qt::Key_Z);
            check(waitingColor(pauseRow, 2),
                  QStringLiteral("gamepad sequence accepted keyboard input"));
            pad.button(11, true); input->poll();
            pad.button(11, false); input->poll();
            QApplication::processEvents();
            check(!waitingColor(pauseRow, 2) && waitingColor(fastRow, 2),
                  QStringLiteral("gamepad sequence did not advance to its next row"));
            check(commandTable->item(pauseRow, 2)->text() == InputManager::bindingName(PadBinding{PadBinding::Button, 11, 0}) &&
                  pauseKey->text() == QStringLiteral("P"),
                  QStringLiteral("gamepad sequence did not replace only the accepted source alternatives"));
            controls->cancelCapture();
            clickCell(commandTable, pauseRow, 2, Qt::MiddleButton);

            const auto captureCommand = [&](int row, int key, Qt::KeyboardModifiers modifiers) {
                clickCell(commandTable, row, 1, Qt::LeftButton, true);
                sendKey(key, modifiers);
            };
            captureCommand(pauseRow, Qt::Key_X, Qt::NoModifier);
            check(pauseKey->text() == QStringLiteral("P / X") &&
                  gameTable->item(second, 1)->text() == QStringLiteral("—"),
                  QStringLiteral("command keyboard assignment did not take gameplay X"));
            captureCommand(fastRow, Qt::Key_X, Qt::NoModifier);
            check(pauseKey->text() == QStringLiteral("P") &&
                  commandTable->item(fastRow, 1)->text() == QStringLiteral("Tab / X"),
                  QStringLiteral("new command keyboard assignment did not clear previous hotkey"));

            tabs->setCurrentIndex(0);
            QApplication::processEvents();
            clickCell(gameTable, second, 1, Qt::LeftButton, true);
            sendKey(Qt::Key_X);
            check(gameTable->item(second, 1)->text() == QStringLiteral("X") &&
                  commandTable->item(fastRow, 1)->text() == QStringLiteral("Tab"),
                  QStringLiteral("gameplay keyboard assignment did not preserve the other command hotkey"));
            clickCell(gameTable, second, 1, Qt::MiddleButton);
            check(gameTable->item(second, 1)->text() == QStringLiteral("—"),
                  QStringLiteral("middle click did not clear gameplay keyboard binding"));

            tabs->setCurrentIndex(tabs->count() - 2);
            QApplication::processEvents();
            clickCell(commandTable, fastRow, 1, Qt::MiddleButton, true);
            sendKey(Qt::Key_Q);
            check(!input->capturing() &&
                  commandTable->item(fastRow, 1)->text() == QStringLiteral("—"),
                  QStringLiteral("middle double-click armed command capture"));
            captureCommand(fullscreenRow, Qt::Key_Return, Qt::AltModifier);
            check(commandTable->item(fullscreenRow, 1)->text() ==
                  QKeySequence(int(Qt::AltModifier) | Qt::Key_Return).toString(QKeySequence::NativeText),
                  QStringLiteral("Alt+Enter command chord was not captured"));
            captureCommand(hardResetRow, Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
            check(commandTable->item(hardResetRow, 1)->text() ==
                  QKeySequence(int(Qt::ControlModifier) | int(Qt::ShiftModifier) | Qt::Key_R).toString(QKeySequence::NativeText) +
                  QStringLiteral(" / ") + QKeySequence(int(Qt::ControlModifier) | int(Qt::ShiftModifier) |
                               Qt::Key_K).toString(QKeySequence::NativeText),
                  QStringLiteral("Ctrl+Shift+key command chord did not preserve its alternative"));
            clickCell(commandTable, hardResetRow, 1, Qt::MiddleButton);
            check(commandTable->item(hardResetRow, 1)->text() == QStringLiteral("—"),
                  QStringLiteral("middle click did not clear command keyboard binding"));
            clickCell(commandTable, hardResetRow, 0, Qt::LeftButton, true);
            sendKey(Qt::Key_K, Qt::ControlModifier | Qt::ShiftModifier);
            check(commandTable->item(hardResetRow, 1)->text() ==
                  QKeySequence(int(Qt::ControlModifier) | int(Qt::ShiftModifier) |
                               Qt::Key_K).toString(QKeySequence::NativeText),
                  QStringLiteral("generic command name cell rejected keyboard input"));
        }

        tabs->setCurrentIndex(1);
        QApplication::processEvents();
        check(player->currentData().toInt() == 1, QStringLiteral("second port tab did not select player"));
        choose(type, int(ControllerType::Pad), QStringLiteral("MD port 2 pad"));
        const QString preview = qEnvironmentVariable("KEGA_CONTROLS_PREVIEW");
        if (!preview.isEmpty()) {
            QDir().mkpath(QFileInfo(preview).absolutePath());
            check(dialog->grab().save(preview + QStringLiteral("_port2.png")),
                  QStringLiteral("port 2 preview could not be saved"));
        }
        if (first >= 0 && second >= 0) {
            clickCell(gameTable, first, 0, Qt::LeftButton, true);
            QApplication::processEvents();
            check(input->capturing() && error->isVisible() && !error->text().isEmpty(),
                  QStringLiteral("left double-click did not show capture waiting footer"));
            check(error->styleSheet().contains(QStringLiteral("#18783c")) ||
                  error->styleSheet().contains(QStringLiteral("#70d993")),
                  QStringLiteral("capture waiting footer is not green"));
            if (!preview.isEmpty())
                check(dialog->grab().save(preview + QStringLiteral("_waiting.png")),
                      QStringLiteral("waiting preview could not be saved"));
            pad.button(10, true); input->poll();
            pad.button(10, false); input->poll();
            clickCell(gameTable, second, 2, Qt::LeftButton, true);
            const QString oldSecondKey = gameTable->item(second, 1)->text();
            sendKey(Qt::Key_J);
            check(gameTable->item(second, 1)->text() == oldSecondKey &&
                  input->capturing(),
                  QStringLiteral("gamepad-only gameplay capture accepted a keyboard key"));
            pad.button(10, true); input->poll();
            pad.button(10, false); input->poll();
            const QString movedPad = InputManager::bindingName(PadBinding{PadBinding::Button, 10, 0});
            check(!gameTable->item(first, 2)->text().contains(movedPad) &&
                  gameTable->item(second, 2)->text().contains(movedPad),
                  QStringLiteral("gameplay gamepad source or latest-wins alternative failed"));
            diagram->targetDoubleClicked(0);
            sendKey(Qt::Key_J);
            check(gameTable->item(first, 1)->text() == QStringLiteral("G / J"),
                  QStringLiteral("generic diagram capture did not add the keyboard alternative"));
            diagram->targetDoubleClicked(1);
            check(input->capturing(), QStringLiteral("diagram double-click did not arm gamepad capture"));
            pad.button(10, true); input->poll();
            pad.button(10, false); input->poll();
            check(gameTable->item(second, 2)->text() != QStringLiteral("—"),
                  QStringLiteral("generic diagram capture rejected gamepad input"));
            tabs->setCurrentIndex(tabs->count() - 2);
            QApplication::processEvents();
            check(player->isVisible() && player->currentData().toInt() == 1,
                  QStringLiteral("command pad source is unclear"));
            clickCell(commandTable, 0, 0, Qt::LeftButton, true);
            pad.button(10, true); input->poll();
            pad.button(10, false); input->poll();
            check(commandTable->item(0, 2)->text().contains(movedPad) &&
                  !gameTable->item(second, 2)->text().contains(movedPad),
                  QStringLiteral("generic command name capture did not take gameplay pad alternative"));
            clickCell(commandTable, 0, 2, Qt::MiddleButton);
            check(commandTable->item(0, 2)->text() == QStringLiteral("—"),
                  QStringLiteral("middle click did not clear command gamepad binding"));
            tabs->setCurrentIndex(0);
            QApplication::processEvents();
        }

        if (first >= 0) {
            clickCell(gameTable, first, 2, Qt::MiddleButton);
            for (int button : {9, 10, 11}) {
                clickCell(gameTable, first, 2, Qt::LeftButton, true);
                pad.button(button, true); input->poll();
                pad.button(button, false); input->poll();
            }
            const QString expectedPad = InputManager::bindingName(PadBinding{PadBinding::Button, 10, 0}) +
                QStringLiteral(" / ") + InputManager::bindingName(PadBinding{PadBinding::Button, 11, 0});
            check(gameTable->item(first, 2)->text() == expectedPad,
                  QStringLiteral("third gamepad binding did not evict the oldest alternative"));
            clickCell(gameTable, first, 2, Qt::LeftButton, true);
            pad.button(10, true); input->poll(); pad.button(10, false); input->poll();
            check(gameTable->item(first, 2)->text() == expectedPad,
                  QStringLiteral("duplicate gamepad binding changed alternative order"));
            clickCell(gameTable, first, 2, Qt::MiddleButton);
            check(gameTable->item(first, 2)->text() == QStringLiteral("—"),
                  QStringLiteral("middle click did not clear both gamepad alternatives"));
        }
        choose(type, int(ControllerType::Mouse), QStringLiteral("MD Mouse"));
        outerFits(QStringLiteral("MD Mouse"));
        const int mouseFirst = rowFor(gameTable, 0), mouseSecond = rowFor(gameTable, 1);
        if (mouseFirst >= 0 && mouseSecond >= 0) {
            auto* previousCell = gameTable->cellWidget(mouseFirst, 3);
            auto* movedCell = gameTable->cellWidget(mouseSecond, 3);
            const auto previous = previousCell ? previousCell->findChildren<QComboBox*>() : QList<QComboBox*>{};
            const auto moved = movedCell ? movedCell->findChildren<QComboBox*>() : QList<QComboBox*>{};
            check(previous.size() == 2 && moved.size() == 2, QStringLiteral("mouse alternatives are missing"));
            if (previous.size() == 2 && moved.size() == 2) {
                const auto chooseMouse = [](QComboBox* box, int button) {
                    const int index = box->findData(button);
                    box->setCurrentIndex(index);
                    box->activated(index);
                };
                chooseMouse(previous[1], int(Qt::XButton1));
                chooseMouse(moved[0], int(Qt::RightButton));
                check(previous[0]->currentData().toInt() == int(Qt::XButton1) &&
                      previous[1]->currentData().toInt() == 0,
                      QStringLiteral("new mouse binding did not preserve and promote the other alternative"));
                chooseMouse(moved[1], int(Qt::XButton2));
                chooseMouse(moved[1], int(Qt::LeftButton));
                check(moved[0]->currentData().toInt() == int(Qt::XButton2) &&
                      moved[1]->currentData().toInt() == int(Qt::LeftButton),
                      QStringLiteral("third mouse binding did not evict the oldest alternative"));
                chooseMouse(moved[0], int(Qt::XButton2));
                check(moved[0]->currentData().toInt() == int(Qt::XButton2) &&
                      moved[1]->currentData().toInt() == int(Qt::LeftButton),
                      QStringLiteral("duplicate mouse binding changed alternative order"));
                const QPoint point = moved[1]->rect().center();
                QMouseEvent down(QEvent::MouseButtonPress, point, moved[1]->mapToGlobal(point),
                                 Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
                QApplication::sendEvent(moved[1], &down);
                QMouseEvent up(QEvent::MouseButtonRelease, point, moved[1]->mapToGlobal(point),
                               Qt::MiddleButton, Qt::NoButton, Qt::NoModifier);
                QApplication::sendEvent(moved[1], &up);
                check(moved[0]->currentData().toInt() == 0 && moved[1]->currentData().toInt() == 0,
                      QStringLiteral("middle click did not clear both mouse alternatives"));
            }
        }
        tabs->setCurrentIndex(1);
        QApplication::processEvents();
        check(player->currentData().toInt() == 1, QStringLiteral("second port tab did not select player"));
        choose(type, int(ControllerType::Menacer), QStringLiteral("Menacer"));
        outerFits(QStringLiteral("Menacer"));
        choose(type, int(ControllerType::Justifier), QStringLiteral("Justifier"));
        outerFits(QStringLiteral("Justifier"));
        choose(type, int(ControllerType::Menacer), QStringLiteral("Menacer"));
        choose(adapter, int(ControllerAdapter::TeamPlayerPort1), QStringLiteral("Team Player port 1"));
        check(tabs->count() == int(adapterPlayerCount(ControllerAdapter::TeamPlayerPort1)) + 2,
              QStringLiteral("adapter did not expand port tabs"));
        choose(adapter, int(ControllerAdapter::None), QStringLiteral("no adapter"));
        choose(profile, 1, QStringLiteral("Master System"));
        check(adapter->findData(int(ControllerAdapter::FourWayPlay)) < 0,
              QStringLiteral("4 Way Play offered on Master System"));
        choose(adapter, int(ControllerAdapter::TeamPlayerPort1), QStringLiteral("SMS Team Player port 1"));
        choose(adapter, int(ControllerAdapter::None), QStringLiteral("no SMS adapter"));
        tabs->setCurrentIndex(0);
        QApplication::processEvents();
        choose(type, int(ControllerType::Paddle), QStringLiteral("SMS Paddle"));
        outerFits(QStringLiteral("SMS Paddle"));
        choose(type, int(ControllerType::SportsPad), QStringLiteral("Sports Pad"));
        outerFits(QStringLiteral("Sports Pad"));
        auto* speed=dialog->findChild<QSlider*>(QStringLiteral("analogSensitivitySlider"));
        check(speed && speed->isVisible(),QStringLiteral("Sports Pad speed missing"));
        const auto sportsPreview=qEnvironmentVariable("KEGA_SPORTS_PREVIEW");
        if(!sportsPreview.isEmpty())check(dialog->grab().save(sportsPreview),QStringLiteral("Sports Pad preview failed"));
        choose(profile,int(ConsoleProfile::Pico),QStringLiteral("Pico"));
        outerFits(QStringLiteral("Pico mouse speed"));
        check(speed && speed->isVisible(),QStringLiteral("Pico mouse speed missing"));
        choose(profile,int(ConsoleProfile::MasterSystem),QStringLiteral("Master System"));
        choose(type, int(ControllerType::LightPhaser), QStringLiteral("Light Phaser"));
        outerFits(QStringLiteral("Light Phaser"));

        buttons->button(QDialogButtonBox::Ok)->click();
        QApplication::processEvents();
        check(dialog->isVisible() && error->isVisible() && !error->text().isEmpty(),
              QStringLiteral("invalid controls did not show the sticky validation footer"));
        check(profile->currentData().toInt() == 0 && player->currentData().toInt() == 1,
              QStringLiteral("validation did not select the conflicting MD port"));
        tabs->setCurrentIndex(tabs->count() - 2);
        QApplication::processEvents();
        finish();
    });
    child<QAction>(window, "emulatorSettingsAction")->trigger();
    require(inspected, "settings layout inspection did not run");
    bool reopened = false;
    QTimer::singleShot(0, &window, [&] {
        auto* dialog = window.findChild<QDialog*>(QStringLiteral("emulatorSettingsDialog"));
        auto* controls = dialog ? dialog->findChild<ControlsPage*>() : nullptr;
        if (!dialog || !controls) {
            if (failure.isEmpty()) failure = QStringLiteral("settings did not reopen on controls");
        } else {
            const auto state = controls->viewState();
            if (state.profile != 0 || state.player != 1 || !state.commands)
                if (failure.isEmpty()) failure = QStringLiteral("controls view selection was not restored");
            if (input->mapping(ConsoleProfile::MegaDrive, 1).controllerType != ControllerType::Pad)
                if (failure.isEmpty()) failure = QStringLiteral("cancel committed a controller draft");
            dialog->reject();
        }
        reopened = true;
    });
    child<QAction>(window, "emulatorSettingsAction")->trigger();
    require(reopened, "settings reopen inspection did not run");
    require(failure.isEmpty(), qPrintable(failure));
}
}

// Pixel assertions use logical widget coordinates, including high-DPI screens.
QImage logicalGrab(QWidget& widget) {
    return widget.grab().toImage().scaled(widget.size(),Qt::IgnoreAspectRatio,Qt::FastTransformation);
}

void testMenuAppearance() {
    GamepadMenu menu;menu.resize(1280,720);menu.setGameTitle(QStringLiteral("Appearance"));
    QAction first(QStringLiteral("First"),&menu),second(QStringLiteral("Second"),&menu),third(QStringLiteral("Third"),&menu);
    menu.addEntry(&first);menu.addEntry(&second);menu.addEntry(&third);menu.show();menu.resize(1280,720);
    int activations=0;QAction* activated=nullptr;
    QObject::connect(&menu,&GamepadMenu::activated,[&](QAction* a){++activations;activated=a;});
    menu.setTheme(GamepadMenu::Theme::Dark);require(menu.darkTheme(),"forced dark theme ignored");
    auto dark=logicalGrab(menu);
    require(dark.pixelColor(26,157)==OsdPalette::accent(),"menu accent differs from OSD");
    QMouseEvent move(QEvent::MouseMove,QPointF(100,245),QPointF(100,245),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&menu,&move);
    require(menu.selectedAction()==&second && activations==0,"mouse hover did not select without activation");
    const auto hoverImage=logicalGrab(menu);
    QMouseEvent down(QEvent::MouseButtonPress,QPointF(100,245),QPointF(100,245),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&menu,&down);
    require(activations==0 && logicalGrab(menu)!=hoverImage,"mouse down did not paint a pressed state without executing");
    QMouseEvent up(QEvent::MouseButtonRelease,QPointF(100,245),QPointF(100,245),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&menu,&up);require(activations==1&&activated==&second,"mouse release did not activate exactly once");
    require(menu.cursor().shape()!=Qt::BlankCursor,"mouse click hid cursor");
    QApplication::sendEvent(&menu,&down);
    QMouseEvent outside(QEvent::MouseMove,QPointF(1000,245),QPointF(1000,245),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&menu,&outside);
    QMouseEvent upOutside(QEvent::MouseButtonRelease,QPointF(1000,245),QPointF(1000,245),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
    QApplication::sendEvent(&menu,&upOutside);require(activations==1,"dragging off did not cancel mouse click");

    const int beforeKeyboard=activations;
    QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);menu.handleKey(&enter);
    require(activations==beforeKeyboard,"keyboard confirm fired before release");
    QKeyEvent enterUp(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);menu.handleKey(&enterUp);
    require(activated==&second,"keyboard confirmation did not follow hovered row");
    require(menu.cursor().shape()==Qt::BlankCursor,"keyboard did not hide menu cursor");
    menu.navigate(MenuNavigation::Down);require(menu.selectedAction()==&third,"pad navigation did not resume after mouse hover");
    require(menu.cursor().shape()==Qt::BlankCursor,"gamepad did not hide menu cursor");
    QApplication::sendEvent(&menu,&move);require(menu.cursor().shape()==Qt::ArrowCursor,"mouse move did not restore menu cursor");
    menu.navigate(MenuNavigation::Down);
    const int beforePad=activations;const auto beforePadImage=logicalGrab(menu);
    menu.setConfirmPressed(true);require(activations==beforePad&&logicalGrab(menu)!=beforePadImage,"gamepad press did not show held state");
    menu.setConfirmPressed(false);require(activations==beforePad+1&&activated==&third,"gamepad release did not activate selected row");
    menu.setConfirmPressed(true);menu.cancelPress();menu.setConfirmPressed(false);require(activations==beforePad+1,"cancelled confirmation still executed");
    menu.setTheme(GamepadMenu::Theme::Light);require(!menu.darkTheme(),"forced light theme ignored");
    auto light=logicalGrab(menu);require(light.pixelColor(26,157)==OsdPalette::lightAccent(),"light theme lost its contrasting accent");
    require(light.pixelColor(10,300).lightness()>dark.pixelColor(10,300).lightness()+100,"light/dark panel did not change");
    menu.setTheme(GamepadMenu::Theme::Automatic);
    bool expected=menu.palette().color(QPalette::Window).lightness()<128;
#if QT_VERSION >= QT_VERSION_CHECK(6,5,0)
    if(QGuiApplication::styleHints()->colorScheme()!=Qt::ColorScheme::Unknown)
        expected=QGuiApplication::styleHints()->colorScheme()==Qt::ColorScheme::Dark;
#endif
    require(menu.darkTheme()==expected,"automatic theme did not follow system");
    menu.setGameTitle({});const auto emptyTitle=logicalGrab(menu);
    menu.setGameTitle(Localization::text(QStringLiteral("Игра не загружена")));
    require(emptyTitle.copy(30,60,450,40)==logicalGrab(menu).copy(30,60,450,40),"empty menu missing localized no-game caption");
}

void testMenuPages() {
    GamepadMenu menu;menu.resize(1280,720);menu.setGameTitle("Pages");
    QMenu page("Settings"),nested("Effects");
    QAction choice("Effect",&nested);choice.setCheckable(true);nested.addAction(&choice);
    page.addMenu(&nested);menu.addEntry(page.menuAction());menu.show();menu.resize(1280,720);
    int calls=0;QObject::connect(&menu,&GamepadMenu::activated,[&](QAction* a){++calls;a->trigger();});
    menu.setConfirmPressed(true);menu.setConfirmPressed(false);
    require(menu.activePage()==&page && calls==0,"opening submenu triggered a desktop popup action");
    menu.navigate(MenuNavigation::Right);require(menu.activePage()==&nested,"nested page did not open");
    menu.setConfirmPressed(true);menu.setConfirmPressed(false);
    require(choice.isChecked()&&calls==1,"shared checkable action did not toggle");
    menu.setConfirmPressed(true);choice.setEnabled(false);menu.setConfirmPressed(false);
    require(calls==1,"disabled held action fired");choice.setEnabled(true);
    menu.setConfirmPressed(true);nested.removeAction(&choice);menu.setConfirmPressed(false);
    require(calls==1,"removed held action fired");nested.addAction(&choice);
    nested.setEnabled(false);menu.navigate(MenuNavigation::Back);
    require(menu.activePage()==&page,"disabled submenu trapped Back");nested.setEnabled(true);
    menu.navigate(MenuNavigation::Back);require(!menu.activePage()&&menu.selectedAction()==page.menuAction(),"Back lost parent selection");
    const auto widgets=menu.findChildren<QWidget*>().size();
    for(int i=0;i<100;++i){menu.openPage(&page);menu.navigate(MenuNavigation::Back);}
    require(menu.findChildren<QWidget*>().size()==widgets,"nested pages accumulated widgets");
    auto* slide=menu.findChild<QVariantAnimation*>("gamepadMenuSlide");
    slide->setCurrentTime(slide->duration());
    QElapsedTimer clock;clock.start();for(int i=0;i<50;++i)menu.grab();
    const double rootMs=clock.nsecsElapsed()/50000000.0;
    menu.openPage(&page);slide->setCurrentTime(slide->duration());clock.restart();for(int i=0;i<50;++i)menu.grab();
    std::printf("Menu render root/page: %.3f / %.3f ms\n",rootMs,clock.nsecsElapsed()/50000000.0);
    menu.hide();require(!menu.activePage(),"hidden menu retained page subscriptions");
}

void testMenuCascade() {
    GamepadMenu menu;menu.resize(1280,720);menu.setTheme(GamepadMenu::Theme::Dark);menu.setGameTitle("Cascade");
    QMenu first("Picture"),second("Shader"),third("Parameters");
    QAction alternative("Other setting",&first),leaf("Value",&third);
    first.addMenu(&second);first.addAction(&alternative);second.addMenu(&third);third.addAction(&leaf);
    menu.addEntry(first.menuAction());menu.show();menu.resize(1280,720);
    QAction* invoked=nullptr;QObject::connect(&menu,&GamepadMenu::activated,[&](QAction* a){invoked=a;});
    auto finish=[&]{auto* animation=menu.findChild<QVariantAnimation*>("gamepadMenuSlide");require(animation,"slide animation absent");animation->setCurrentTime(animation->duration());};
    auto click=[&](QPoint p){
        QMouseEvent down(QEvent::MouseButtonPress,QPointF(p),QPointF(p),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,QPointF(p),QPointF(p),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&menu,&down);QApplication::sendEvent(&menu,&up);
    };
    menu.navigate(MenuNavigation::Right);require(menu.activePage()==&first,"Right on root submenu changed section");
    finish();auto frame=logicalGrab(menu);require(frame.pixelColor(550,400)==frame.pixelColor(100,400)&&frame.pixelColor(550,400)!=QColor(Qt::black),"submenu did not open on the right");
    require(frame.pixelColor(1150,400)==QColor(Qt::black),"cascade covered unused game area");
    menu.navigate(MenuNavigation::Up);require(menu.selectedAction()->text()=="Back","submenu return label is not Back");
    // Drawn arrow is geometry, independent of symbol font availability.
    require(logicalGrab(menu).pixelColor(589,195)!=frame.pixelColor(550,400),"Back arrow missing");
    menu.navigate(MenuNavigation::Down);menu.navigate(MenuNavigation::Right);
    require(menu.activePage()==&second,"second column failed to open");
    finish();click(QPoint(100,300));require(invoked==&alternative&&menu.activePage()==&first,"click in scrolled parent used child coordinates");
    menu.navigate(MenuNavigation::Up);menu.navigate(MenuNavigation::Right);menu.navigate(MenuNavigation::Right);
    require(menu.activePage()==&third,"deep cascade did not scroll into view");
    finish();if(const QString output=qEnvironmentVariable("KEGA_GAMEPAD_CASCADE_SCREENSHOT");!output.isEmpty()) require(menu.grab().save(output),"cascade screenshot failed");
    for(const QSize size:{QSize(640,480),QSize(1280,720),QSize(1920,720),QSize(3840,2160)}){
        menu.resize(size);require(!menu.grab().isNull(),"cascade resize rendering failed");
        require(menu.selectedAction()==&leaf,"cascade resize lost selection");
    }
    menu.resize(1280,720);menu.navigate(MenuNavigation::Back);require(menu.activePage()==&second,"deep Back did not restore parent");
    menu.navigate(MenuNavigation::Back);require(menu.activePage()==&first,"second Back did not restore parent");
    menu.navigate(MenuNavigation::Back);require(!menu.activePage(),"cascade did not realign to root");
    finish();require(logicalGrab(menu).pixelColor(550,400)==QColor(Qt::black),"closed column remained on screen");
}

void testPresentationTrace() {
    QTemporaryDir data;require(data.isValid(),"presentation trace directory unavailable");
    QWidget window;window.resize(640,480);QWidget video(&window);video.resize(640,480);
    GamepadMenu menu(&window);menu.resize(640,480);window.show();menu.show();window.activateWindow();menu.setFocus();QApplication::processEvents();
    auto trace=std::make_unique<UiPresentationTrace>(window,menu,video,data.path());
    const auto path=trace->outputPath();
    QElapsedTimer startup;startup.start();while(!QFileInfo::exists(path)&&startup.elapsed()<5000){QApplication::processEvents();QThread::msleep(2);}
    require(QFileInfo::exists(path),"automatic trace did not create its file at startup");
    QElapsedTimer clock;clock.start();
    for(int i=0;i<UiPresentationTrace::Capacity+4000;++i){QKeyEvent key(QEvent::KeyPress,Qt::Key_Up,Qt::NoModifier);QApplication::sendEvent(&menu,&key);}
    std::printf("Presentation trace: %.3f us per synthetic navigation event including Qt dispatch\n",clock.nsecsElapsed()/1000.0/(UiPresentationTrace::Capacity+4000));
    QKeyEvent secret(QEvent::KeyPress,Qt::Key_P,Qt::NoModifier,"trace-secret-text");QApplication::sendEvent(&menu,&secret);
    QByteArray bytes;
    clock.restart();while(clock.elapsed()<5000){
        QFile f(path);if(f.open(QIODevice::ReadOnly))bytes=f.readAll();
        if(bytes.contains("Records retained: 16384")&&bytes.contains("key-down"))break;
        QApplication::processEvents();QThread::msleep(2);
    }
    require(bytes.contains("key-down")&&bytes.contains("Records retained: 16384"),"automatic trace missed history or ring bound");
    require(!bytes.contains("trace-secret-text")&&bytes.size()<UiPresentationTrace::MaxLogBytes,"trace captured text or exceeded size bound");
    QWidget owned(&window,Qt::Dialog);owned.show();owned.activateWindow();
    // X11 activation arrives asynchronously, not necessarily in one dispatch.
    clock.restart();
    while(window.isActiveWindow()&&clock.elapsed()<1000){QApplication::processEvents();QThread::msleep(2);}
    require(!window.isActiveWindow(),"trace focus-loss fixture did not activate owned window");
    QKeyEvent ownedKey(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);QApplication::sendEvent(&owned,&ownedKey);
    // A real queued callback must identify both its receiver and full duration.
    QObject slow;slow.setObjectName("traceSlowFixture");
    QMetaObject::invokeMethod(&slow,[]{QThread::msleep(25);},Qt::QueuedConnection);
    QApplication::processEvents();
    trace.reset();
    QFile file(path);require(file.open(QIODevice::ReadOnly),"trace could not be read");
    const auto finished=file.readAll();file.close();
    require(finished.contains("trace-stop")&&finished.contains("traceSlowFixture")&&finished.contains("dispatch-end"),
            "trace lost shutdown or complete callback deliveries");
    // A restart preserves the preceding session in one bounded previous log.
    require(file.open(QIODevice::ReadWrite)&&file.resize(UiPresentationTrace::MaxLogBytes),"rotation fixture failed");file.close();
    trace=std::make_unique<UiPresentationTrace>(window,menu,video,data.path());trace.reset();
    const QDir folder(QFileInfo(path).absolutePath());
    require(folder.entryList(QDir::Files).size()==2&&QFileInfo(folder.filePath("menu-flicker.previous.log")).size()==UiPresentationTrace::MaxLogBytes&&
            QFileInfo(path).size()<UiPresentationTrace::MaxLogBytes,"automatic log rotation is not bounded");
}

void testMenuTextScroll() {
    struct Caption : QWidget {
        GamepadTextScroll scroll{*this};
        QString text=QStringLiteral("A very long caption — Кириллица — 0123456789 — long ending");
        bool selected=true;quintptr key=1;int paints=0;
        void paintEvent(QPaintEvent*) override {
            ++paints;QPainter p(this);p.fillRect(rect(),Qt::black);
            QFont f=font();f.setPixelSize(20);p.setFont(f);
            const QRect label(20,10,width()-40,50);
            scroll.beginPaint();
            if(!scroll.draw(p,label,text,Qt::white,selected,key)){
                p.setPen(Qt::white);p.drawText(label,Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(text,Qt::ElideRight,label.width()));
            }
            scroll.endPaint();
        }
    } caption;
    caption.resize(240,80);caption.show();QApplication::processEvents();
    const auto originalText=caption.text;const auto initial=logicalGrab(caption);
    auto* animation=caption.findChild<QVariantAnimation*>("gamepadTextScroll");require(animation,"caption animation missing");
    require(animation->state()==QAbstractAnimation::Running,"selected overflow did not start scrolling");
    animation->setCurrentTime(400);require(animation->currentValue().toReal()==0,"caption skipped initial pause");
    animation->setCurrentTime(animation->duration()/2);const auto scrolled=logicalGrab(caption);
    require(animation->currentValue().toReal()>0&&scrolled!=initial,"caption did not reveal its ending");
    require(scrolled.pixelColor(5,40)==Qt::black&&scrolled.pixelColor(235,40)==Qt::black,"caption escaped its clipping area");
    animation->setCurrentTime(animation->duration()-1);require(animation->currentValue().toReal()<1,"caption did not scroll back");
    caption.key=2;caption.text="Short";caption.grab();require(animation->state()==QAbstractAnimation::Stopped,"fitting caption kept timer running");
    caption.key=1;caption.text=originalText;require(logicalGrab(caption)==initial,"returning selection did not restart from beginning");
    caption.selected=false;caption.grab();require(animation->state()==QAbstractAnimation::Stopped,"unselected caption kept scrolling");
    caption.selected=true;caption.grab();caption.hide();require(animation->state()==QAbstractAnimation::Stopped,"hidden caption kept scrolling");
    caption.show();caption.grab();caption.resize(2000,80);QApplication::processEvents();caption.grab();
    require(animation->state()==QAbstractAnimation::Stopped,"resized fitting caption kept scrolling");
    QApplication::processEvents();caption.paints=0;QElapsedTimer idle;idle.start();
    while(idle.elapsed()<150){QApplication::processEvents();QThread::msleep(1);}
    require(caption.paints==0,"fitting caption caused idle repaints");

    GamepadMenu menu;menu.resize(640,480);QAction longAction(originalText,&menu),shortAction("Short",&menu);
    menu.addEntry(&longAction);menu.addEntry(&shortAction);menu.show();QApplication::processEvents();menu.grab();
    auto* scroll=menu.findChild<QVariantAnimation*>("gamepadTextScroll");
    require(scroll&&scroll->state()==QAbstractAnimation::Running,"menu caption not connected to scrolling");
    scroll->setCurrentTime(scroll->duration()/2);
    menu.navigate(MenuNavigation::Down);menu.navigate(MenuNavigation::Up);menu.grab();
    require(scroll->currentValue().toReal()==0,"rapid leave/return retained old text offset");
    menu.navigate(MenuNavigation::Down);menu.grab();require(scroll->state()==QAbstractAnimation::Stopped,"short selected menu item kept scrolling");
    QTemporaryDir data;require(data.isValid(),"marquee data unavailable");
    QSettings settings(QDir(data.path()).filePath("settings.ini"),QSettings::IniFormat);
    const auto longPath=QDir(data.path()).filePath(QString(100,QLatin1Char('W'))+".md");
    const auto shortPath=QDir(data.path()).filePath("Short.md");
    for(const auto& path:{longPath,shortPath}){QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write("fixture")==7,"caption fixture write failed");}
    menu.configureLibrary(settings,data.path());menu.showLibrary();auto* library=menu.library();
    library->setRecent({longPath,shortPath});library->selectPage(GamepadLibrary::Page::Recent);QApplication::processEvents();library->grab();
    auto* libraryScroll=library->findChild<QVariantAnimation*>("gamepadTextScroll");
    require(libraryScroll&&libraryScroll->state()==QAbstractAnimation::Running,"recent title did not scroll");
    require(scroll->state()==QAbstractAnimation::Stopped,"covered menu kept scrolling");
    libraryScroll->setCurrentTime(libraryScroll->duration()/2);
    library->navigate(MenuNavigation::Right);library->grab();require(libraryScroll->state()==QAbstractAnimation::Stopped,"unselected recent title kept scrolling");
    library->navigate(MenuNavigation::Left);library->grab();require(libraryScroll->currentValue().toReal()==0,"recent title did not reset");
    library->hide();require(libraryScroll->state()==QAbstractAnimation::Stopped,"hidden library kept scrolling");

}

void testMenuSliding() {
    GamepadMenu menu;menu.resize(1280,720);menu.setTheme(GamepadMenu::Theme::Dark);
    QMenu first("Picture"),second("Shader"),third("Parameters");QAction value("Value",&third);
    first.addMenu(&second);second.addMenu(&third);third.addAction(&value);menu.addEntry(first.menuAction());
    menu.show();menu.resize(1280,720);QApplication::processEvents();
    auto* slide=menu.findChild<QVariantAnimation*>("gamepadMenuSlide");require(slide,"slide absent");
    auto finish=[&]{slide->setCurrentTime(slide->duration());};
    const auto initial=logicalGrab(menu);const auto children=menu.children().size();
    menu.navigate(MenuNavigation::Right);require(slide->state()==QAbstractAnimation::Running,"opening did not slide");
    slide->setCurrentTime(40);const auto middle=logicalGrab(menu);
    menu.navigate(MenuNavigation::Down);
    require(slide->state()==QAbstractAnimation::Running&&slide->currentTime()==40,"selection key abruptly finished slide");
    menu.navigate(MenuNavigation::Up);
    QKeyEvent confirmDown(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);menu.handleKey(&confirmDown);
    require(slide->state()==QAbstractAnimation::Running&&slide->currentTime()==40,"confirm press abruptly finished slide");
    menu.cancelPress();
    menu.navigate(MenuNavigation::Right);
    require(logicalGrab(menu).pixelColor(700,500)==middle.pixelColor(700,500),"next submenu snapped its moving parent to destination");
    menu.navigate(MenuNavigation::Back);
    finish();const auto opened=logicalGrab(menu);
    require(initial!=middle&&middle!=opened,"opening jumped directly to final image");
    menu.navigate(MenuNavigation::Right);finish();menu.navigate(MenuNavigation::Right);
    slide->setCurrentTime(40);const auto deepMiddle=logicalGrab(menu);
    if(const QString output=qEnvironmentVariable("KEGA_GAMEPAD_CASCADE_SCREENSHOT");!output.isEmpty()) require(deepMiddle.save(output+".sliding.png"),"slide screenshot failed");
    finish();
    require(deepMiddle!=logicalGrab(menu)&&menu.selectedAction()==&value,"deep cascade did not slide into view");
    menu.navigate(MenuNavigation::Back);require(slide->state()==QAbstractAnimation::Running,"Back did not slide");
    slide->setCurrentTime(40);const auto backMiddle=logicalGrab(menu);finish();
    require(backMiddle!=logicalGrab(menu)&&menu.activePage()==&second,"return did not realign");
    // Rapid input acts on the logical destination, never a delayed animation callback.
    for(int i=0;i<100;++i){menu.navigate(MenuNavigation::Right);menu.navigate(MenuNavigation::Back);}
    finish();require(menu.activePage()==&second&&menu.children().size()==children,"rapid transitions retained objects or changed page");
    menu.navigate(MenuNavigation::Right);menu.resize(640,480);QApplication::processEvents();
    require(slide->state()==QAbstractAnimation::Stopped&&menu.selectedAction()==&value,"resize retained slide or lost selection");
    menu.navigate(MenuNavigation::Back);menu.hide();
    require(slide->state()==QAbstractAnimation::Stopped&&!menu.activePage(),"hidden menu retained transition");
    menu.show();menu.resize(1280,720);QApplication::processEvents();
    require(slide->state()==QAbstractAnimation::Stopped,"idle menu restarted animation");
    struct PaintCounter : QObject {
        int paints=0;
        bool eventFilter(QObject*,QEvent* e) override {if(e->type()==QEvent::Paint)++paints;return false;}
    } counter;
    menu.installEventFilter(&counter);
    QElapsedTimer idle;idle.start();
    while(idle.elapsed()<200){QApplication::processEvents();QThread::msleep(1);}
    require(counter.paints==0,"completed slide kept repainting idle menu");
    menu.removeEventFilter(&counter);
}

void testMenuBottomEntry() {
    GamepadMenu menu;menu.resize(1280,720);menu.setTheme(GamepadMenu::Theme::Dark);menu.setGameTitle("Bottom actions");
    QAction root[8];const QString names[]={"Resume","Save","Load","Slots","Console","Actions","Library","Exit"};
    for(int i=0;i<8;++i){root[i].setText(names[i]);menu.addEntry(&root[i]);}
    root[7].setProperty("gamepadBottom",true);menu.show();
    QAction* invoked=nullptr;QObject::connect(&menu,&GamepadMenu::activated,[&](QAction* a){invoked=a;});
    for(const QSize size:{QSize(1280,720),QSize(640,480),QSize(1920,1080)}){
        menu.resize(size);menu.resetSelection();menu.navigate(MenuNavigation::Up);
        require(menu.selectedAction()==&root[7],"bottom entry lost keyboard selection");
        const qreal scale=std::clamp(std::min(size.height()/720.0,size.width()/1100.0),0.72,2.5);
        const QPoint point(int(80*scale),size.height()-int(114*scale)-int(26*scale));
        invoked=nullptr;
        QMouseEvent down(QEvent::MouseButtonPress,QPointF(point),QPointF(point),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QMouseEvent up(QEvent::MouseButtonRelease,QPointF(point),QPointF(point),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(&menu,&down);QApplication::sendEvent(&menu,&up);
        require(invoked==&root[7],"pinned Exit was not clickable at bottom");
        for(int i=0;i<7;++i)menu.navigate(MenuNavigation::Up);
        require(!menu.grab().isNull(),"bottom-entry scrolling render failed");
    }
}

void testMenuBackdrop() {
    GamepadMenu menu;
    menu.resize(1280,720);menu.show();menu.resize(1280,720);
    QImage source(320,224,QImage::Format_RGB32);source.fill(Qt::red);
    for(int y=0;y<224;++y)for(int x=240;x<320;++x)source.setPixel(x,y,qRgb(0,0,255));
    const QImage original=source.copy();
    QElapsedTimer blurClock;blurClock.start();
    for(int i=0;i<20;++i)menu.setBackground(source,4.0/3.0,false);
    std::printf("Menu blur: %.3f ms/open (320x224, 20 runs)\n",blurClock.nsecsElapsed()/20000000.0);
    auto frame=logicalGrab(menu);
    const QColor edge=frame.pixelColor(880,360);
    require(edge.red()>20 && edge.blue()>20,"background edge was not blurred");
    require(frame.pixelColor(1200,360)==QColor(Qt::black),"background aspect ratio lost");
    require(source==original,"blur changed shared game image");
    menu.setBackground(source,4.0/3.0,true);
    require(logicalGrab(menu).pixelColor(1200,360).blue()>80,"stretched backdrop missing");
    menu.clearBackground();
    require(logicalGrab(menu).pixelColor(880,360)==QColor(Qt::black),"background retained after clear");
}

void testCouchControls(){
    QTemporaryDir dir;InputManager input(QDir(dir.path()).filePath("input.ini"));
    VirtualControlsPad pad;input.poll();
    GamepadMenu menu;menu.resize(1280,720);menu.show();menu.activateWindow();
    GamepadControls controls(input,menu);
    QObject::connect(&menu,&GamepadMenu::activated,[](QAction* a){a->trigger();});
    input.setMenuNavigation(true,true);
    const auto settle=[&]{for(int i=0;i<5;++i){QApplication::processEvents();input.poll();QThread::msleep(2);}};
    settle();require(!input.devices().isEmpty(),"couch pad absent");
    QString virtualKey;int virtualDeviceIndex=-1;const auto testDevices=input.devices();
    for(int i=0;i<testDevices.size();++i)if(testDevices[i].instanceId==SDL_JoystickInstanceID(pad.joystick)){virtualKey=testDevices[i].key;virtualDeviceIndex=i;break;}
    require(!virtualKey.isEmpty(),"virtual controls device missing");
    auto m=input.mapping(ConsoleProfile::MegaDrive,0);m.deviceKey=virtualKey;
    m.pad.clear();m.padSecondary.clear();m.setPadBinding(1,0,{PadBinding::Button,8,0});input.setMapping(ConsoleProfile::MegaDrive,0,m);
    input.setAdapter(ConsoleProfile::MegaDrive,ControllerAdapter::TeamPlayerPort1);
    auto third=input.mapping(ConsoleProfile::MegaDrive,2);third.connected=true;input.setMapping(ConsoleProfile::MegaDrive,2,third);
    auto* root=child<QMenu>(menu,"gamepadControls");menu.openPage(root);root->actions()[2]->trigger();
    auto* thirdPage=child<QMenu>(menu,"gamepadControlPlayer");thirdPage->actions()[1]->trigger();
    require(input.adapterConnection(ConsoleProfile::MegaDrive,2),"editing pad settings disconnected adapter player");
    menu.navigate(MenuNavigation::Back);root->actions().first()->trigger();
    auto* player=child<QMenu>(menu,"gamepadControlPlayer");require(menu.activePage()==player,"player page absent");
    auto* devices=child<QMenu>(menu,"gamepadControlDevices");menu.openPage(devices);devices->actions()[1]->trigger();
    require(input.mapping(ConsoleProfile::MegaDrive,0).deviceKey=="none","device selection did not persist");
    devices->actions()[0]->trigger();require(!input.assignedDeviceKey(0).isEmpty(),"automatic pad selection failed");
    // Auto may legitimately choose a connected physical pad. Capture from the
    // test-owned virtual device, selected through the same device menu.
    devices->actions()[virtualDeviceIndex+2]->trigger();
    require(input.assignedDeviceKey(0)==virtualKey,"explicit virtual device selection failed");
    menu.navigate(MenuNavigation::Back);
    auto* buttons=child<QMenu>(menu,"gamepadControlButtons");menu.openPage(buttons);
    auto selectTarget=[&](QMenu* page,int target){
        for(auto* a:page->actions())if(a->property("bindingTarget").isValid()&&a->property("bindingTarget").toInt()==target){a->trigger();return;}
        require(false,"binding target absent");
    };
    selectTarget(buttons,0);auto* options=child<QMenu>(menu,"gamepadControlBinding");
    auto* capture=child<QMenu>(menu,"gamepadControlCapture");auto* accept=child<QAction>(menu,"gamepadBindingAccept");
    auto assign=[&](int button){options->actions().first()->trigger();require(input.capturing(),"couch capture did not start");
        pad.button(button,true);settle();require(!input.capturing()&&accept->isEnabled(),"fresh button not captured");
        require(menu.activePage()==capture,"captured button escaped capture page");
        if(button==8)if(const auto out=qEnvironmentVariable("KEGA_CONTROLS_SCREENSHOT");!out.isEmpty()){
            QElapsedTimer timer;timer.start();while(timer.elapsed()<200)settle();require(menu.grab().save(out),"controls screenshot failed");
        }
        pad.button(button,false);settle();accept->trigger();require(menu.activePage()==options,"accepted binding did not return");};
    assign(8);m=input.mapping(ConsoleProfile::MegaDrive,0);
    require(m.padBinding(0,0)==PadBinding{PadBinding::Button,8,0}&&m.padBinding(1,0).kind==PadBinding::None,"shared conflict clearing failed");
    assign(9);assign(10);m=input.mapping(ConsoleProfile::MegaDrive,0);
    require(m.padBinding(0,0).index==9&&m.padBinding(0,1).index==10,"two alternatives/third evicts oldest failed");
    assign(0);assign(1);assign(9);assign(10); // Also capture the menu's own confirm/back buttons safely.
    // Pending input remains uncommitted until Apply; Back cancels it.
    options->actions().first()->trigger();pad.button(11,true);settle();pad.button(11,false);settle();
    menu.navigate(MenuNavigation::Back);require(input.mapping(ConsoleProfile::MegaDrive,0).padBinding(0,0).index==9,"cancel applied pending input");
    options->actions().first()->trigger();require(input.capturing(),"recapture failed");menu.navigate(MenuNavigation::Back);require(!input.capturing(),"Back leaked input capture");
    // Commands share conflict resolution with game buttons on the same device.
    menu.navigate(MenuNavigation::Back);menu.navigate(MenuNavigation::Back);
    auto* commands=child<QMenu>(menu,"gamepadControlCommands");menu.openPage(commands);selectTarget(commands,PauseCommand);assign(9);
    require(input.mapping(ConsoleProfile::MegaDrive,0).padBinding(0,0).index==10&&input.mapping(ConsoleProfile::MegaDrive,0).padBinding(0,1).kind==PadBinding::None,"command did not clear game conflict");
    require(input.mapping(ConsoleProfile::MegaDrive,0).padBinding(PauseCommand,0).index==9,"command binding absent");
    options->actions()[1]->trigger();require(input.mapping(ConsoleProfile::MegaDrive,0).padBinding(PauseCommand,0).kind==PadBinding::None,"clear binding failed");
    menu.navigate(MenuNavigation::Back);menu.navigate(MenuNavigation::Back);menu.openPage(buttons);
    buttons->actions().first()->trigger();require(input.capturing(),"assign-all capture absent");
    const auto targets=InputManager::gameTargets(ConsoleProfile::MegaDrive,true);
    for(int target:targets){pad.button(8,true);settle();pad.button(8,false);settle();accept->trigger();
        const auto mapping=input.mapping(ConsoleProfile::MegaDrive,0);
        require(mapping.padBinding(target,0).index==8&&mapping.padBinding(target,1).kind==PadBinding::None,"assign-all appended instead of replacing");}
    require(menu.activePage()==buttons&&!input.capturing(),"assign-all did not finish");
    selectTarget(buttons,0);options->actions().first()->trigger();menu.hide();require(!input.capturing(),"hidden menu retained capture");
    input.setAdapter(ConsoleProfile::MegaDrive,ControllerAdapter::None);
    third=input.ordinaryMapping(ConsoleProfile::MegaDrive,2);third.controllerType=ControllerType::Justifier;
    input.setMapping(ConsoleProfile::MegaDrive,2,third);input.setJCart(true);
    menu.show();menu.openPage(root);root->actions()[2]->trigger();thirdPage->actions()[1]->trigger();
    require(input.ordinaryMapping(ConsoleProfile::MegaDrive,2).controllerType==ControllerType::Justifier,"J-Cart settings overwrote ordinary controller type");
    menu.hide();input.setJCart(false);
    InputManager restored(QDir(dir.path()).filePath("input.ini"));
    require(restored.mapping(ConsoleProfile::MegaDrive,0).padBinding(targets.last(),0).index==8,"couch binding did not persist");
}

void testCouchHardwareAndKeyboard(){
    QTemporaryDir dir;const auto path=QDir(dir.path()).filePath("input.ini");InputManager input(path);
    GamepadMenu menu;menu.resize(1280,720);menu.show();menu.activateWindow();bool locked=false;
    GamepadControls controls(input,menu,[&]{return locked;});
    QObject::connect(&menu,&GamepadMenu::activated,[](QAction* a){a->trigger();});
    auto* root=child<QMenu>(menu,"gamepadControls");auto* player=child<QMenu>(menu,"gamepadControlPlayer");
    require(GamepadMenu::hasSubmenu(root->actions().first()),"player callback lacks submenu arrow");
    auto* adapters=child<QMenu>(menu,"gamepadControlAdapters");auto* types=child<QMenu>(menu,"gamepadControlTypes");
    auto* sources=child<QMenu>(menu,"gamepadControlSources");auto* buttons=child<QMenu>(menu,"gamepadControlButtons");
    auto* commands=child<QMenu>(menu,"gamepadControlCommands");auto* options=child<QMenu>(menu,"gamepadControlBinding");
    auto* capture=child<QMenu>(menu,"gamepadControlCapture");auto* accept=child<QAction>(menu,"gamepadBindingAccept");
    int selectedPlayer=0;
    auto openPlayer=[&](int p){selectedPlayer=p;menu.resetSelection();menu.openPage(root);root->actions()[p]->trigger();};
    auto choose=[&](QMenu* page,int value){openPlayer(selectedPlayer);menu.openPage(page);for(auto* a:page->actions())if(a->data().toInt()==value){require(a->isEnabled(),qPrintable(QStringLiteral("choice disabled: %1 value %2 profile %3 locked %4").arg(page->objectName()).arg(value).arg(int(input.profile())).arg(locked)));a->trigger();return;}require(false,"choice missing");};
    auto has=[&](QMenu* page,int value){for(auto* a:page->actions())if(a->data().toInt()==value)return true;return false;};
    auto target=[&](QMenu* page,int t){openPlayer(selectedPlayer);menu.openPage(page);for(auto* a:page->actions())if(a->property("bindingTarget").isValid()&&a->property("bindingTarget").toInt()==t){a->trigger();return;}require(false,"target missing");};
    auto key=[&](int k,Qt::KeyboardModifiers modifiers=Qt::NoModifier,bool pressed=true){QKeyEvent e(pressed?QEvent::KeyPress:QEvent::KeyRelease,k,modifiers);menu.handleKey(&e);};
    openPlayer(0);menu.openPage(types);require(has(types,int(ControllerType::Mouse))&&!has(types,int(ControllerType::Menacer)),"MD port1 choices invalid");
    choose(types,int(ControllerType::Mouse));require(input.controllerType(0)==ControllerType::Mouse,"MD Mouse not applied");
    openPlayer(1);choose(types,int(ControllerType::Justifier));
    require(input.controllerType(1)==ControllerType::Justifier&&input.mapping(ConsoleProfile::MegaDrive,1).aimSource==AimSource::LeftStick,"second mouse conflict allowed");
    child<QAction>(menu,"gamepadControlSecondGun")->trigger();require(input.isConnected(2)&&input.controllerType(2)==ControllerType::Justifier,"second Justifier not connected");
    openPlayer(2);require(!types->menuAction()->isVisible(),"chained gun exposed invalid type chooser");
    openPlayer(0);choose(adapters,int(ControllerAdapter::TeamPlayerBoth));require(input.adapter()==ControllerAdapter::TeamPlayerBoth,"adapter not applied");
    openPlayer(7);choose(types,0);require(input.isConnected(7)&&input.controllerType(7)==ControllerType::Pad,"eighth pad missing");
    menu.openPage(types);require(types->actions().size()==2,"adapter exposed guns/mice");
    choose(adapters,int(ControllerAdapter::None));require(input.controllerType(0)==ControllerType::Mouse&&input.controllerType(1)==ControllerType::Justifier,"adapter erased ordinary ports");
    input.setJCart(true);openPlayer(int(input.jcartPlayerBase()));menu.openPage(types);require(types->actions().size()==2,"JCart exposed non-pad");
    menu.openPage(adapters);require(!has(adapters,int(ControllerAdapter::TeamPlayerBoth)),"JCart offered over-capacity topology");input.setJCart(false);
    openPlayer(0);locked=true;menu.openPage(types);const auto lockedChoices=types->actions();require(std::all_of(lockedChoices.begin(),lockedChoices.end(),[](QAction* a){return !a->isEnabled();}),"locked type chooser enabled");
    // Also guard already-open actions if a recording/network lock arrives later.
    locked=false;menu.openPage(types);auto* stale=types->actions().first();locked=true;stale->trigger();require(input.isConnected(0),"stale action bypassed hardware lock");locked=false;
    choose(types,0);choose(sources,1);target(buttons,0);
    auto assignKey=[&](int k,Qt::KeyboardModifiers mods=Qt::NoModifier){options->actions().first()->trigger();require(menu.activePage()==capture&&!input.capturing(),"keyboard armed SDL capture");
        key(k,mods);require(!accept->isEnabled(),"held key can confirm itself");key(k,mods,false);require(accept->isEnabled(),qPrintable(QStringLiteral("released key %1 mods %2 not ready: %3").arg(k).arg(int(mods)).arg(capture->actions().first()->text())));accept->trigger();};
    options->actions()[1]->trigger();assignKey(Qt::Key_F7);assignKey(Qt::Key_F8);assignKey(Qt::Key_F9);
    auto m=input.mapping(ConsoleProfile::MegaDrive,0);require(m.keyboardBinding(0,0)==Qt::Key_F8&&m.keyboardBinding(0,1)==Qt::Key_F9,"keyboard alternatives wrong");
    require(input.commandKey(LoadCommand)!=Qt::Key_F8,"game binding retained command conflict");
    target(buttons,1);options->actions()[1]->trigger();assignKey(Qt::Key_F8);m=input.mapping(ConsoleProfile::MegaDrive,0);
    require(m.keyboardBinding(0,0)==Qt::Key_F9&&!m.keyboardBinding(0,1),"game key conflict not removed/compacted");
    // Command chords, including Alt+Enter, must bypass menu/fullscreen shortcuts.
    target(commands,FullscreenCommand);options->actions()[1]->trigger();options->actions().first()->trigger();
    key(Qt::Key_Alt,Qt::AltModifier);key(Qt::Key_Return,Qt::AltModifier);key(Qt::Key_Return,Qt::AltModifier,false);
    require(!accept->isEnabled(),"modifier still down allowed accept");key(Qt::Key_Alt,Qt::NoModifier,false);require(accept->isEnabled(),"chord not captured");accept->trigger();
    require(input.commandKey(FullscreenCommand)==(int(Qt::ALT)|int(Qt::Key_Return)),"Alt+Enter chord lost");
    // A global command removes gameplay conflicts in inactive console profiles too.
    auto sms=input.mapping(ConsoleProfile::MasterSystem,0);sms.setKeyboardBinding(0,0,Qt::Key_F9);input.setMapping(ConsoleProfile::MasterSystem,0,sms);
    target(commands,PauseCommand);options->actions()[1]->trigger();assignKey(Qt::Key_F9);
    require(input.commandKey(PauseCommand)==Qt::Key_F9&&!input.mapping(ConsoleProfile::MasterSystem,0).keyboardBinding(0,0)&&!input.mapping(ConsoleProfile::MegaDrive,0).keyboardBinding(0,0),"global command conflicts survived");
    target(buttons,0);options->actions()[1]->trigger();assignKey(Qt::Key_1,Qt::KeypadModifier);assignKey(Qt::Key_End);
    m=input.mapping(ConsoleProfile::MegaDrive,0);require(m.keyboardBinding(0,0)!=(m.keyboardBinding(0,1))&&m.keyboardBinding(0,1)==Qt::Key_End,"numpad merged with navigation");
    // Unsupported gameplay modifier combination stays in capture; Esc cancels.
    options->actions().first()->trigger();key(Qt::Key_A,Qt::ControlModifier);key(Qt::Key_A,Qt::ControlModifier,false);require(!accept->isEnabled(),"game accepted a chord");key(Qt::Key_Escape);key(Qt::Key_Escape,Qt::NoModifier,false);require(menu.activePage()==options,"Esc failed to cancel capture");
    menu.navigate(MenuNavigation::Back);menu.openPage(buttons);buttons->actions().first()->trigger();
    for(int t:InputManager::gameTargets(ConsoleProfile::MegaDrive,true)){key(Qt::Key_F10);key(Qt::Key_F10,Qt::NoModifier,false);accept->trigger();const auto mm=input.mapping(ConsoleProfile::MegaDrive,0);require(mm.keyboardBinding(t,0)==Qt::Key_F10&&!mm.keyboardBinding(t,1),"keyboard assign-all appended");}
    require(menu.activePage()==buttons,"keyboard assign-all incomplete");
    // Active source doesn't change hardware, and mouse bindings use the same two alternatives.
    openPlayer(0);choose(types,int(ControllerType::Mouse));choose(sources,2);target(buttons,0);
    auto* mouse=child<QMenu>(menu,"gamepadControlMouseButtons");options->actions()[1]->trigger();
    for(int b:{0,1,2}){options->actions().first()->trigger();mouse->actions()[b]->trigger();}
    m=input.mapping(ConsoleProfile::MegaDrive,0);require(m.mouseBinding(ControllerType::Mouse,0,0)==Qt::RightButton&&m.mouseBinding(ControllerType::Mouse,0,1)==Qt::MiddleButton,qPrintable(QStringLiteral("mouse alternatives wrong: type=%1 values=%2,%3 source=%4 page=%5").arg(int(input.controllerType(0))).arg(m.mouseBinding(ControllerType::Mouse,0,0)).arg(m.mouseBinding(ControllerType::Mouse,0,1)).arg(sources->menuAction()->text()).arg(menu.activePage()->objectName())));
    for(auto profile:{ConsoleProfile::MasterSystem,ConsoleProfile::GameGear,ConsoleProfile::SG1000,ConsoleProfile::Pico}){
        input.setProfile(profile);openPlayer(0);menu.openPage(types);
        require(types->actions().size()==(profile==ConsoleProfile::MasterSystem?5:2),"system device choices wrong");
        if(profile==ConsoleProfile::MasterSystem){
            for(int t:{int(ControllerType::LightPhaser),int(ControllerType::Paddle),int(ControllerType::SportsPad)}){choose(types,t);require(int(input.controllerType(0))==t,"SMS device not applied");}
            choose(adapters,int(ControllerAdapter::TeamPlayerBoth));
            require(input.adapter()==ControllerAdapter::TeamPlayerBoth && input.isConnected(7),"SMS Team Player selection failed");
            choose(adapters,int(ControllerAdapter::MasterTapBoth));openPlayer(7);choose(types,0);require(input.isConnected(7),"SMS eighth player missing");
        }
    }
    input.setProfile(ConsoleProfile::MegaDrive);openPlayer(0);choose(sources,1);openPlayer(0);
    if(const auto out=qEnvironmentVariable("KEGA_CONTROLS_SETTINGS_SCREENSHOT");!out.isEmpty()){
        QElapsedTimer timer;timer.start();while(timer.elapsed()<200){QApplication::processEvents();QThread::msleep(1);}require(menu.grab().save(out),"controls settings screenshot failed");
    }
    menu.openPage(sources);menu.navigate(MenuNavigation::Back);const auto objects=menu.findChildren<QObject*>().size();
    QElapsedTimer refreshClock;refreshClock.start();
    for(int i=0;i<200;++i){menu.openPage(sources);menu.navigate(MenuNavigation::Back);}
    std::printf("Controls source page: %.3f ms/open-close (200 cycles), %lld objects\n",refreshClock.nsecsElapsed()/200000000.0,static_cast<long long>(objects));
    require(menu.findChildren<QObject*>().size()==objects,"control pages accumulated objects");
    menu.hide();InputManager restored(path);require(restored.commandKey(FullscreenCommand)==(int(Qt::ALT)|int(Qt::Key_Return)),"keyboard command not persisted");
    require(restored.adapter(ConsoleProfile::MasterSystem)==ControllerAdapter::MasterTapBoth,"adapter not persisted");
}

void testGamepadInterface(const QString& corePath, const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"), QSettings::IniFormat);
    settings.setValue("achievements/enabled", false);settings.setValue("view/blarggFilter",0);
    settings.setValue("ui/startInGamepadMode",true);settings.sync();
    const auto settle=[](int ms=80){QElapsedTimer t;t.start();while(t.elapsed()<ms){QApplication::processEvents();QThread::msleep(1);}};
    const auto until=[&](auto done,const char* message){QElapsedTimer t;t.start();while(!done()&&t.elapsed()<5000)settle(5);require(done(),message);};
    EmulationSession session(corePath,dataPath);
    MainWindow window(session,dataPath,true);
    // Exercise Windows' native video boundary with real GL on X11 as well.
    if(qEnvironmentVariableIsSet("KEGA_TEST_NATIVE_VIDEO"))
        window.findChild<GameView*>()->setAttribute(Qt::WA_NativeWindow);
    window.show();window.activateWindow();settle();
    auto* menu=child<GamepadMenu>(window,"gamepadMenu");
    auto* toggle=child<QAction>(window,"gamepadModeAction");
    auto* theme=child<QAction>(window,"gamepadThemeAction");
    theme->trigger();require(menu->theme()==GamepadMenu::Theme::Light,"theme action did not cycle to light");
    settings.sync();require(settings.value("ui/gamepadTheme").toInt()==1,"theme did not persist");
    theme->trigger();require(menu->theme()==GamepadMenu::Theme::Dark,"theme action did not cycle to dark");
    theme->trigger();require(menu->theme()==GamepadMenu::Theme::Automatic,"theme action did not cycle to automatic");
    auto* input=window.findChild<InputManager*>();
    auto* view=window.findChild<GameView*>();
    auto presentationTrace=std::make_unique<UiPresentationTrace>(window,*menu,*view,dataPath);
    require(menu->parentWidget()==view,"couch UI must share the game's presentation surface");
    if(view->internalWinId()) {
        require(!menu->internalWinId()&&menu->nativeParentWidget()==view,
                "couch UI acquired a separate native presentation surface");
        require(!menu->library()->internalWinId(),"library acquired a separate native surface");
    }
    require(menu->isVisible() && toggle->isChecked() && !window.menuBar()->isVisible(),"startup gamepad mode missing");
    require(menu->library()&&menu->library()->isVisible(),"startup library absent");
    press(*menu,Qt::Key_Escape);settle();require(menu->isVisible()&&!menu->library()->isVisible(),"library Back did not return to menu");
    // Back without a loaded game stays in couch mode and returns to Library.
    press(*menu,Qt::Key_Escape);settle();
    require(menu->isVisible()&&menu->library()->isVisible()&&toggle->isChecked()&&!window.menuBar()->isVisible(),"empty root Back left couch mode");
    settings.sync();require(settings.value("ui/startInGamepadMode").toBool(),"empty root Back cleared mode preference");
    press(*menu,Qt::Key_Escape);menu->navigate(MenuNavigation::Next);
    press(*menu,Qt::Key_Escape);settle();
    require(menu->library()->isVisible()&&toggle->isChecked(),"empty System root Back left couch mode");
    // Switching to desktop remains an explicit command.
    toggle->trigger();settle();
    require(!menu->isVisible()&&!toggle->isChecked()&&window.menuBar()->isVisible(),"explicit desktop return failed");
    QByteArray rom(65536,0);qToBigEndian<quint32>(0xffff00,rom.data());
    for(int i=1;i<64;++i)qToBigEndian<quint32>(i==1?0x200:0x300,rom.data()+4*i);
    rom.replace(0x100,16,"SEGA MEGA DRIVE ");rom[0x1f0]='U';qToBigEndian<quint32>(65535,rom.data()+0x1a4);
    rom.replace(0x200,24,QByteArray::fromHex("46fc270033fc800400c0000433fc814400c0000446fc200060fe"));rom.replace(0x300,2,QByteArray::fromHex("4e73"));
    const auto path=QDir(dataPath).filePath("menu-fixture.md");QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write(rom)==rom.size(),"menu ROM write failed");f.close();
    bool paused=false;int frames=0;
    QObject::connect(&session,&EmulationSession::effectivePauseChanged,&window,[&](bool p){paused=p;});
    QObject::connect(&session,&EmulationSession::videoFrameReady,&window,[&]{++frames;});
    toggle->trigger();menu->library()->setRecent({path});menu->library()->selectPage(GamepadLibrary::Page::Recent);
    menu->library()->activateSelected();settle(700);require(session.hasGame()&&frames>5,"library did not launch the real core fixture");
    require(!menu->isVisible(),"library did not close after successful load");
    toggle->trigger();
    // Removal between listing and click must not send a load/close to the core.
    const auto removedPath=QDir(dataPath).filePath("removed-menu-fixture.md");QFile removedFile(removedPath);require(removedFile.open(QIODevice::WriteOnly)&&removedFile.write(rom)==rom.size(),"removed fixture write failed");removedFile.close();
    toggle->trigger();menu->showLibrary();menu->library()->setRecent({removedPath});menu->library()->selectPage(GamepadLibrary::Page::Recent);
    QFile::remove(removedPath);menu->library()->activateSelected();require(session.hasGame(),"deleted library entry closed the current game");
    toggle->trigger();const int beforeResume=frames;settle(120);require(frames>beforeResume,"current game did not resume after missing-entry error");
    window.activateWindow();view->setFocus();settle();
    // A colored synthetic game frame makes a missing background observable even
    // when the original test ROM itself has a black backdrop.
    session.setPaused(true);settle();
    QImage pattern(320,224,QImage::Format_RGB32);
    for(int y=0;y<pattern.height();++y)for(int x=0;x<pattern.width();++x)
        pattern.setPixel(x,y,qRgb(x<240?220:20,y<112?170:40,80));
    view->setFrame(pattern,4.0/3.0);settle();
    const auto gameImage=view->captureGameImage();require(!gameImage.isNull(),"game capture absent");
    toggle->trigger();settle();require(menu->isVisible()&&paused,"menu did not pause real session");
    menu->navigate(MenuNavigation::Up);require(menu->selectedAction()==child<QAction>(window,"gamepadExit"),"Exit is not the final root entry");
    menu->navigate(MenuNavigation::Up);require(menu->selectedAction()->text()=="Library","Library is not directly above Exit");
    menu->navigate(MenuNavigation::Down);menu->navigate(MenuNavigation::Confirm);
    require(menu->activePage(),"Exit confirmation page missing");
    require(menu->activePage()->property("gamepadHeading").toString()==Localization::text(QStringLiteral("Выйти из эмулятора?")),"Exit confirmation heading missing");
    require(menu->selectedAction()->text()=="Back",qPrintable(QStringLiteral("Exit default: ")+menu->selectedAction()->text()));
    menu->navigate(MenuNavigation::Confirm);require(!menu->activePage()&&window.isVisible(),"default confirmation did not cancel exit");
    menu->navigate(MenuNavigation::Down);
    const int stopped=frames;settle(120);require(frames==stopped,"frames continued under local menu pause");
    require(view->captureGameImage()==gameImage,"overlay contaminated native game capture");
    const QImage menuImage=menu->grab().toImage();
    if(const QString output=qEnvironmentVariable("KEGA_GAMEPAD_ROOT_SCREENSHOT");!output.isEmpty()) require(menuImage.save(output),"root screenshot failed");
    const QColor outside=menuImage.pixelColor(menuImage.width()*3/4,menuImage.height()/2);
    require(outside.red()>40 || outside.green()>40,"visible area outside menu lost game background");
    require(view->captureGameImage()==gameImage,"blur modified the original frame");
    if(const QString output=qEnvironmentVariable("KEGA_GAMEPAD_BACKDROP_SCREENSHOT");!output.isEmpty()) require(window.grab().save(output),"backdrop screenshot failed");
    session.setPaused(false); // The menu still owns the background-pause reason.

    // A configured Menu shortcut closes/reopens the couch menu, without desktop menus.
    input->setCommandKeys({{MenuCommand,Qt::Key_F10}});
    press(*menu,Qt::Key_F10);settle();require(!menu->isVisible()&&!paused&&frames>stopped,"menu command did not resume");
    session.setPaused(true);settle();press(*view,Qt::Key_F10);settle();require(menu->isVisible()&&paused,"paused game menu failed");
    press(*menu,Qt::Key_Escape);settle();const int manual=frames;settle(100);require(paused&&frames==manual,"closing menu cleared manual pause");
    session.setPaused(false);settle();press(*view,Qt::Key_Escape);settle();require(menu->isVisible(),"Escape did not open game menu");
    menu->navigate(MenuNavigation::Next);
    press(*menu,Qt::Key_Escape);settle();
    require(!menu->isVisible()&&!paused,"Escape from System root did not immediately resume game");
    press(*view,Qt::Key_Escape);settle();require(menu->isVisible(),"menu did not reopen after System Back");
    settings.sync();require(settings.value("ui/startInGamepadMode").toBool(),"selected couch mode was not remembered");
    // Exercise shortcut interception through the real MainWindow event filter,
    // not only by calling the menu directly. Alt+Enter must be captured here.
    auto* controlsRoot=child<QMenu>(window,"gamepadControls");
    auto* controlTypes=child<QMenu>(window,"gamepadControlTypes");
    auto* controlAdapters=child<QMenu>(window,"gamepadControlAdapters");
    menu->openPage(controlsRoot);controlsRoot->actions().first()->trigger();
    menu->openPage(controlAdapters);controlAdapters->actions()[1]->trigger();settle();
    require(input->adapter()==ControllerAdapter::TeamPlayerPort1,"real-session adapter change missing");
    controlAdapters->actions().first()->trigger();settle();require(input->adapter()==ControllerAdapter::None,"real-session adapter restore missing");
    menu->resetSelection();menu->openPage(controlsRoot);controlsRoot->actions().first()->trigger();
    auto* controlSources=child<QMenu>(window,"gamepadControlSources");menu->openPage(controlSources);controlSources->actions()[1]->trigger();
    auto* controlCommands=child<QMenu>(window,"gamepadControlCommands");menu->openPage(controlCommands);
    for(auto* a:controlCommands->actions())if(a->property("bindingTarget")==PauseCommand){a->trigger();break;}
    child<QMenu>(window,"gamepadControlBinding")->actions().first()->trigger();
    const bool fullBefore=window.isFullScreen();
    QKeyEvent altDown(QEvent::KeyPress,Qt::Key_Alt,Qt::AltModifier);QApplication::sendEvent(menu,&altDown);
    QKeyEvent enterDown(QEvent::KeyPress,Qt::Key_Return,Qt::AltModifier);QApplication::sendEvent(menu,&enterDown);
    QKeyEvent enterUp(QEvent::KeyRelease,Qt::Key_Return,Qt::AltModifier);QApplication::sendEvent(menu,&enterUp);
    QKeyEvent altUp(QEvent::KeyRelease,Qt::Key_Alt,Qt::NoModifier);QApplication::sendEvent(menu,&altUp);
    require(menu->activePage()==child<QMenu>(window,"gamepadControlCapture")&&window.isFullScreen()==fullBefore,"capture ran fullscreen shortcut");
    require(child<QAction>(window,"gamepadBindingAccept")->isEnabled(),"MainWindow chord interception failed");
    menu->navigate(MenuNavigation::Back);menu->resetSelection();
    // Disabled shared actions cannot execute; navigation sees later availability changes.
    auto* selected=menu->selectedAction();selected->setEnabled(false);int invoked=0;
    QObject::connect(selected,&QAction::triggered,&window,[&]{++invoked;});
    menu->navigate(MenuNavigation::Confirm);require(invoked==0&&menu->isVisible(),"disabled action bypassed");selected->setEnabled(true);
    // Couch pages operate the same actions as the desktop menus.
    auto* imagePage=child<QMenu>(window,"gamepadImageMenu");
    menu->openPage(imagePage);menu->navigate(MenuNavigation::Down);
    require(menu->selectedAction()->menu()==child<QMenu>(window,"aspectMenu"),"picture page lost shared aspect submenu");
    menu->navigate(MenuNavigation::Confirm);auto* aspectChoice=menu->selectedAction();
    menu->navigate(MenuNavigation::Down);auto* nextAspect=menu->selectedAction();menu->navigate(MenuNavigation::Confirm);
    require(nextAspect->text()==QStringLiteral("4:3") && nextAspect->isChecked() && !aspectChoice->isChecked() &&
            view->aspectMode()==GameView::AspectMode::FourThree && settings.value("view/aspect").toInt()==3,
            "couch 4:3 selection diverged from desktop settings");
    menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Back);
    // Controller picker uses the normal shader loader; errors remain in the
    // picker, and parameters share the desktop setting values.
    const QString shaderDir=DataFolders::path(dataPath,"shaders");QDir().mkpath(shaderDir);
    QFile shaderResource(":/shaders/refusion-dither.glsl");require(shaderResource.open(QIODevice::ReadOnly),"shader resource missing");
    const QString presetPath=QDir(shaderDir).filePath("picker-test.glsl");
    QFile shaderFile(presetPath);require(shaderFile.open(QIODevice::WriteOnly),"shader fixture open");shaderFile.write(shaderResource.readAll());shaderFile.close();
    auto* shaderLoad=child<QAction>(window,"shaderLoad");shaderLoad->trigger();settle(200);
    auto* picker=menu->filePicker();require(picker&&picker->isVisible()&&!QApplication::activeModalWidget(),"shader action opened native dialog in couch mode");
    auto selectPickerPath=[&](const QString& wanted){
        int row=-1;for(int i=0;i<picker->rows().size();++i)if(picker->rows()[i].path==wanted){row=i;break;}
        require(row>=0,"file absent from typed picker");menu->navigate(MenuNavigation::Down);
        for(int i=0;i<row;++i)menu->navigate(MenuNavigation::Down);
        menu->setConfirmPressed(true);menu->setConfirmPressed(false);settle(80);
    };
    selectPickerPath(presetPath);
    if(QGuiApplication::platformName()=="offscreen"||QGuiApplication::platformName()=="minimal"){
        require(picker->isVisible()&&view->shaderPreset().isEmpty()&&!QApplication::activeModalWidget(),"raster shader error did not stay in picker");
        menu->navigate(MenuNavigation::Back);
    }else{
        require(!picker->isVisible()&&view->shaderPreset()==presetPath,"controller shader load failed");
        auto* parameters=child<QMenu>(window,"gamepadShaderParameters");menu->openPage(parameters);
        require(!parameters->actions().isEmpty(),"couch shader parameters empty");
        const float priorValue=view->shaderParameters().first().value;
        menu->navigate(MenuNavigation::Left);
        require(menu->activePage()==parameters&&view->shaderParameters().first().value<priorValue,"Left did not adjust shared shader parameter");
        menu->navigate(MenuNavigation::Right);require(qAbs(view->shaderParameters().first().value-priorValue)<0.0001f,"shader parameter not restored");
        menu->navigate(MenuNavigation::Back);menu->openPage(parameters);
        require(menu->selectedAction()->property("shaderParameterId").isValid(),"rebuilt parameter page selected Back instead of first value");
        menu->navigate(MenuNavigation::Back);child<QAction>(window,"shaderOff")->trigger();
        require(!parameters->isEnabled(),"empty parameter menu stayed enabled");
    }
    // Availability is rechecked after asynchronous picking, not just at open.
    shaderLoad->trigger();settle(200);shaderLoad->setEnabled(false);selectPickerPath(presetPath);
    require(view->shaderPreset().isEmpty()&&!picker->isVisible(),"disabled action bypassed by picker callback");shaderLoad->setEnabled(true);
    const QString statePath=QDir(DataFolders::path(dataPath,"states")).filePath("picker-test.krs");
    QStringList fileErrors;int fileCompletions=0;
    const auto errorConnection=QObject::connect(&session,&EmulationSession::errorOccurred,&window,[&](const QString& e){fileErrors<<e;});
    const auto completionConnection=QObject::connect(&session,&EmulationSession::actionCompleted,&window,[&](const QString&){++fileCompletions;});
    session.saveStateToFile(statePath);until([&]{return QFileInfo::exists(statePath);},"state file save timed out");settle();fileCompletions=0;
    child<QAction>(window,"loadStateFileAction")->trigger();until([&]{return !picker->catalog()->browsing();},"typed browser timed out");
    require(picker->isVisible(),"state file action opened native picker");selectPickerPath(statePath);
    until([&]{return fileCompletions>0||!fileErrors.isEmpty();},"state file load completion timed out");require(fileErrors.isEmpty()&&!menu->isVisible()&&session.hasGame(),"controller state load failed");
    QObject::disconnect(errorConnection);QObject::disconnect(completionConnection);
    press(*view,Qt::Key_Escape);settle();
    auto* menuSounds=child<QAction>(window,"gamepadMenuSounds");
    require(menuSounds->isChecked()&&menu->soundsEnabled(),"menu sounds not enabled by default");
    menuSounds->trigger();require(!menu->soundsEnabled()&&!settings.value("ui/gamepadSounds").toBool(),"menu sound switch did not persist");
    menuSounds->trigger();require(menu->soundsEnabled(),"menu sounds did not re-enable");
    auto* lowPass=child<QAction>(window,"gamepadAudioLowPass");const bool oldLowPass=lowPass->isChecked();lowPass->trigger();
    settings.sync();require(settings.value("audio/lowPass").toBool()!=oldLowPass,"couch low-pass did not persist");lowPass->trigger();
    child<QAction>(window,"gamepadLatency1")->trigger();settings.sync();require(settings.value("audio/latencyProfile").toInt()==1,"couch latency not applied");child<QAction>(window,"gamepadLatency0")->trigger();
    auto* savePage=child<QMenu>(window,"gamepadSlotsMenu");int detailResponses=0;
    QObject::connect(&session,&EmulationSession::stateSlotDetailsReady,&window,[&](quint64,unsigned,const QVector<qint64>&){++detailResponses;});
    menu->resetSelection();
    for(int i=0;i<20&&menu->selectedAction()!=savePage->menuAction();++i)menu->navigate(MenuNavigation::Down);
    require(menu->selectedAction()==savePage->menuAction(),"root slot selector missing");
    const int initialSlot=settings.value("emulation/slot",0).toInt();
    menu->navigate(MenuNavigation::Right);
    require(settings.value("emulation/slot").toInt()==(initialSlot+1)%10&&!menu->activePage(),"Right did not change quick slot in root");
    menu->navigate(MenuNavigation::Left);
    require(settings.value("emulation/slot").toInt()==initialSlot&&!menu->activePage(),"Left did not restore quick slot in root");
    for(int i=0;i<10;++i)menu->navigate(MenuNavigation::Left);
    require(settings.value("emulation/slot").toInt()==initialSlot,"quick slot wrap failed");
    settle(150);require(detailResponses==0,"root slot changes fetched full slot metadata");
    menu->navigate(MenuNavigation::Confirm);settle(150);require(menu->activePage()==savePage&&detailResponses==1,"slot metadata not explicitly requested once");
    auto* slotZero=savePage->actions().first()->menu();require(slotZero->title().contains("Empty"),"empty slot not labeled");
    menu->navigate(MenuNavigation::Confirm);require(menu->activePage()==slotZero,"slot detail did not open");
    require(!slotZero->actions()[1]->isEnabled(),"empty slot load enabled");
    menu->navigate(MenuNavigation::Confirm);settle(250);require(!menu->isVisible(),"slot save did not return to game");
    press(*view,Qt::Key_Escape);settle();menu->openPage(savePage);settle(150);
    require(!slotZero->title().contains("Empty")&&!slotZero->title().contains("Occupied"),"saved slot has no file date");
    const auto previewPath=slotZero->property("previewPath").toString();
    until([&]{return QFileInfo::exists(previewPath+".preview.png");},"real-core slot thumbnail not saved");
    menu->library()->catalog()->requestImages({previewPath});until([&]{return menu->library()->catalog()->idle();},"thumbnail read did not finish");
    require(menu->library()->catalog()->image(previewPath)&&!menu->library()->catalog()->image(previewPath)->isNull(),"real-core thumbnail not readable");
    menu->navigate(MenuNavigation::Confirm);settle();menu->navigate(MenuNavigation::Down);
    require(menu->selectedAction()==slotZero->actions()[1]&&menu->selectedAction()->isEnabled(),"saved slot cannot be loaded");
    menu->navigate(MenuNavigation::Confirm);settle(250);require(session.hasGame()&&!menu->isVisible(),"slot restore failed");
    press(*view,Qt::Key_Escape);settle();menu->openPage(savePage);settle(150);
    const int settledResponses=detailResponses;settle(250);require(detailResponses==settledResponses,"slot metadata polled while idle");
    if(const QString output=qEnvironmentVariable("KEGA_GAMEPAD_SLOTS_SCREENSHOT");!output.isEmpty()) require(window.grab().save(output),"slots screenshot failed");
    menu->navigate(MenuNavigation::Back);
    window.setFullscreenMode(true);settle();require(menu->isVisible()&&menu->hasFocus()&&!window.menuBar()->isVisible(),"fullscreen lost gamepad focus");
    // Opening the aspect page only changes the couch panel, not the video
    // mode, native window lifetime, application focus or desktop QMenus.

    auto* aspectPage=child<QMenu>(window,"aspectMenu");
    menu->resetSelection();menu->navigate(MenuNavigation::Next);settle();
    struct SurfaceEvents : QObject {
        int changes=0;
        bool eventFilter(QObject*,QEvent* e) override {
            switch(e->type()){
            case QEvent::Hide:case QEvent::Show:case QEvent::Resize:
            case QEvent::WinIdChange:case QEvent::PlatformSurface:
            case QEvent::WindowActivate:case QEvent::WindowDeactivate:++changes;break;
            default:break;
            }return false;
        }
    } surfaceEvents;
    window.installEventFilter(&surfaceEvents);view->installEventFilter(&surfaceEvents);
    auto* gpu=view->findChild<QWidget*>("gpuVideo");if(gpu)gpu->installEventFilter(&surfaceEvents);
    if(gpu)require(view->children().indexOf(gpu)<view->children().indexOf(menu),
                   "GPU child covers the couch UI");
    // Check the actual combined widget image, not just visibility flags.
    settle(180);
    const auto combined=view->grab().toImage();
    const auto overlay=menu->grab().toImage();
    require(combined.size()==overlay.size(),"combined menu capture size differs");
    for(int y=40;y<200;y+=25)for(int x=30;x<200;x+=25)
        require(combined.pixel(x,y)==overlay.pixel(x,y),"composited menu differs from its painted panel");
    if (auto* gl = qobject_cast<QOpenGLWidget*>(gpu); gl && gl->isValid()) {
        // Force Qt's normal deferred font eviction at a deterministic point.
        // It must not manufacture offscreen surfaces to destroy glyph VAOs.
        struct CleanupSurfaces : QObject {
            int count = 0;
            bool eventFilter(QObject* object, QEvent* event) override {
                if (event->type() == QEvent::PlatformSurface &&
                    qobject_cast<QOffscreenSurface*>(object)) ++count;
                return false;
            }
        } cleanupSurfaces;
        menu->update(); view->update(); settle();
        qApp->installEventFilter(&cleanupSurfaces);
        QElapsedTimer cleanupClock; cleanupClock.start();
        QFont::cleanup(); // Test only: production keeps Qt's normal cache policy.
        const auto cleanupNs = cleanupClock.nsecsElapsed();
        qApp->removeEventFilter(&cleanupSurfaces);
        std::printf("Font eviction: %d auxiliary surface events, %.3f ms\n",
                    cleanupSurfaces.count, cleanupNs / 1e6);
        require(cleanupSurfaces.count == 0, "font eviction created temporary GL surfaces");
        view->update(); menu->update(); settle();
        const auto afterCleanup = view->grab().toImage();
        for(int y=40;y<200;y+=25)for(int x=30;x<200;x+=25)
            require(afterCleanup.pixel(x,y)==overlay.pixel(x,y),"font eviction corrupted composed menu");
    }
    int aspectFocusChanges=0;
    auto aspectFocus=QObject::connect(qApp,&QApplication::focusChanged,&window,[&](QWidget*,QWidget*){++aspectFocusChanges;});
    const auto originalAspect=view->aspectMode();qint64 maxOpenNs=0;
    for(int i=0;i<64;++i){
        menu->openPage(imagePage);settle(i%4==0?1:20);
        QElapsedTimer clock;clock.start();menu->openPage(aspectPage);maxOpenNs=std::max(maxOpenNs,clock.nsecsElapsed());
        settle(i%3==0?1:20);
        require(menu->activePage()==aspectPage&&!aspectPage->isVisible()&&!imagePage->isVisible()&&
                !QApplication::activePopupWidget()&&view->aspectMode()==originalAspect,"aspect page changed video or opened desktop popup");
        menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Back);
    }
    QObject::disconnect(aspectFocus);window.removeEventFilter(&surfaceEvents);view->removeEventFilter(&surfaceEvents);
    if(gpu)gpu->removeEventFilter(&surfaceEvents);
    require(surfaceEvents.changes==0&&aspectFocusChanges==0,"opening aspect pages changed video surfaces or focus");
    std::printf("Aspect submenu: 64 openings, maximum %.3f ms, no focus/surface changes\n",maxOpenNs/1e6);
    const auto presentationLog=QDir(dataPath).filePath("diagnostics/menu-flicker.log");
    QByteArray presentation;
    until([&]{QFile f(presentationLog);if(f.open(QIODevice::ReadOnly))presentation=f.readAll();
        return presentation.contains("page-open")&&(!gpu||(presentation.contains("compose-begin")&&presentation.contains("frame-swapped")&&presentation.contains("gl-context")));},
        "automatic real-window trace missed navigation/GL composition");


    // Repeated keyboard scrolling, including key repeats against both shelf
    // ends, must keep native focus on the library, not the covered video.
    QStringList recentFixtures;
    for(int i=0;i<12;++i){
        const auto fixture=QDir(dataPath).filePath(QString("focus-shelf-%1.md").arg(i));
        QFile f(fixture);require(f.open(QIODevice::WriteOnly)&&f.write(rom)==rom.size(),"shelf fixture write failed");
        recentFixtures.push_back(fixture);
    }
    menu->showLibrary();auto* shelf=menu->library();
    shelf->setRecent(recentFixtures);shelf->selectPage(GamepadLibrary::Page::Recent);settle();
    require(shelf->rows().size()==12&&shelf->hasFocus(),"focus shelf fixture incomplete");
    int focusChanges=0;
    const auto focusConnection=QObject::connect(qApp,&QApplication::focusChanged,&window,[&](QWidget*,QWidget*){++focusChanges;});
    for(int sweep=0;sweep<8;++sweep)for(int step=0;step<24;++step){
        const int key=(sweep%2)?Qt::Key_Left:Qt::Key_Right;
        QKeyEvent down(QEvent::KeyPress,key,Qt::NoModifier,{},step>0);
        QApplication::sendEvent(QApplication::focusWidget(),&down);
        QKeyEvent up(QEvent::KeyRelease,key,Qt::NoModifier);
        QApplication::sendEvent(QApplication::focusWidget(),&up);settle(2);
        require(shelf->hasFocus()&&window.isActiveWindow()&&!view->hasFocus()&&
                !window.menuBar()->isVisible()&&!QApplication::activePopupWidget(),"shelf keyboard scroll escaped couch focus");
    }
    QObject::disconnect(focusConnection);require(focusChanges==0,"shelf scrolling changed Qt focus");
    window.setFullscreenMode(false);settle();require(shelf->hasFocus(),"fullscreen transition lost active library focus");
    press(*shelf,Qt::Key_Escape);settle();require(menu->hasFocus(),"library Back lost menu focus");
    window.setFullscreenMode(false);settle();require(menu->isVisible()&&!window.menuBar()->isVisible(),"windowed transition restored desktop menu in couch mode");
    for(const QSize size:{QSize(640,480),QSize(1280,720),QSize(1280,800),QSize(1920,1080),QSize(3840,2160)}) {
        window.resize(size);settle(20);require(menu->size()==view->size(),"overlay bounds differ from game view");
        require(menu->selectedAction()!=nullptr,"resize lost selection");
    }
    window.resize(1280,800);settle();
    if(const QString output=qEnvironmentVariable("KEGA_GAMEPAD_SCREENSHOT");!output.isEmpty()) require(window.grab().save(output),"menu screenshot failed");
    // Hidden UI has no timer/refresh loop; repeated transitions reuse one widget.
    for(int i=0;i<30;++i){toggle->trigger();toggle->trigger();}
    require(window.findChildren<GamepadMenu*>().size()==1,"menu widgets accumulated");
    toggle->trigger();settle();require(!menu->isVisible()&&window.menuBar()->isVisible(),"final desktop return failed");
    settings.sync();require(!settings.value("ui/startInGamepadMode").toBool(),"desktop mode was not remembered");
    toggle->trigger();settle();
    const bool checkUpdates=settings.value("updates/checkOnStartup",true).toBool();
    QTimer::singleShot(30,&window,[&]{
        auto* dialog=child<QDialog>(window,"emulatorSettingsDialog");require(!dialog->isVisible(),"settings opened a desktop window");
        auto* root=menu->activePage();require(root&&root->actions().first()->menu(),"couch settings missing");
        menu->openPage(root->actions().first()->menu());
        auto* field=menu->activePage()->findChild<QAction*>("checkUpdatesOnStartup");require(field,"shared settings field missing");field->trigger();
        QTimer::singleShot(200,dialog,[&,dialog]{
            if(const auto shot=qEnvironmentVariable("KEGA_GAMEPAD_SETTINGS_SCREENSHOT");!shot.isEmpty())menu->grab().save(shot);
            menu->navigate(MenuNavigation::Back);
            for(auto* a:menu->activePage()->actions())require(a->text()!=Localization::text(QStringLiteral("ОК"))&&a->text()!=Localization::text(QStringLiteral("Отмена")),"settings still require OK/Cancel");
            menu->navigate(MenuNavigation::Back);
        });
    });
    child<QAction>(window,"gamepadSettings")->trigger();settings.sync();require(settings.value("updates/checkOnStartup").toBool()!=checkUpdates,"settings draft not applied");
    require(menu->hasFocus(),"closing couch settings moved focus to covered game video");
    // Exercise lazy projection through the actual settings navigation.
    QTimer::singleShot(0,&window,[&]{
        auto* root=menu->activePage();QMenu* packs=nullptr;
        for(auto* a:root->actions())if(a->menu()&&a->menu()->property("gamepadSettingsIndex").toInt()==10)packs=a->menu();
        require(packs,"packs missing from gamepad settings");
        menu->openPage(packs);settle(300);
        require(packs->actions().size()>=5 && packs->actions().at(0)->menu(),"pack groups missing");
        auto* pages=packs->findChild<QMenu*>("pico-pages");
        require(pages&&packs->findChild<QMenu*>("pico-zones")&&packs->findChild<QMenu*>("library-media"),"pack folder menus missing");
        if(const auto shot=qEnvironmentVariable("KEGA_PACKS_SCREENSHOT");!shot.isEmpty())menu->grab().save(shot);
        menu->openPage(pages);
        require(pages->findChild<QAction*>("choosePackFolder")&&pages->findChild<QAction*>("defaultPackFolder"),"pack folder controls missing");
        const auto extracted=QDir(dataPath).filePath("extracted");
        const auto inner=extracted+"/data/pico-pages";
        require(QDir().mkpath(inner+"/game"),"create Pico folder fixture");
        QFile manifest(inner+"/game/pack.ini");require(manifest.open(QIODevice::WriteOnly),"create Pico manifest");
        manifest.write("[pack]\nversion=2\n");manifest.close();
        QTimer::singleShot(0,menu,[&]{
            require(menu->filePicker()&&menu->filePicker()->isVisible(),"pack picker missing");
            emit menu->filePicker()->fileSelected(extracted);
        });
        pages->findChild<QAction*>("choosePackFolder")->trigger();
        require(DataFolders::path(dataPath,"pico-pages")==inner,"unpacked archive did not select nested pages");
        pages->findChild<QAction*>("defaultPackFolder")->trigger();
        require(DataFolders::path(dataPath,"pico-pages")==DataFolders::defaultPath(dataPath,"pico-pages"),"default folder not applied");
        require(QFileInfo::exists(manifest.fileName()),"reset deleted selected files");
        auto* enabled=pages->actions().first();
        const bool before=enabled->isChecked();enabled->trigger();settings.sync();
        require(settings.value("packs/picoPagesEnabled",true).toBool()!=before,"Pico toggle not applied");
        enabled->trigger();require(enabled->isChecked()==before,"Pico toggle not restored");
        menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Back);
        menu->openPage(packs);
        require(packs->findChildren<QMenu*>("pico-pages").size()==1,"reopening duplicated pack menus");
        menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Back);
    });
    child<QAction>(window,"gamepadSettings")->trigger();
    // The complete existing network settings page is projected, including bans.
    QTimer::singleShot(0,&window,[&]{
        auto* dialog=child<QDialog>(window,"emulatorSettingsDialog");auto* root=menu->activePage();QMenu* network=nullptr;
        for(auto* a:root->actions())if(a->menu()&&a->menu()->property("gamepadSettingsIndex").toInt()==8)network=a->menu();
        require(network,"network settings missing from couch UI");menu->openPage(network);
        auto* original=child<NetplaySettingsPage>(*dialog,"netplaySettingsPage");
        original->setBannedPeers(QJsonArray{QJsonObject{{"persistent",true},{"fingerprint","test-peer-fingerprint"},{"nickname","Banned fixture"}}});
        auto* bans=child<QMenu>(*network,"netplayPermanentBans");menu->openPage(bans);
        require(bans->actions().size()==1&&bans->actions().first()->text().contains("Banned fixture"),"ban list not projected");bans->actions().first()->trigger();
        require(menu->activePage()==network&&bans->title().contains("Banned fixture"),"selected ban not identified");
        QString unbanned;QObject::connect(original,&NetplaySettingsPage::unbanRequested,dialog,[&](const QString& id){unbanned=id;});
        child<QAction>(*network,"netplayUnban")->trigger();require(unbanned=="test-peer-fingerprint","unban did not use existing settings action");
        QTimer::singleShot(0,menu,[&]{emit menu->filePicker()->fileSelected("Couch player");});child<QAction>(*network,"netplayNickname")->trigger();
        require(original->nickname()=="Couch player","nickname input lost");menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Back);
    });
    child<QAction>(window,"gamepadSettings")->trigger();settings.sync();require(settings.value("netplay/nickname").toString()=="Couch player","couch nickname did not persist");
    QTimer::singleShot(0,&window,[&]{
        auto* lobby=child<NetplayLobby>(window,"netplayLobby");auto* address=child<QLineEdit>(*lobby,"netplayAdvertisedAddress");
        address->setText("127.0.0.1");QTcpServer port;require(port.listen(QHostAddress::LocalHost,0),"free port unavailable");const auto number=port.serverPort();port.close();
        child<QSpinBox>(*lobby,"netplayCreatePort")->setValue(number);lobby->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    child<QAction>(window,"netplayCreateAction")->trigger();settle();
    require(menu->activePage()==child<QMenu>(window,"gamepadNetplayLobby")&&!child<NetplayLobby>(window,"netplayLobby")->isVisible(),"MainWindow opened native lobby");
    int onlineFrames=0;auto onlineFramesConnection=QObject::connect(&session,&EmulationSession::videoFrameReady,&window,[&]{++onlineFrames;});
    until([&]{return onlineFrames>=8;},"couch lobby paused the online game");
    if(const auto shot=qEnvironmentVariable("KEGA_GAMEPAD_NETWORK_SCREENSHOT");!shot.isEmpty())menu->grab().save(shot);
    child<QAction>(*menu,"netplayLeave")->trigger();settle();require(session.hasGame(),"host leave closed its game");
    QObject::disconnect(onlineFramesConnection);

    toggle->trigger();settle();
    const QString moviePath=QDir(DataFolders::path(dataPath,"movies")).filePath("picker-test.krm");
    QDir().mkpath(QFileInfo(moviePath).absolutePath());
    int movieStatus=0;
    const auto movieConnection=QObject::connect(&session,&EmulationSession::movieStatusChanged,&window,[&](int mode,const QString&,quint64,quint64,double){movieStatus=mode;});
    toggle->trigger();settle();
    QTimer::singleShot(100,&window,[&]{require(menu->filePicker()&&menu->filePicker()->isVisible(),"record output picker missing");emit menu->filePicker()->fileSelected(moviePath);});
    child<QAction>(window,"movieRecord")->trigger();
    until([&]{return movieStatus==1;},"movie recording did not start");require(!menu->isVisible(),"recording retained couch pause");settle(350);
    press(*view,Qt::Key_Escape);settle();menu->openPage(controlsRoot);controlsRoot->actions().first()->trigger();menu->openPage(controlTypes);
    for(auto* a:controlTypes->actions())require(!a->isEnabled(),"recording allowed hardware mutation through couch menu");
    toggle->trigger();settle();
    session.stopMovie();until([&]{return movieStatus==0&&!session.movieFileOperationPending()&&QFileInfo::exists(moviePath);},"movie recording did not finish saving");
    toggle->trigger();settle();child<QAction>(window,"moviePlay")->trigger();until([&]{return !picker->catalog()->browsing();},"typed browser timed out");
    require(picker->isVisible(),"movie action opened native picker");selectPickerPath(moviePath);
    until([&]{return movieStatus==2;},"movie playback did not start from picker");require(!menu->isVisible(),"movie playback retained menu pause");
    session.stopMovie();until([&]{return movieStatus==0;},"movie playback did not stop");QObject::disconnect(movieConnection);
    toggle->trigger();settle();
    session.closeGame();settle(150);
    toggle->trigger();settle();require(menu->library()->isVisible(),"no-game couch entry did not open library");
    menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Down);
    require(menu->selectedAction()==child<QAction>(window,"gamepadExit"),"no-game Library selection did not restore");
    menu->navigate(MenuNavigation::Confirm);menu->navigate(MenuNavigation::Down);menu->navigate(MenuNavigation::Confirm);settle();
    require(!window.isVisible(),"confirmed Exit did not close emulator window");
}

// Recreate the actual main window/session against the same temporary settings.
// Closing fullscreen must retain the ordinary geometry for Alt+Enter next time.
void testFullscreenPersistence() {
    const auto settle = [] {
        QElapsedTimer timer; timer.start();
        while (timer.elapsed() < 80) {
            QCoreApplication::processEvents();
            QThread::msleep(1);
        }
    };
    for (bool couch : {false, true}) {
        QTemporaryDir data;
        require(data.isValid(), "fullscreen settings directory unavailable");
        const QString path = data.filePath(QStringLiteral("settings.ini"));
        {
            QSettings settings(path, QSettings::IniFormat);
            settings.setValue("ui/startInGamepadMode", couch);
            settings.setValue("achievements/enabled", false);
        }
        QSize normalSize;
        {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            window.resize(680, 480); window.show(); settle();
            require(!window.isFullScreen(), "fresh settings unexpectedly start fullscreen");
            normalSize = window.size();
            window.setFullscreenMode(true); settle();
            require(window.close(), "fullscreen close rejected");
        }
        require(QSettings(path, QSettings::IniFormat).value("window/fullscreen").toBool(),
                "fullscreen preference was not saved on close");
        {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            window.show(); settle();
            require(window.isFullScreen() && !window.isMainMenuVisible(),
                    "restart did not restore fullscreen and hide desktop menu");
            window.setFullscreenMode(false); settle();
            require(!window.isFullScreen() && window.size() == normalSize,
                    "fullscreen restart lost ordinary window dimensions");
            require(window.isMainMenuVisible() == !couch,
                    "leaving restored fullscreen broke the chosen menu mode");
            require(window.close(), "windowed close rejected");
        }
        require(!QSettings(path, QSettings::IniFormat).value("window/fullscreen").toBool(),
                "windowed preference was not saved on close");
        {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            window.show(); settle();
            require(!window.isFullScreen() && window.size() == normalSize,
                    "windowed restart restored stale fullscreen or dimensions");
            window.close();
        }
    }
}

static void testCouchPadRouting(const QString& corePath,const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"),QSettings::IniFormat);
    settings.setValue("achievements/enabled",false);settings.setValue("updates/checkOnStartup",false);
    settings.setValue("ui/startInGamepadMode",true);settings.setValue("input/backgroundGamepad",true);settings.sync();
    EmulationSession session(corePath,dataPath);MainWindow window(session,dataPath,true);window.show();window.activateWindow();
    auto* menu=window.findChild<GamepadMenu*>();auto* input=window.findChild<InputManager*>();
    auto settle=[](int ms=100){QElapsedTimer t;t.start();while(t.elapsed()<ms){QApplication::processEvents();QThread::msleep(1);}};
    VirtualControlsPad pad;settle(150);menu->navigate(MenuNavigation::Back);menu->navigate(MenuNavigation::Next);
    auto* settingsAction=child<QAction>(window,"gamepadSettings");
    for(int i=0;i<30&&menu->selectedAction()!=settingsAction;++i)menu->navigate(MenuNavigation::Down);
    require(menu->selectedAction()==settingsAction,"settings action not reachable");
    bool settingsOpened=false,settingsNavigated=false,finished=false;QPointer<QAction> first;
    // Deliberately use the real 8-ms polling timer. Calling input.poll() from the
    // injector would conceal a timeout stuck inside a nested settings event loop.
    QTimer injector;int step=0;injector.setInterval(100);
    QObject::connect(&injector,&QTimer::timeout,&window,[&]{
        switch(step++) {
        case 0:pad.button(0,true);break;
        case 1:pad.button(0,false);break;
        case 2:settingsOpened=menu->activePage()!=nullptr;first=menu->selectedAction();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_DOWN);break;
        case 3:SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_CENTERED);break;
        default:settingsNavigated=first&&menu->selectedAction()!=first;injector.stop();if(menu->activePage())menu->navigate(MenuNavigation::Back);finished=true;break;
        }
    });injector.start();QElapsedTimer deadline;deadline.start();while(!finished&&deadline.elapsed()<5000)settle(5);
    require(finished&&settingsOpened,"gamepad did not open settings");
    QMenu probe;probe.addAction("First");probe.addAction("Second");probe.addAction("Third");menu->openPage(&probe);settle();
    QWidget outside;outside.setWindowTitle("Focus test");outside.show();outside.activateWindow();settle(150);require(!window.isActiveWindow(),"background focus fixture failed");
    auto* before=menu->selectedAction();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_DOWN);settle();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_CENTERED);settle();
    const bool backgroundMoved=menu->selectedAction()!=before;
    input->setBackgroundGamepadEnabled(false);settle();before=menu->selectedAction();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_DOWN);settle();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_CENTERED);settle();
    require(menu->selectedAction()==before,"disabled background preference still navigates");
    input->setBackgroundGamepadEnabled(true);settle();
    QDialog modal(&window);modal.setModal(true);modal.show();settle();before=menu->selectedAction();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_DOWN);settle();SDL_JoystickSetVirtualHat(pad.joystick,0,SDL_HAT_CENTERED);settle();
    require(menu->selectedAction()==before,"modal window did not block couch navigation");modal.close();outside.close();window.activateWindow();settle();
    std::printf("Couch routing: settings opened=%d navigation=%d background=%d\n",settingsOpened,settingsNavigated,backgroundMoved);
    require(settingsNavigated,"settings opened from gamepad stopped polling");require(backgroundMoved,"background preference did not enable menu navigation");
    before=menu->selectedAction();input->menuNavigated(MenuNavigation::Down);input->setMenuNavigation(false);settle();
    require(menu->selectedAction()==before,"cancelled queued navigation reached a new context");
    press(*menu,Qt::Key_Down);require(menu->selectedAction()!=before,"keyboard navigation regressed");
    menu->dismissPage(&probe);session.shutdown();
}

static void testNetworkRecent(const QString& corePath,const QString& dataPath) {
    QSettings settings(QDir(dataPath).filePath("settings.ini"),QSettings::IniFormat);
    settings.setValue("achievements/enabled",false);settings.setValue("updates/checkOnStartup",false);
    const QString ordinary=QDir(dataPath).filePath("ordinary.md");
    const QString network=QDir(dataPath).filePath("netplay/downloads/v2-0123456789abcdef0123456789abcdef/game/game.md");
    const QString stale=QDir(dataPath).filePath("netplay/downloads/v2-abcdef0123456789abcdef0123456789/gone.md");
    const QString similar=QDir(dataPath).filePath("netplay/downloads-backup/local.md");
    auto rom=picoFixture();rom.replace(0x100,16,QByteArray("SEGA MEGA DRIVE  ",16));
    for(const auto& path:{ordinary,network,similar}){QDir().mkpath(QFileInfo(path).absolutePath());QFile f(path);require(f.open(QIODevice::WriteOnly)&&f.write(rom)==rom.size(),"recent ROM fixture");}
    settings.setValue("recent/files",QStringList{network,stale,ordinary,similar});settings.sync();
    EmulationSession session(corePath,dataPath);MainWindow window(session,dataPath,true);window.show();
    auto recent=[&]{settings.sync();return settings.value("recent/files").toStringList();};
    require(recent()==QStringList{ordinary,similar},"old network ROM entries survived recent-list migration");
    auto* menu=window.findChild<GamepadMenu*>();auto* library=menu->library();
    auto verifyShelf=[&]{menu->showLibrary();library->selectPage(GamepadLibrary::Page::Recent);QApplication::processEvents();require(library->rows().size()==2,"network ROM appeared on recent shelf");for(const auto& row:library->rows())require(row.path!=network,"temporary ROM on shelf");menu->hide();};
    verifyShelf();
    QString loaded;QObject::connect(&session,&EmulationSession::gameLoaded,&window,[&](const QString& path){loaded=path;});
    auto open=[&](const QString& path){loaded.clear();window.openRom(path);QElapsedTimer timer;timer.start();while(loaded!=path&&timer.elapsed()<10000){QApplication::processEvents();QThread::msleep(1);}require(loaded==path&&session.hasGame(),"recent fixture failed to load");};
    open(network);require(recent()==QStringList{ordinary,similar},"received ROM added to recents");verifyShelf();
    open(similar);require(recent()==QStringList{similar,ordinary},"ordinary ROM incorrectly excluded by folder prefix");
    open(ordinary);require(recent()==QStringList{ordinary,similar},"ordinary ROM ordering changed");
    require(DataFolders::isSessionTemporaryPath(dataPath,stale),"removed network path not recognized");
    require(!DataFolders::isSessionTemporaryPath(dataPath,similar),"sibling folder classified as temporary");
#ifdef Q_OS_WIN
    require(DataFolders::isSessionTemporaryPath(dataPath,QDir::toNativeSeparators(network).toUpper()),"Windows path separators/case not recognized");
#endif
    session.closeGame();session.shutdown();
    std::puts("PASS recent network ROM: old entries removed, received ROM excluded, desktop/gamepad lists agree, local ROM history preserved");
}

#include "GamepadAcceptance.h"
#include "GamepadLuaTests.h"

int main(int argc, char** argv) {
    PresentationTraceApplication app(argc, argv);
    app.setQuitOnLastWindowClosed(false);
    try {
        require(argc > 1, "project root argument is required");
        QTemporaryDir data;
        require(data.isValid(), "temporary data directory unavailable");
        const QString settingsPath = QDir(data.path()).filePath(QStringLiteral("settings.ini"));
        {
            QSettings settings(settingsPath, QSettings::IniFormat);
            settings.setValue(QStringLiteral("ui/language"), QStringLiteral("en"));
            settings.setValue(QStringLiteral("view/blarggFilter"), 1); // Legacy monochrome.
            settings.sync();
        }
        Localization::initialize(QString::fromLocal8Bit(argv[1]), data.path());
        require(Localization::currentLanguage() == QLatin1String("en"),
                "English catalog did not load");

        if (app.arguments().contains(QStringLiteral("--couch-lua"))) {
            testGamepadLua(data.path());return 0;
        }

        if (app.arguments().contains(QStringLiteral("--couch-lua-session"))) {
            require(argc==4,"Lua session test needs core");testGamepadLuaSession(QString::fromLocal8Bit(argv[2]),data.path());return 0;
        }

        if (app.arguments().contains(QStringLiteral("--couch-acceptance"))) {
            require(argc==4,"acceptance requires core");testCouchAcceptance(QString::fromLocal8Bit(argv[2]),data.path());return 0;
        }

        if (app.arguments().contains(QStringLiteral("--couch-pad-routing"))) {
            require(argc==4,"couch pad routing test requires core");testCouchPadRouting(QString::fromLocal8Bit(argv[2]),data.path());return 0;
        }

        if (app.arguments().contains(QStringLiteral("--netplay-recent"))) {
            require(argc==4,"recent network ROM test requires core");testNetworkRecent(QString::fromLocal8Bit(argv[2]),data.path());return 0;
        }

        if (app.arguments().contains(QStringLiteral("--fullscreen-persistence"))) {
            testFullscreenPersistence();
            std::puts("Fullscreen/windowed restart and normal geometry: desktop and gamepad UI passed");
            return 0;
        }

        if (app.arguments().contains(QStringLiteral("--gamepad-ui"))) {
            require(argc==4,"gamepad UI test requires core path");
            testMenuAppearance();
            testMenuBackdrop();
            testMenuPages();
            testMenuCascade();testPresentationTrace();testMenuTextScroll();testMenuSliding();testMenuBottomEntry();testCouchControls();
    testCouchHardwareAndKeyboard();
            testGamepadInterface(QString::fromLocal8Bit(argv[2]),data.path());
            if(const auto archive=qEnvironmentVariable("KEGA_NETWORK_ARCHIVE_FIXTURE");!archive.isEmpty()){
                QTemporaryDir own;QSettings cfg(own.filePath("settings.ini"),QSettings::IniFormat);
                cfg.setValue("ui/startInGamepadMode",true);cfg.setValue("updates/checkOnStartup",false);cfg.setValue("achievements/enabled",false);cfg.sync();
                EmulationSession session(QString::fromLocal8Bit(argv[2]),own.path());MainWindow window(session,own.path());window.show();
                QEventLoop ready;QTimer::singleShot(100,&ready,&QEventLoop::quit);ready.exec();auto* menu=child<GamepadMenu>(window,"gamepadMenu");
                bool selected=false;QString content;
                QObject::connect(&session,&EmulationSession::gameLoaded,&window,[&](const QString&,double,const QString& name){content=name;});
                QTimer::singleShot(0,&window,[&]{
                    require(menu->isVisible()&&menu->isEnabled(),"archive selection blocked gamepad input");auto* form=menu->activePage();require(form,"archive couch form missing");
                    auto* list=child<QMenu>(*form,"archiveGameList");menu->openPage(list);require(list->actions().size()==2,"archive entries lost");list->actions().last()->trigger();
                    require(menu->activePage()==form,"archive choice did not return to form");
                    for(auto* a:form->actions())if(a->text()==Localization::text(QStringLiteral("Загрузить"))){selected=true;a->trigger();return;}
                    require(false,"archive Load action missing");
                });
                window.openRom(archive);QElapsedTimer timer;timer.start();while(content.isEmpty()&&timer.elapsed()<5000){QApplication::processEvents();QThread::msleep(1);}
                require(selected&&content=="Second.md"&&session.hasGame()&&!menu->isVisible(),"archive game failed to load from couch form");
            }

            std::puts("gamepad interface: navigation, shared actions, pause, capture, fullscreen, reuse passed");return 0;
        }
        if (app.arguments().contains(QStringLiteral("--shader-migration"))) {
            testShaderMigration();
            std::puts("Dither menu, exact built-in migration, parameters, custom presets and Blargg persistence passed");
            return 0;
        }

        if (app.arguments().contains(QStringLiteral("--folders"))) {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            bool portableDefault = false;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = window.findChild<QDialog*>("emulatorSettingsDialog");
                if (!dialog) return;
                auto* nav = dialog->findChild<QListWidget*>("settingsNavigation");
                auto* field = dialog->findChild<QLineEdit*>("folderPath_screenshots");
                auto* buttons = dialog->findChild<QDialogButtonBox*>("settingsButtons");
                if (!nav || !field || !buttons) { dialog->reject(); return; }
                nav->setCurrentRow(nav->count() - 1);
                portableDefault = field->isVisible() && field->text() == QLatin1String("screenshots");
                field->setText(QStringLiteral("images/test"));
                buttons->button(QDialogButtonBox::Ok)->click();
                if (dialog->isVisible()) dialog->reject();
            });
            child<QAction>(window, "emulatorSettingsAction")->trigger();
            require(portableDefault && QFileInfo(data.filePath("images/test")).isDir(),
                    "folders page did not apply the portable screenshot path");
            return 0;
        }

        if (app.arguments().contains(QStringLiteral("--pico-workspace"))) {
            require(argc==4,"Pico workspace test requires core");testPicoWorkspace(QString::fromLocal8Bit(argv[2]),data.path());return 0;
        }
        if (app.arguments().contains(QStringLiteral("--pico-input"))) {
            require(argc == 4, "Pico input test requires a core library");
            testPicoWindowInput(QString::fromLocal8Bit(argv[2]), data.path());
            std::puts("Pico-only gameplay keyboard and mouse-only tool controls passed");
            return 0;
        }

        if (app.arguments().contains(QStringLiteral("--controls-system"))) {
            require(argc == 4, "controls system test requires a core library");
            testControlsSystem(QString::fromLocal8Bit(argv[2]), data.path());
            std::puts("Controls system selection, manual override, remembered port and unload passed");
            return 0;
        }

        if (app.arguments().contains(QStringLiteral("--controls-layout"))) {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            window.show();
            QApplication::processEvents();
            testControlsLayout(window);
            std::puts("Controls layout and sticky validation footer passed");
            return 0;
        }

        {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            window.show();
            const QString archive = data.filePath(QStringLiteral("games.zip"));
            const QString smsMember = QStringLiteral("Game.sms");
            session.gameLoaded(archive, 60, smsMember, ConsoleProfile::MasterSystem);
            child<QAction>(window, "debugWatchAction")->trigger();
            auto* watch = child<DebugWatchDialog>(window, "debugWatchDialog");
            DebugWatchEntry entry;
            entry.domain = KR_MEM_ZRAM;
            watch->addWatch(entry);
            session.gameClosed();
            session.gameLoaded(archive, 60, smsMember, ConsoleProfile::MasterSystem);
            require(watch->entries().size() == 1, "reopening the same archive member lost its project");
            session.gameLoaded(archive, 60, QStringLiteral("Game.gg"), ConsoleProfile::GameGear);
            require(watch->entries().isEmpty(), "archive members with the same title shared a project");
            watch->close();
        }

        {
            EmulationSession session(QString(), data.path());
            MainWindow window(session, data.path(), true);
            window.show();
            QApplication::processEvents();
            require(!window.menuBar()->isNativeMenuBar(),
                    "main window did not use the shared Qt menu bar");
#ifdef Q_OS_WIN
            if (QGuiApplication::platformName() == QLatin1String("windows"))
                require(GetMenu(reinterpret_cast<HWND>(window.winId())) == nullptr,
                        "main window still has a native Windows menu bar");
#endif
            QMenu* shader = child<QMenu>(window, "shaderMenu");
            require(!window.findChild<QMenu*>(QStringLiteral("blarggMenu")),
                    "Blargg still has a separate submenu");
            QAction* off = child<QAction>(window, "shaderOff");
            QAction* composite = child<QAction>(window, "blargg2");
            QAction* svideo = child<QAction>(window, "blargg3");
            QAction* rgb = child<QAction>(window, "blargg4");
            QAction* dither = child<QAction>(window, "shaderDither");
            require(off->isChecked() && !window.findChild<QAction*>(QStringLiteral("blargg1")),
                    "legacy monochrome was not normalized to Off");
            const auto shaderActions = shader->actions();
            require(shaderActions.indexOf(composite) < shaderActions.indexOf(svideo) &&
                    shaderActions.indexOf(svideo) < shaderActions.indexOf(rgb) &&
                    shaderActions.indexOf(rgb) < shaderActions.indexOf(dither),
                    "Blargg modes are not listed before Dither blending");
            require(dither->text() == QLatin1String("Dither blending") &&
                    !window.findChild<QAction*>(QStringLiteral("shaderGdapt")),
                    "Dither blending menu entry is not localized or the retired entry remains");
            require(composite->text() == QLatin1String("Composite (Blargg)") &&
                    svideo->text() == QLatin1String("S-Video (Blargg)") &&
                    rgb->text() == QLatin1String("RGB (Blargg)"),
                    "Blargg modes are not identified explicitly");
            composite->trigger();
            rgb->trigger();
            require(rgb->isChecked() && !composite->isChecked(),
                    "Blargg modes are not exclusive");
            off->trigger();
            require(off->isChecked() && !rgb->isChecked(),
                    "Off did not clear the Blargg selection");

            QMenu* debug = child<QMenu>(window, "debugMenu");
            require(!debug->menuAction()->isVisible(), "debug menu is visible without a game");
            const quint32 mdVideo = (quint32(1) << 0) | (quint32(1) << 3);
            const quint64 mdAudio = (quint64(1) << 0) | (quint64(1) << 34);
            session.debugControlsChanged(mdVideo, mdAudio);
            require(debug->menuAction()->isVisible() && debug->title() == QLatin1String("&Debug"),
                    "capabilities did not reveal the localized menu");
            QAction* graphicsAction = child<QAction>(window, "debugGraphicsAction");
            QAction* audioAction = child<QAction>(window, "debugAudioAction");
            graphicsAction->trigger();
            audioAction->trigger();
            QApplication::processEvents();
            auto* graphics = child<DebugGraphicsDialog>(window, "debugGraphicsDialog");
            auto* audio = child<DebugAudioDialog>(window, "debugAudioDialog");
            require(graphics->isVisible() && audio->isVisible() &&
                    graphics->windowModality() == Qt::NonModal &&
                    audio->windowModality() == Qt::NonModal,
                    "debug controls did not open as modeless windows");
            auto* planeA = child<QCheckBox>(*graphics, "debugVideo0");
            auto* sprites = child<QCheckBox>(*graphics, "debugVideo3");
            auto* psgTone = child<QCheckBox>(*audio, "debugAudio0");
            auto* pwmLeft = child<QCheckBox>(*audio, "debugAudio34");
            auto* gain0 = child<QSlider>(*audio, "debugAudioGain0");
            auto* percent0 = child<QSpinBox>(*audio, "debugAudioPercent0");
            require(planeA->isVisible() && sprites->isVisible() &&
                    psgTone->isVisible() && pwmLeft->isVisible() &&
                    planeA->isChecked() && sprites->isChecked() &&
                    psgTone->isChecked() && pwmLeft->isChecked() &&
                    gain0->value() == 100 && percent0->value() == 100,
                    "available controls did not start enabled at 100%");
            require(!child<QCheckBox>(*graphics, "debugVideo2")->isVisible() &&
                    !child<QCheckBox>(*audio, "debugAudio4")->isVisible(),
                    "unavailable channels appeared in the windows");
            require(child<QPushButton>(*graphics, "debugBackdropColor")->icon()
                        .pixmap(16, 16).toImage().pixelColor(8, 8) == QColor(255, 0, 255),
                    "backdrop did not default to magenta");
            planeA->click();
            psgTone->click();
            require(!planeA->isChecked() && !psgTone->isChecked(),
                    "layer and channel checkboxes did not toggle");
            child<QPushButton>(*graphics, "debugRestoreVideo")->click();
            child<QPushButton>(*audio, "debugRestoreAudio")->click();
            require(planeA->isChecked() && psgTone->isChecked(),
                    "restore controls did not enable channels");
            session.debugControlsChanged(15, mdAudio);
            QApplication::processEvents();
            quint32 lastVideoMask = ~quint32(0);
            const auto videoMaskConnection = QObject::connect(
                graphics, &DebugGraphicsDialog::maskChanged, graphics,
                [&](quint32 mask) { lastVideoMask = mask; });
            for (unsigned index = 0; index < 4; ++index) {
                auto* layer = child<QCheckBox>(*graphics,
                                              QStringLiteral("debugVideo%1").arg(index).toLatin1().constData());
                require(layer->isVisible() && layer->isChecked(),
                        "Firecore graphic layer is missing from the dialog");
                layer->click();
                require(!layer->isChecked() && lastVideoMask == (quint32(1) << index),
                        "Firecore graphic checkbox disabled the wrong layer");
                layer->click();
                require(layer->isChecked() && lastVideoMask == 0,
                        "Firecore graphic checkbox did not restore its layer");
            }
            QObject::disconnect(videoMaskConnection);
            session.debugControlsChanged(mdVideo, mdAudio);
            QApplication::processEvents();
            gain0->setValue(45);
            require(percent0->value() == 45, "gain slider did not update percentage");
            percent0->setValue(25);
            require(gain0->value() == 25, "percentage did not update gain slider");
            child<QPushButton>(*audio, "debugResetGains")->click();
            require(gain0->value() == 100 && percent0->value() == 100,
                    "reset gains did not restore 100%");

            session.achievementsHardcoreChanged(true);
            require(!graphicsAction->isEnabled() && !planeA->isEnabled() &&
                    audioAction->isEnabled() && psgTone->isEnabled(),
                    "Hardcore did not lock only graphics controls");
            session.achievementsHardcoreChanged(false);
            require(planeA->isEnabled(), "graphics controls stayed locked after Hardcore");

            // The two already open windows must follow every system change.
            session.debugControlsChanged(quint32(1) << 4, quint64(1) << 19);
            QApplication::processEvents();
            require(graphics->isVisible() && audio->isVisible() &&
                    !planeA->isVisible() && !psgTone->isVisible() &&
                    child<QCheckBox>(*graphics, "debugVideo4")->isVisible() &&
                    child<QCheckBox>(*audio, "debugAudio19")->isVisible() &&
                    child<QSlider>(*audio, "debugAudioGain19")->value() == 100,
                    "open dialogs did not refresh for another system");
            session.debugControlsChanged(0, 0);
            QApplication::processEvents();
            require(graphics->isVisible() && audio->isVisible() &&
                    child<QLabel>(*graphics, "debugGraphicsEmpty")->isVisible() &&
                    child<QLabel>(*audio, "debugAudioEmpty")->isVisible() &&
                    !debug->menuAction()->isVisible(),
                    "open dialogs did not show the unloaded state");
            session.debugControlsChanged(mdVideo, mdAudio);
            QApplication::processEvents();
            require(graphics->isVisible() && audio->isVisible() &&
                    planeA->isVisible() && psgTone->isVisible() &&
                    planeA->isChecked() && psgTone->isChecked() && gain0->value() == 100,
                    "new game did not refresh and reset open dialogs");

            graphics->close();
            audio->close();
            graphicsAction->trigger();
            audioAction->trigger();
            require(graphics->isVisible() && audio->isVisible(),
                    "closing a debug window prevented reopening it");
            graphics->close();
            audio->close();
            window.activateWindow();
            QApplication::processEvents();
            require(window.isActiveWindow(), "main window did not regain focus for hotkey test");
            auto* master = window.findChild<QSlider*>(QStringLiteral("masterVolumeSlider"));
            require(master, "shared Qt sound menu lost its volume slider");
            const int initialVolume = qBound(0, QSettings(settingsPath, QSettings::IniFormat)
                .value(QStringLiteral("audio/volume"), 80).toInt(), 100);
            int currentVolume = initialVolume;
            QObject volumeObserver;
            QObject::connect(&window, &MainWindow::volumeChanged, &volumeObserver,
                             [&](int value) { currentVolume = value; });
            press(window, Qt::Key_Equal, Qt::ShiftModifier);
            require(currentVolume == initialVolume + 5,
                    "plus hotkey did not raise master volume");
            press(window, Qt::Key_Minus, Qt::NoModifier, true);
            require(currentVolume == initialVolume,
                    "global volume hotkeys did not change master volume");
            press(window, Qt::Key_Plus, Qt::KeypadModifier);
            require(currentVolume == initialVolume + 5,
                    "keypad plus failed to raise master volume");
            press(window, Qt::Key_Minus, Qt::KeypadModifier);
            require(currentVolume == initialVolume,
                    "keypad minus failed to lower master volume");
            if (master) {
                require(master->value() == currentVolume,
                        "menu volume slider did not follow hotkeys");
                master->setValue(initialVolume + 5);
                require(currentVolume == initialVolume + 5,
                        "menu slider did not update master volume");
                master->setValue(initialVolume);
            }
            bool volumeInspected = false;
            QString volumeFailure;
            QTimer::singleShot(0, &window, [&] {
                auto* dialog = window.findChild<QDialog*>(QStringLiteral("emulatorSettingsDialog"));
                auto* slider = dialog ? dialog->findChild<QSlider*>(
                    QStringLiteral("settingsMasterVolumeSlider")) : nullptr;
                if (!slider || slider->minimum() != 0 || slider->maximum() != 100 ||
                    slider->value() != currentVolume) {
                    volumeFailure = QStringLiteral("settings volume slider did not share master volume");
                } else {
                    slider->setValue(initialVolume + 5);
                    if (currentVolume != initialVolume + 5 ||
                        (master && master->value() != currentVolume))
                        volumeFailure = QStringLiteral("settings slider did not update master volume");
                    slider->setValue(initialVolume);
                }
                if (dialog) {
                    auto* nav = dialog->findChild<QListWidget*>("settingsNavigation");
                    const int previous = nav ? nav->currentRow() : -1;
                    if (nav) nav->setCurrentRow(6);
                    auto* md = dialog->findChild<QComboBox*>("biosMdChoice");
                    if (!md || md->itemText(0) != Localization::text(QStringLiteral("Нет")) ||
                        md->itemText(1) != Localization::text(QStringLiteral("Автоматически")) ||
                        md->currentIndex() != 1)
                        volumeFailure = QStringLiteral("missing localized Mega Drive BIOS choices or wrong default");
                    if (nav) nav->setCurrentRow(previous);
                }
                volumeInspected = true;
                if (dialog) dialog->reject();
                else if (auto* active = qobject_cast<QDialog*>(QApplication::activeModalWidget()))
                    active->reject();
            });
            child<QAction>(window, "emulatorSettingsAction")->trigger();
            require(volumeInspected && volumeFailure.isEmpty(), qPrintable(volumeFailure));

            QMenu* sound = nullptr;
            for (QWidget* parent = master->parentWidget(); parent && !sound;
                 parent = parent->parentWidget())
                sound = qobject_cast<QMenu*>(parent);
            require(sound && window.menuBar()->actions().contains(sound->menuAction()),
                    "volume slider is not hosted in a top-level Qt sound menu");
            auto* view = window.findChild<GameView*>();
            require(view, "game view is missing for the fullscreen menu test");
            window.activateWindow();
            view->setFocus();
            window.setFullscreenMode(true);
            QApplication::processEvents();
            require(window.isFullScreen() && !window.menuBar()->isVisible(),
                    "fullscreen did not hide the Qt menu bar");
            press(*view, Qt::Key_Escape);
            QApplication::processEvents();
            require(window.isFullScreen() && window.menuBar()->isVisible(),
                    "Escape did not reveal the fullscreen Qt menu bar");

            auto* bar = window.menuBar();
            const QPoint heading = bar->actionGeometry(sound->menuAction()).center();
            QMouseEvent menuDown(QEvent::MouseButtonPress, heading, bar->mapToGlobal(heading),
                                 Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(bar, &menuDown);
            QMouseEvent menuUp(QEvent::MouseButtonRelease, heading, bar->mapToGlobal(heading),
                               Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(bar, &menuUp);
            QApplication::processEvents();
            require(sound->isVisible() && QApplication::activePopupWidget() == sound &&
                    master->isVisible(),
                    "fullscreen sound heading did not open its Qt popup and volume slider");
            const int popupVolume = currentVolume;
            master->setFocus();
            press(*master, Qt::Key_Left);
            require(currentVolume == popupVolume - master->singleStep() &&
                    master->value() == currentVolume && sound->isVisible(),
                    "fullscreen popup volume slider did not handle keyboard input");
            master->setValue(popupVolume);
            press(*sound, Qt::Key_Escape);
            QApplication::processEvents();
            require(!sound->isVisible() && !QApplication::activePopupWidget() &&
                    window.isFullScreen() && bar->isVisible(),
                    "Escape did not close only the fullscreen menu popup");
            window.activateWindow();
            view->setFocus();
            QApplication::processEvents();
            press(*view, Qt::Key_Escape);
            QApplication::processEvents();
            require(window.isFullScreen() && !bar->isVisible(),
                    "Escape did not hide the fullscreen menu bar after closing its popup");
            window.setFullscreenMode(false);
            QApplication::processEvents();
            require(!window.isFullScreen() && bar->isVisible(),
                    "leaving fullscreen did not restore the Qt menu bar");
        }

        QSettings settings(settingsPath, QSettings::IniFormat);
        const auto keys = settings.allKeys();
        require(std::none_of(keys.begin(), keys.end(), [](const QString& key) {
            return key.contains(QStringLiteral("debug"), Qt::CaseInsensitive);
        }), "debug controls were persisted to settings");
        std::puts("debug UI tests passed: Blargg selection, live modeless dialogs, reset, volume hotkeys, fullscreen Qt menus");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "debug UI tests failed: %s\n", error.what());
        return 1;
    }
}
