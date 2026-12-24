#include "PicoWindows.h"
#include "ScKeyboardWidget.h"
#include "i18n/Localization.h"
#include "MainWindow.h"
#ifdef Q_OS_ANDROID
#include "android/AndroidPad.h"
#include "android/AndroidStorage.h"
#include <QJniObject>
#endif
#include "GamepadMenu.h"
#include "GamepadForm.h"
#include "GamepadDialogs.h"
#include "GamepadControls.h"
#include "GamepadScripts.h"
#include "GamepadLibrary.h"
#include <QGridLayout>
#include "CpuDebuggerDialog.h"
#include "TasEditorDialog.h"
#include "TraceDialog.h"
#include "CoverageDialog.h"
#include "DebugDialogs.h"
#include "DebugInspectorWidgets.h"
#include "DebugWatchDialog.h"
#include "LuaScriptsDialog.h"
#include "ScriptPanelManager.h"
#include "AudioOutput.h"
#include "ControlsPage.h"
#include "CheatsDialog.h"
#include "CheatSearchDialog.h"
#include "AchievementsDialog.h"
#include "AchievementPositionPicker.h"
#include "AchievementNetwork.h"
#include "NetplaySettingsPage.h"
#include "PacksSettingsPage.h"
#include "UpdateDialog.h"
#include "update/UpdateService.h"
#include "net/NetplayController.h"
#include "net/NetplayTimeline.h"
#include <algorithm>
#include <cmath>
#include "../core/EmulationSession.h"
#include "../core/ExpansionMode.h"
#include "../core/DataFolders.h"
#include "../core/RomArchive.h"
#include "../core/SegaCdBios.h"
#include "../core/SegaLdBios.h"
#include "../core/Sega32xBios.h"
#include "../core/MegaDriveBios.h"
#include "../input/InputManager.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QAudioDevice>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QImageWriter>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QCryptographicHash>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QDialog>
#include <QDialogButtonBox>
#include <QListWidget>
#include <QPushButton>
#include <QProgressDialog>
#include <QStyle>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QLabel>
#include <QLineEdit>
#include <QMediaDevices>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QSlider>
#include <QStackedWidget>
#include <QScrollArea>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QWindowStateChangeEvent>
#include <optional>
#include <utility>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace {
constexpr int kBiosSettingsPage = 6;
constexpr int kControlsSettingsPage = 7;
constexpr int kFoldersSettingsPage = 9;
constexpr int kPacksSettingsPage = 10;

QString expansionModeValue(ExpansionMode mode) {
    switch (mode) {
    case ExpansionMode::Connected: return QStringLiteral("connected");
    case ExpansionMode::Disconnected: return QStringLiteral("disconnected");
    case ExpansionMode::Auto: return QStringLiteral("auto");
    }
    return QStringLiteral("auto");
}

ExpansionMode expansionModeFromValue(const QString& value) {
    if (value == QLatin1String("connected")) return ExpansionMode::Connected;
    if (value == QLatin1String("disconnected")) return ExpansionMode::Disconnected;
    return ExpansionMode::Auto;
}

ExpansionMode readExpansionMode(QSettings& settings, const QString& key, const QString& legacyKey) {
    if (settings.contains(key)) {
        const QString value = settings.value(key).toString();
        const ExpansionMode mode = expansionModeFromValue(value);
        if (value != expansionModeValue(mode)) settings.setValue(key, expansionModeValue(mode));
        if (settings.contains(legacyKey)) settings.remove(legacyKey);
        return mode;
    }
    const ExpansionMode mode = settings.value(legacyKey, false).toBool()
        ? ExpansionMode::Connected : ExpansionMode::Auto;
    if (settings.contains(legacyKey)) {
        settings.setValue(key, expansionModeValue(mode));
        settings.remove(legacyKey);
    }
    return mode;
}

// Small native line icons; created only when opening settings, with palette-aware selection.
QIcon settingsSectionIcon(int section, const QPalette& palette) {
    QIcon icon;
    for (const auto mode : {QIcon::Normal, QIcon::Selected}) {
        QPixmap image(48, 48); image.fill(Qt::transparent); image.setDevicePixelRatio(2);
        QPainter p(&image); p.setRenderHint(QPainter::Antialiasing);
        const QColor color = palette.color(mode == QIcon::Selected ? QPalette::HighlightedText : QPalette::Text);
        p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        QPainterPath path;
        switch (section) {
        case 0: // sliders
            for (int row=0; row<3; ++row) {
                const qreal y=6+6*row, x=row==1 ? 15 : 8;
                p.drawLine(QPointF(3,y),QPointF(x-2,y)); p.drawLine(QPointF(x+2,y),QPointF(21,y));
                p.drawEllipse(QPointF(x,y),2,2);
            } break;
        case 1: // cartridge
            p.drawRoundedRect(QRectF(4,3,16,18),2,2);
            p.drawRect(QRectF(7,6,10,6));
            for(int x=8;x<=16;x+=4)p.drawLine(x,18,x,21);
            break;
        case 2: // rewind
            path.moveTo(11,5);path.lineTo(3,12);path.lineTo(11,19);path.closeSubpath();
            path.moveTo(21,5);path.lineTo(13,12);path.lineTo(21,19);path.closeSubpath();
            p.drawPath(path);break;
        case 3: // recording
            p.drawEllipse(QPointF(12,12),8,8);p.setBrush(color);p.drawEllipse(QPointF(12,12),4,4);break;
        case 4: // trophy
            path.moveTo(7,3);path.lineTo(17,3);path.lineTo(17,9);path.cubicTo(17,17,7,17,7,9);path.closeSubpath();
            p.drawPath(path);p.drawLine(12,15,12,20);p.drawLine(8,21,16,21);
            p.drawArc(QRectF(3,4,8,7),90*16,180*16);p.drawArc(QRectF(13,4,8,7),270*16,180*16);break;
        case 5: // speaker
            path.moveTo(3,9);path.lineTo(7,9);path.lineTo(12,5);path.lineTo(12,19);path.lineTo(7,15);path.lineTo(3,15);path.closeSubpath();
            p.drawPath(path);p.drawArc(QRectF(10,6,10,12),-60*16,120*16);
            p.drawArc(QRectF(9,3,14,18),-60*16,120*16);break;
        case 6: // firmware chip
            p.drawRoundedRect(QRectF(6,6,12,12),1,1);p.drawRect(QRectF(9,9,6,6));
            for(int v=8;v<=16;v+=4){p.drawLine(v,3,v,6);p.drawLine(v,18,v,21);p.drawLine(3,v,6,v);p.drawLine(18,v,21,v);}break;
        case 7: // gamepad
            path.moveTo(7,7);path.lineTo(17,7);path.cubicTo(21,7,23,19,19,19);
            path.cubicTo(17,19,16,16,14,16);path.lineTo(10,16);
            path.cubicTo(8,16,7,19,5,19);path.cubicTo(1,19,3,7,7,7);
            p.drawPath(path);p.drawLine(6,10,6,14);p.drawLine(4,12,8,12);
            p.setBrush(color);p.drawEllipse(QPointF(16,12),1,1);p.drawEllipse(QPointF(19,10),1,1);break;
        case 8: // connected peers
            p.drawLine(QPointF(7,8),QPointF(17,6));p.drawLine(QPointF(7,8),QPointF(13,18));
            p.drawLine(QPointF(17,6),QPointF(13,18));
            p.setBrush(color);p.drawEllipse(QPointF(7,8),2,2);
            p.drawEllipse(QPointF(17,6),2,2);p.drawEllipse(QPointF(13,18),2,2);break;
        case 10: // media pack
            p.drawRect(QRectF(4,7,16,14));p.drawLine(4,7,9,3);p.drawLine(20,7,15,3);p.drawLine(9,3,15,3);p.drawLine(12,7,12,12);break;
        case 9: // folder
            path.moveTo(3,7);path.lineTo(3,5);path.lineTo(10,5);path.lineTo(12,8);
            path.lineTo(21,8);path.lineTo(21,20);path.lineTo(3,20);path.closeSubpath();
            p.drawPath(path);p.drawLine(3,10,21,10);break;
        }
        p.end();icon.addPixmap(image,mode);
    }
    return icon;
}

QString shaderParameterPrefix(const QString& path) {
    const auto key = QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("view/shaderParameters/%1/").arg(QString::fromLatin1(key));
}
QString displayName(const QString& path) { return QFileInfo(path).completeBaseName(); }
bool isCdPath(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    return ext == QLatin1String("cue") || ext == QLatin1String("iso") ||
           ext == QLatin1String("chd") || ext == QLatin1String("m3u");
}
bool isSupportedDropFile(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    return QFileInfo(path).isFile() &&
           (isCdPath(path) || QStringList{QStringLiteral("md"), QStringLiteral("gen"),
               QStringLiteral("bin"), QStringLiteral("atf"), QStringLiteral("pco"), QStringLiteral("smd"), QStringLiteral("smp"), QStringLiteral("sms"),
               QStringLiteral("gg"), QStringLiteral("sg"), QStringLiteral("sc"), QStringLiteral("68k"),
               QStringLiteral("32x"), QStringLiteral("mmi"), QStringLiteral("zip"), QStringLiteral("7z")}.contains(ext));
}
ConsoleProfile profileFor(const QFileInfo& file) {
    const QString ext = file.suffix().toLower();
    if (ext == QLatin1String("sms")) return ConsoleProfile::MasterSystem;
    if (ext == QLatin1String("gg")) return ConsoleProfile::GameGear;
    if (ext == QLatin1String("sg") || ext == QLatin1String("sc")) return ConsoleProfile::SG1000;
    return ConsoleProfile::MegaDrive;
}
}

MainWindow::MainWindow(EmulationSession& session, const QString& dataPath,
                       bool smokeTest, QWidget* parent)
    : QMainWindow(parent), session_(session),
      settings_(QDir(dataPath).filePath(QStringLiteral("settings.ini")), QSettings::IniFormat),
      dataPath_(dataPath), smokeTest_(smokeTest) {
    setObjectName(QStringLiteral("mainWindow"));
    setWindowTitle(QStringLiteral("Kega Refusion"));
#ifdef Q_OS_ANDROID
    // Let video and menus fill the window. Only the touch controls need to
    // avoid the cutout, not the entire central widget.
    setWindowFlag(Qt::ExpandedClientAreaHint);
    setAttribute(Qt::WA_ContentsMarginsRespectsSafeArea,false);
    AndroidStorage::initialize(settings_);
    androidSmall_=QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<jboolean>("smallMemoryDevice");
    AndroidStorage::trimCache(androidSmall_);
    if (!settings_.contains("emulation/rewindMemoryMiB"))
        settings_.setValue("emulation/rewindMemoryMiB",AndroidResourcePolicy::defaultRewindMiB(androidSmall_));
#else
    setMinimumSize(640, 440);
#endif
    resize(920, 620);
    setAcceptDrops(true);
    view_ = new GameView(this);
#ifdef Q_OS_ANDROID
    view_->setCursorIdleTimeout(0);
#else
    const bool hideIdleCursor = settings_.value(QStringLiteral("view/hideIdleCursor"), true).toBool();
    const int cursorIdleSeconds = qBound(1, settings_.value(QStringLiteral("view/cursorIdleSeconds"), 1).toInt(), 60);
    view_->setCursorIdleTimeout(hideIdleCursor ? cursorIdleSeconds : 0);
#endif
    view_->setOsdEnabled(settings_.value(QStringLiteral("view/osd"), true).toBool());
    view_->setMovieCounterAsTime(settings_.value(QStringLiteral("recording/counterUnit"),
        QStringLiteral("time")).toString() != QLatin1String("frames"));
    view_->setAcceptDrops(true);
    view_->installEventFilter(this);
    auto* surface = new QWidget(this);
    auto* surfaceLayout = new QGridLayout(surface);
    surfaceLayout->setContentsMargins(0,0,0,0);
    surfaceLayout->setSpacing(0);
    surfaceLayout->addWidget(view_,0,0);
    // Keep the couch UI inside the video's native surface. Native siblings
    // are flushed separately by Qt (raster menu vs. OpenGL game on Windows),
    // so their presentation cannot form one atomic frame.
    auto* overlayLayout = new QGridLayout(view_);
    overlayLayout->setContentsMargins(0,0,0,0);
    overlayLayout->setSpacing(0);
    gamepadMenu_ = new GamepadMenu(view_);
    overlayLayout->addWidget(gamepadMenu_,0,0);
    gamepadMenu_->hide();
    setCentralWidget(surface);
    connect(view_, &GameView::openGameRequested, this, [this] {
        if (!loading_ && !session_.hasGame()) openGameDialog();
    });
    audio_ = new AudioOutput(this);
    audio_->setLatencyProfile(AudioQueue::normalizeProfile(
        settings_.value(QStringLiteral("audio/latencyProfile"), 0).toInt()));
    audio_->setOutputDeviceId(settings_.value(QStringLiteral("audio/outputDeviceId")).toByteArray());
    input_ = new InputManager(settings_.fileName(), this);
    connect(audio_, &AudioOutput::unavailable, this, [](const QString& text) {
        qWarning("%s", qPrintable(text));
    });
    connect(input_, &InputManager::maskChanged, this, [this](unsigned port, unsigned mask) {
        if(port==0 && picoWindows_){
            picoWindows_->setPenPressed(mask&(1u<<8));
            if(picoWindows_->workspaceMouseActive())mask=(mask&~256u)|((mask&256u)?2u:0u);
        }
        if (port < padMasks_.size()) { padMasks_[port] = mask; session_.setButtons(port,mask | (port < gunMasks_.size() ? gunMasks_[port] : 0)); }
    });
    connect(input_, &InputManager::connectionChanged, this, [this](unsigned port, bool connected) {
        if (!applyingSessionControllers_) session_.setControllerConnected(port, connected);
    });
    connect(input_, &InputManager::controllerTypeChanged, this, [this](unsigned port, bool sixButton) {
        if (!applyingSessionControllers_) session_.setControllerSixButton(port, sixButton);
    });
    connect(input_, &InputManager::adapterChanged, this, [this](int adapter) {
        if (!applyingSessionControllers_) session_.setControllerAdapter(ControllerAdapter(adapter));
    });
    session_.setControllerAdapter(input_->adapter());
    for (unsigned port = 0; port < MaxControllerPlayers; ++port) {
        session_.setControllerConnected(port, input_->isConnected(port));
        session_.setControllerSixButton(port, input_->sixButton(port));
    }
    connect(input_, &InputManager::configurationChanged, this, &MainWindow::updateGunConfiguration);
    connect(input_, &InputManager::configurationChanged, this, &MainWindow::updatePicoHints);
    connect(input_, &InputManager::menuBindingsChanged, this, &MainWindow::updatePicoHints);
    connect(input_, &InputManager::devicesChanged, this, &MainWindow::updatePicoHints);
    connect(input_, &InputManager::commandKeysChanged, this, &MainWindow::updatePicoHints);
    connect(&session_, &EmulationSession::heartBeatChanged, input_, &InputManager::setHeartBeat);
    connect(&session_, &EmulationSession::jcartChanged, input_, &InputManager::setJCart);
    view_->setMouseCaptureEnabled(input_->mouseCaptureEnabled());
    connect(input_, &InputManager::mouseCaptureChanged, view_, &GameView::setMouseCaptureEnabled);
    connect(input_, &InputManager::mouseMotion, this, &MainWindow::deliverMouseMotion);
    connect(input_, &InputManager::paddleMoved, this, [this](unsigned player, int position) {
        session_.setPaddlePosition(player, position);
    });
    connect(view_, &GameView::analogMouseMotion, this, [this](unsigned player,double dx,double dy) {
        const double scale = input_->mouseSensitivity(player) / 100.0;
        deliverMouseMotion(player,dx*scale,dy*scale);
    });
    connect(view_, &GameView::analogPaddleMoved, this, [this](unsigned player, int position) {
        session_.setPaddlePosition(player, position);
    });
    connect(view_, &GameView::analogPointerReset, this, [this] {
        mouseMotionRemainder_.fill(QPointF());
        session_.clearMouseMotion();
    });
    connect(input_, &InputManager::aimMoved, this, [this](unsigned player, double dx, double dy) {
        if (player >= 3 || input_->aimWithMouse(player)) return;
        updateGunAim(player,gunAims_[player] + QPointF(dx,dy),false);
    });
    connect(view_, &GameView::gunAimChanged, this, [this](unsigned player,double x,double y,bool offscreen) {
        updateGunAim(player,QPointF(x,y),offscreen);
    });
    connect(view_, &GameView::gunButtonsChanged, this, [this](unsigned player,unsigned mask) {
        if (player >= 3) return;
        if(picoWindows_ && picoWindows_->hasMouse())
            mask=((mask&Qt::LeftButton)?2u:0u)|((mask&Qt::RightButton)?1u:0u)|((mask&Qt::MiddleButton)?256u:0u);
        else mask = input_->mouseButtonMask(player, mask);
        gunMasks_[player] = mask;
        session_.setButtons(player,padMasks_[player] | mask);
    });
    connect(input_, &InputManager::commandChanged, this, [this](int command, bool pressed) {
        handleInputCommand(command, pressed, false);
    });
    connect(input_, &InputManager::notification, this, [](const QString& text) {
        qInfo("%s", qPrintable(text));
    });

    recentPaths_ = settings_.value(QStringLiteral("recent/files")).toStringList();
    stateSlot_ = qBound(0, settings_.value(QStringLiteral("emulation/slot"), 0).toInt(), 9);
    fastForwardFactor_ = settings_.value(QStringLiteral("emulation/fastForwardFactor"), 4).toInt();
    if (!QList<int>{0,2,3,4,6,8,12,16,32}.contains(fastForwardFactor_)) fastForwardFactor_ = 4;
    // Preserve an explicitly disabled legacy history, but discard its duration.
    rewindEnabled_ = settings_.value(QStringLiteral("emulation/rewindEnabled"),
        settings_.value(QStringLiteral("emulation/rewindSeconds"), 30).toInt() != 0).toBool();
    if (settings_.contains(QStringLiteral("emulation/rewindSeconds"))) {
        settings_.setValue(QStringLiteral("emulation/rewindEnabled"), rewindEnabled_);
        settings_.remove(QStringLiteral("emulation/rewindSeconds"));
    }
    rewindAccelerate_ = settings_.value(QStringLiteral("emulation/rewindSpeedMode"),
        QStringLiteral("accelerating")).toString() != QLatin1String("fixed");
    rewindFixedFactor_ = settings_.value(QStringLiteral("emulation/rewindFixedFactor"), 1).toInt();
    if (!QList<int>{1, 2, 4, 8, 16}.contains(rewindFixedFactor_)) rewindFixedFactor_ = 1;
    pauseOnFocusLoss_ = settings_.value(QStringLiteral("emulation/pauseOnFocusLoss"), true).toBool();
    hideAchievementAvailability_ = settings_.value(QStringLiteral("achievements/hideAvailabilityNotices"), true).toBool();
    achievementNotifications_ = settings_.value(QStringLiteral("achievements/notifications"), true).toBool();
    achievementSound_ = settings_.value(QStringLiteral("achievements/sound"), true).toBool();
    smsFmEnabled_ = settings_.value(QStringLiteral("audio/smsFmEnabled"), true).toBool();
    achievementPosition_ = qBound(0, settings_.value(QStringLiteral("achievements/position"), 0).toInt(), 5);
    view_->setAchievementPosition(achievementPosition_);
    region_ = qBound(0, settings_.value(QStringLiteral("emulation/region"), 0).toInt(), 3);
    blarggFilter_ = qBound(0, settings_.value(QStringLiteral("view/blarggFilter"), 0).toInt(), 4);
    if (blarggFilter_ == 1) {
        blarggFilter_ = 0;
        settings_.setValue(QStringLiteral("view/blarggFilter"), 0);
    }
    session_.setRegion(region_);
    gameGearLcdEnabled_ = !blarggFilter_ && settings_.value(QStringLiteral("view/gameGearLcd"), false).toBool();
    session_.setGameGearLcd(gameGearLcdEnabled_);
    settings_.remove(QStringLiteral("view/showBorders"));
    session_.setSmsFmEnabled(smsFmEnabled_);
    session_.setAudioLowPass(settings_.value(QStringLiteral("audio/lowPass"), false).toBool());
    session_.setFirecoreDmcPcm(settings_.value(QStringLiteral("audio/firecoreDmcPcm"), true).toBool());
    session_.setNukedYm2612(settings_.value(QStringLiteral("audio/ym2612Core"),
        QStringLiteral("mame")).toString() == QLatin1String("nuked"));
    session_.setAutoApplyPatches(settings_.value(QStringLiteral("emulation/autoApplyPatches"), false).toBool());
    session_.setAutoFixChecksum(settings_.value(QStringLiteral("emulation/autoFixChecksum"), false).toBool());
    session_.setFastCdLoading(settings_.value(QStringLiteral("emulation/fastCdLoading"), false).toBool());
    session_.setPerGameCdBackup(settings_.value(QStringLiteral("emulation/perGameCdBackup"), true).toBool());
    session_.setRemoveSpriteLimit(settings_.value(QStringLiteral("emulation/removeSpriteLimit"), false).toBool());
    session_.setExpansionDevices(
        readExpansionMode(settings_, QStringLiteral("emulation/cdMode"), QStringLiteral("emulation/attachCd")),
        readExpansionMode(settings_, QStringLiteral("emulation/x32Mode"), QStringLiteral("emulation/attach32x")));
    session_.setCd32xRamCart(cd32xRamCartFromMiB(
        settings_.value(QStringLiteral("emulation/cd32xRamCartMiB"), 0).toInt()));
    connect(&session_, &EmulationSession::emulationFpsChanged,
            view_, &GameView::setEmulationFps);
    connect(&session_, &EmulationSession::runTimerChanged,
            view_, &GameView::setRunTimer);
    connect(&session_, &EmulationSession::inputDisplayChanged, this, [this] {
        view_->setInputDisplay(session_.inputDisplay());
    });
    session_.setFastForwardFactor(fastForwardFactor_);
    session_.setGameSpeedPercent(gameSpeedPercent_);
    session_.setRewindEnabled(rewindEnabled_);
    session_.setRewindAudioEnabled(settings_.value(QStringLiteral("emulation/rewindAudio"), true).toBool());
    session_.setRewindSpeed(rewindAccelerate_, rewindFixedFactor_);
    session_.setRewindMemoryMiB(settings_.value(QStringLiteral("emulation/rewindMemoryMiB"), 128).toInt());
    view_->setFastForwardFactor(fastForwardFactor_);
    netplay_ = new NetplayController(session_, dataPath_, settings_, this);
    connect(netplay_, &NetplayController::openRomRequested, this, [this](const QString& path,bool allowPatches){openRom(path,allowPatches);});
    connect(netplay_, &NetplayController::notice, this, [this](const QString& text) {
        view_->showOsd(Localization::text(text), 3000, QStringLiteral("netplay"));
    });
    connect(netplay_, &NetplayController::sessionEnded, this, [this](const QString& message) {
        if(gamepadMode_){
            QTimer::singleShot(0,this,[this,message]{
                showGamepadMenu(true);
                GamepadDialogs::information(this,Localization::text(QStringLiteral("Онлайн-сессия завершена")),message);
            });return;
        }
        auto* dialog = new QMessageBox(QMessageBox::Information,
            Localization::text(QStringLiteral("Онлайн-сессия завершена")), message, QMessageBox::Ok, this);
        dialog->setTextFormat(Qt::PlainText);
        dialog->setWindowFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->open();
    });
    connect(netplay_, &NetplayController::connectionWaitingChanged, view_, &GameView::setConnectionWaiting);
    connect(netplay_, &NetplayController::readinessWaitingChanged, view_, &GameView::setReadinessWaiting);
    connect(netplay_, &NetplayController::activeChanged, this, [this](bool active) {
        if (netplayLeaveAction_) netplayLeaveAction_->setEnabled(active);
        updateMovieActions();
        updateGameSpeedActions();
        updateGunPresentation();
        updateCpuDebugger();
        updateTraceDialog();
        updateCoverageDialog();
        updateInputEnabled();
    });
    connect(&session_, &EmulationSession::networkRoleChanged, this, [this](int) {
        updateGunPresentation();
        updateGameSpeedActions();
        updateCpuDebugger();
        updateTraceDialog();
        updateCoverageDialog();
    });
    debugAudioGains_.fill(100);
    buildMenus();
    createGamepadMenu();
    inspectionTimer_ = new QTimer(this);
    inspectionTimer_->setInterval(100);
    connect(inspectionTimer_, &QTimer::timeout, this, &MainWindow::refreshInspection);
    connect(&session_, &EmulationSession::debugMemoryWriteFinished, this, [this](const QString& error) {
        if (debugMemoryDialog_) debugMemoryDialog_->finishMemoryWrite(error);
        scheduleInspection();
    });
    connect(&session_, &EmulationSession::inspectionReady, this, [this] {
        DebugInspectionSnapshot snapshot;
        if (!session_.takeInspection(snapshot) || snapshot.serial != inspectionSerial_ ||
            loading_ || videoExporting_ || achievementsHardcore_) return;
        if (debugMemoryDialog_) debugMemoryDialog_->setSnapshot(snapshot);
        if (debugWatchDialog_ && debugWatchDialog_->isVisible()) debugWatchDialog_->setSnapshot(snapshot);
        if (debugGraphicsDialog_ && debugGraphicsDialog_->isVisible())
            debugGraphicsDialog_->setSnapshot(snapshot);
        if (debugAudioDialog_ && debugAudioDialog_->isVisible())
            debugAudioDialog_->setSnapshot(snapshot);
    });
    debuggerTimer_ = new QTimer(this);
    debuggerTimer_->setInterval(100);
    connect(debuggerTimer_, &QTimer::timeout, this, &MainWindow::refreshCpuDebugger);
    connect(&session_, &EmulationSession::debuggerReady, this, [this] {
        DebuggerSnapshot snapshot;
        if (!session_.takeDebuggerSnapshot(snapshot) || !cpuDebuggerDialog_) return;
        const bool pendingAck=cpuDebuggerDialog_->projectPending() && snapshot.configureRequestId;
        if ((!cpuDebuggerDialog_->isVisible() || !cpuDebuggerBlockedReason().isEmpty()) && !pendingAck) return;
        if (!snapshot.attached && !snapshot.status.isEmpty()) debuggerTimer_->stop();
        cpuDebuggerDialog_->setSnapshot(snapshot);
    });
    traceTimer_ = new QTimer(this);
    traceTimer_->setInterval(200);
    connect(traceTimer_, &QTimer::timeout, this, &MainWindow::refreshTraceDialog);
    connect(&session_, &EmulationSession::traceReady, this, [this] {
        DebugTraceSnapshot snapshot;
        if (!session_.takeTraceSnapshot(snapshot)) return;
        if (snapshot.exceptionId && snapshot.exceptionId!=lastTraceException_ && traceBlockedReason().isEmpty()) {
            lastTraceException_=snapshot.exceptionId;
            showTraceDialog();
        }
        const bool hasRecords = snapshot.total != 0;
        if (hasRecords != traceHasRecords_) {
            traceHasRecords_ = hasRecords;
            updateTraceDialog();
        }
        if (traceDialog_ && traceDialog_->isVisible() && traceBlockedReason().isEmpty())
            traceDialog_->setSnapshot(snapshot);
    });
    coverageTimer_ = new QTimer(this);
    coverageTimer_->setInterval(200);
    connect(coverageTimer_, &QTimer::timeout, this, &MainWindow::refreshCoverageDialog);
    connect(&session_, &EmulationSession::coverageReady, this, [this] {
        DebugCoverageSnapshot snapshot;
        if (!session_.takeCoverageSnapshot(snapshot)) return;
        if (snapshot.hasCapture != coverageHasCapture_) {
            coverageHasCapture_ = snapshot.hasCapture;
            updateCoverageDialog();
        }
        if (coverageDialog_ && coverageDialog_->isVisible() && coverageBlockedReason().isEmpty())
            coverageDialog_->setSnapshot(snapshot);
    });
    refreshCommandShortcuts();
    connect(input_, &InputManager::commandKeysChanged, this, &MainWindow::refreshCommandShortcuts);
    updateService_ = new UpdateService(this);
    connect(updateService_, &UpdateService::checked, this,
            [this](const QString& version, const QString& notes) {
        checkingForUpdates_ = false;
        availableUpdateVersion_ = version;
        availableUpdateNotes_ = notes;
        updateError_.clear();
        // Background checks only open a window when there is an actual update.
        if (!version.isEmpty() || updateCheckInteractive_) showUpdateDialog(updateCheckInteractive_);
        else refreshUpdateDialog();
    });
    connect(updateService_, &UpdateService::failed, this, [this](const QString& message) {
        checkingForUpdates_ = false;
        installingUpdate_ = false;
        updateError_ = message;
        if (updateCheckInteractive_) showUpdateDialog();
        else refreshUpdateDialog();
    });
    connect(updateService_, &UpdateService::progress, this, [this](qint64 received, qint64 total) {
        updateBytesReceived_ = received;
        updateBytesTotal_ = total;
        if (updateDialog_ && installingUpdate_ && !restartingUpdate_)
            updateDialog_->setProgress(received, total);
    });
    connect(updateService_, &UpdateService::restarting, this, [this] {
        restartingUpdate_ = true;
        refreshUpdateDialog();
        close(); // The ordinary close path finalizes recordings, settings and saves.
    });
    connect(&session_, &EmulationSession::debugControlsChanged, this,
            [this](quint32 videoAvailable, quint64 audioAvailable, bool firecore) {
        const bool changed = debugVideoAvailable_ != videoAvailable ||
                             debugAudioAvailable_ != audioAvailable || debugFirecore_ != firecore;
        debugFirecore_ = firecore;
        debugVideoAvailable_ = videoAvailable;
        debugAudioAvailable_ = audioAvailable;
        if (!videoAvailable && !audioAvailable) {
            debugVideoDisabled_ = 0;
            debugAudioDisabled_ = 0;
            debugAudioGains_.fill(100);
        } else {
            debugVideoDisabled_ &= videoAvailable;
            debugAudioDisabled_ &= audioAvailable;
        }
        if (changed || (!videoAvailable && !audioAvailable)) updateDebugDialogs();
    });
    connect(&session_, &EmulationSession::masterSystemChanged,
            smsFmAction_, &QAction::setVisible);
    connect(&session_, &EmulationSession::gameGearChanged, this, [this](bool active) {
        gameGearLcdAction_->setVisible(active);
        updateShaderActions();
    });
    for (QAction* action : menuBar()->actions()) {
        QMenu* menu = action->menu();
        if (!menu) continue;
        connect(menu, &QMenu::aboutToShow, this, &MainWindow::pauseForMenu);
        connect(menu, &QMenu::aboutToHide, this, [this] {
            // A neighboring top menu may open while this one is closing.
            QTimer::singleShot(0, this, [this] {
                menuPauseActive_ = false;
                for (QAction* action : menuBar()->actions()) {
                    if (QMenu* menu = action->menu(); menu && menu->isVisible()) {
                        menuPauseActive_ = true;
                        break;
                    }
                }
                updateInputEnabled();
            });
        });
    }
    updateGunConfiguration();
    connect(&session_, &EmulationSession::movieHardwareChanged, this,
            [this](const QByteArray& controllersJson) {
        // A nonempty snapshot already belongs to the core; an empty one restores local settings.
        const QScopedValueRollback<bool> applying(applyingSessionControllers_, !controllersJson.isEmpty());
        input_->setMovieControllers(controllersJson);
    });
    connect(&session_, &EmulationSession::tasReady,this,[this] {
        TasSnapshot snapshot;if(!session_.takeTasSnapshot(snapshot))return;
        if(tasDialog_)tasDialog_->setSnapshot(snapshot);
        if(snapshot.active)view_->setMovieStatus(0,0,0,60);
        updateMovieActions();
    });
    connect(&session_, &EmulationSession::movieStatusChanged, this,
            [this](int mode, const QString& path, quint64 frame, quint64 length, double fps) {
        const bool completed = moviePending_ && (mode == moviePendingMode_ ||
                                (moviePendingMode_ == 2 && mode == 3));
        const bool changed = movieMode_ != mode || moviePath_ != path;
        if (completed) moviePending_ = false;
        movieMode_ = mode;
        moviePath_ = path;
        view_->setMovieStatus(session_.tasActive()?0:mode, frame, length, fps);
        if (completed || changed) updateMovieActions();
        if (closeAfterMovie_ && mode == 0 && !session_.hasUnsavedMovie() &&
            !session_.movieFileOperationPending()) {
            closeAfterMovie_ = false;
            QTimer::singleShot(0, this, [this] { close(); });
        }
    });
    connect(&session_, &EmulationSession::movieFileOperationChanged, this, [this] {
        updateMovieActions();
        updateVideoActions();
        if (closeAfterMovie_ && movieMode_ == 0 && !session_.hasUnsavedMovie() &&
            !session_.movieFileOperationPending()) {
            closeAfterMovie_ = false;
            QTimer::singleShot(0, this, [this] { close(); });
        }
    });
    connect(&session_, &EmulationSession::movieCompatibilityWarning, this,
            [this](const QString& message) {
        view_->showOsd(message, 10000, QStringLiteral("recordingCompatibility"));
    });
    connect(&session_, &EmulationSession::videoRecordingChanged, this,
            [this](bool active, bool exporting, const QString& /* path */) {
        videoPending_ = false;
        videoActive_ = active;
        view_->setVideoRecordingStatus(active && !exporting && !videoStopping_);
        // Keep the export lock until the writer reports finalization.
        if (active) videoExporting_ = exporting;
        updateMovieActions();
        updateDebugDialogs();
        updateInputEnabled();
    });
    connect(&session_, &EmulationSession::videoExportProgress, this,
            [this](quint64 done, quint64 total) {
        if(gamepadExportPage_&&!videoStopping_){gamepadExportPage_->setProperty("gamepadHeading",Localization::text(QStringLiteral("Экспорт: %1 / %2 кадров")).arg(done).arg(total));if(gamepadMenuVisible_)gamepadMenu_->update();}
        if (!videoProgress_ || videoStopping_) return;
        if (!total) {
            videoProgress_->setRange(0, 0);
            return;
        }
        videoProgress_->setRange(0, 1000);
        videoProgress_->setValue(int(std::min<long double>(1000,
            static_cast<long double>(done) * 1000 / total)));
        videoProgress_->setLabelText(Localization::text(QStringLiteral("Экспорт: %1 / %2 кадров"))
                                        .arg(done).arg(total));
    });
    connect(&session_, &EmulationSession::videoRecordingFinished, this,
            [this](const QString& path, const QString& error) {
        const bool exporting = videoExporting_;
        const bool stopped = videoStopping_;
        videoActive_ = videoPending_ = videoExporting_ = videoStopping_ = false;
        if(gamepadExportPage_){gamepadMenu_->dismissPage(gamepadExportPage_);gamepadExportPage_->deleteLater();gamepadExportPage_=nullptr;}
        view_->setVideoRecordingStatus(false);
        if (videoProgress_) {
            videoProgress_->close();
            videoProgress_->deleteLater();
            videoProgress_ = nullptr;
        }
        updateMovieActions();
        updateDebugDialogs();
        updateInputEnabled();
        if (!error.isEmpty()) {
            qWarning("Video recording failed: %s", qPrintable(error));
            if (!smokeTest_ && gamepadMenuVisible_) {
                GamepadDialogs::warning(this, Localization::text(QStringLiteral("Видео")), error);
            } else if (!smokeTest_) {
                auto* dialog = new QMessageBox(QMessageBox::Warning,
                    Localization::text(QStringLiteral("Видео")), error, QMessageBox::Ok, this);
                dialog->setTextFormat(Qt::PlainText);
                dialog->setAttribute(Qt::WA_DeleteOnClose);
                dialog->open();
            }
        } else if (!path.isEmpty()) {
            const QString text = exporting && stopped
                ? Localization::text(QStringLiteral("Экспорт остановлен. Готовая часть сохранена: %1"))
                : Localization::text(QStringLiteral("Видео сохранено: %1"));
            view_->showOsd(text.arg(QDir::toNativeSeparators(path)), 5000, QStringLiteral("video"));
        }
        if (closeAfterVideo_) {
            closeAfterVideo_ = false;
            QTimer::singleShot(0, this, [this] { close(); });
        }
    });
    achievementNetwork_ = new AchievementNetwork(dataPath_, this);
    connect(&session_, &EmulationSession::achievementHttpRequest,
            achievementNetwork_, &AchievementNetwork::perform);
    connect(achievementNetwork_, &AchievementNetwork::response,
            &session_, &EmulationSession::achievementResponse);
    connect(&session_, &EmulationSession::achievementsChanged, this,
            [this](const AchievementsState& state) {
        const bool changedGame = state.gameId != achievementsState_.gameId;
        if (!state.enabled || changedGame) view_->clearAchievementNotices();
        if (!state.enabled || !state.gameId) {
            achievementNetwork_->prefetchBadges({});
        } else if (changedGame || (achievementsState_.disconnected && !state.disconnected)) {
            QStringList badges;
            badges.reserve(state.entries.size() * 2);
            for (const auto& entry : state.entries) {
                if (!entry.badgeUrl.isEmpty()) badges.append(entry.badgeUrl);
                if (!entry.lockedBadgeUrl.isEmpty()) badges.append(entry.lockedBadgeUrl);
            }
            achievementNetwork_->prefetchBadges(badges);
        }
        achievementsState_ = state;
    });
    connect(view_, &GameView::achievementBadgeRequested,
            achievementNetwork_, &AchievementNetwork::requestBadge);
    connect(achievementNetwork_, &AchievementNetwork::badgeReady,
            view_, &GameView::setAchievementBadge);
    connect(view_, &GameView::achievementPopupStarted, this, [this](bool sound) {
        if (sound && achievementSound_ && achievementNotifications_ && osdAction_->isChecked() &&
            !muteAction_->isChecked() && !pauseAction_->isChecked() && !fastForwardActive_)
            audio_->playAchievementSound();
    });
    connect(&session_, &EmulationSession::achievementNotice, this,
            [this](const AchievementNotice& notice) {
        if (!achievementNotifications_ || !osdAction_->isChecked() ||
            (hideAchievementAvailability_ && notice.availabilityNotice) ||
            (notice.kind == AchievementNotice::Completed && !notice.hardcore)) return;
        if (notice.kind == AchievementNotice::LoadFailed) {
            view_->showOsd(notice.title, 3500, QStringLiteral("achievementLoadFailed"));
            return;
        }
        QString heading, title = notice.title;
        if (notice.kind == AchievementNotice::GameReady) {
            heading = Localization::text(QStringLiteral("ИГРА РАСПОЗНАНА"));
        } else if (notice.kind == AchievementNotice::Unlocked) {
            heading = Localization::text(QStringLiteral("ДОСТИЖЕНИЕ ОТКРЫТО"));
            if (notice.rarity > 0.0) heading += QStringLiteral(" · %1%").arg(notice.rarity, 0, 'f', 2);
            title += Localization::text(QStringLiteral(" · %1 очк.")).arg(notice.points);
        } else if (notice.kind == AchievementNotice::Completed) {
            heading = Localization::text(QStringLiteral("МАСТЕРСТВО"));
        }
        view_->showAchievementNotice(heading, title, notice.description, notice.badgeUrl,
                                     notice.kind != AchievementNotice::GameReady);
    });
    connect(&session_, &EmulationSession::achievementsHardcoreChanged, this,
            [this](bool enabled) {
        if (achievementsHardcore_ == enabled) return;
        achievementsHardcore_ = enabled;
        if (enabled && debugVideoDisabled_) {
            debugVideoDisabled_ = 0;
            applyDebugMasks();
        }
        updateDebugDialogs();
        if (enabled) {
            frameAdvanceHeld_ = frameAdvancePadHeld_ = false;
            session_.setFrameAdvanceHeld(false);
            frameBackHeld_ = frameBackPadHeld_ = false;
            session_.setFrameBackHeld(false);
            rewindHeld_ = rewindPadHeld_ = false;
            if (rewindAction_->isChecked()) rewindAction_->setChecked(false);
            updateRewind();
        }
        updateMovieActions();
        updateGameSpeedActions();
        updateInputEnabled();
    });
    session_.configureAchievements(
        settings_.value(QStringLiteral("achievements/enabled"), true).toBool(),
        AchievementsHardcoreApproved &&
            settings_.value(QStringLiteral("achievements/hardcore"), false).toBool());
    connect(&session_, &EmulationSession::cheatsChanged, this,
            [this](const CheatList& entries,int platform,bool supported,const QString& detail) {
        cheats_ = entries; cheatPlatform_ = Cheats::Platform(platform); cheatsSupported_ = supported;
        cheatsAction_->setEnabled(session_.hasGame() && supported && !loading_ &&
                                  movieMode_ == 0 && !videoExporting_ && !achievementsHardcore_);
        cheatsAction_->setToolTip(detail);
    });
    connect(&session_, &EmulationSession::discStateChanged, this,
            [this](const QStringList& paths, int index, bool ejected, bool megaLd) {
        discPaths_ = paths;
        discSides_ = megaLd;
        discIndex_ = index;
        discEjected_ = ejected;
        updateDiscMenu();
    });
    connect(view_, &GameView::spriteOwnershipRequested,
            &session_, &EmulationSession::setSpriteOwnershipEnabled);
    connect(view_, &GameView::shaderFailed, this, [this](const QString& error) {
        settings_.setValue(QStringLiteral("view/shaderPreset"), QString());
        updateShaderActions();
        if(gamepadMenuVisible_&&gamepadMenu_->filePicker()&&gamepadMenu_->filePicker()->isVisible())
            gamepadMenu_->filePicker()->setMessage(error);
        else if (!smokeTest_) GamepadDialogs::warning(this, Localization::text(QStringLiteral("Шейдер")), error);
    });
    QString shader = settings_.value(QStringLiteral("view/shaderPreset")).toString();
    if (shader == QLatin1String(":/shaders/gdapt.glslp")) {
        // Only the retired built-in resource migrates. External presets retain
        // their own paths and parameters, even if their filename is gdapt.glslp.
        settings_.remove(shaderParameterPrefix(shader));
        shader = QStringLiteral(":/shaders/refusion-dither.glslp");
    }
    if ((!shader.isEmpty() || blarggFilter_) && !applyShaderPreset(shader, shader.isEmpty() ? blarggFilter_ : 0)) {
        blarggFilter_ = 0;
        settings_.setValue(QStringLiteral("view/blarggFilter"), 0);
        settings_.setValue(QStringLiteral("view/shaderPreset"), QString());
        updateShaderActions();
    }
    view_->setIntegerScaling(settings_.value(QStringLiteral("view/integer"), false).toBool());
    const QByteArray geometry = settings_.value(QStringLiteral("window/geometry")).toByteArray();
    if (!geometry.isEmpty()) restoreGeometry(geometry);

    scriptPanels_=new ScriptPanelManager(this);
    scriptPanels_->setGamepadMode(gamepadMode_);
    connect(scriptPanels_, &ScriptPanelManager::eventRequested, this, [this](const ScriptUiEvent& event) {
        if (!session_.postScriptUiEvent(event)) scriptPanels_->rejectEvent(event);
    });
    connect(&session_, &EmulationSession::scriptUiReady, this, [this] {
        scriptPanels_->applySnapshot(session_.takeScriptUiSnapshot());
    });
    connect(&session_, &EmulationSession::scriptsReady, this, [this] {
        auto updates=session_.takeScriptUpdates();
        if (luaScriptsDialog_) luaScriptsDialog_->applyUpdates(updates);
    });
    connect(&session_, &EmulationSession::scriptAnnotationsReady, this, [this] {
        scriptAnnotations_ = session_.takeScriptAnnotations();
        if (cpuDebuggerDialog_) cpuDebuggerDialog_->setScriptLabels(scriptAnnotations_.labels);
        if (debugWatchDialog_) debugWatchDialog_->setScriptEntries(scriptAnnotations_.watches);
    });
    connect(&session_, &EmulationSession::scriptsContextChanged, this, [this] {
        if (luaScriptsDialog_) luaScriptsDialog_->discardPendingStarts();
    });
#if defined(Q_OS_WIN) || defined(Q_OS_ANDROID)
    connect(view_, &GameView::displayClockChanged, &session_, &EmulationSession::updateDisplayClock);
#endif
    connect(&session_, &EmulationSession::videoFrameReady, view_, [this] {
        QImage image, spriteOwnership; double ratio = 4.0 / 3.0;
        QRectF inputViewport;
        ScriptOverlayPtr scriptOverlay;
        if (session_.takeVideoFrame(image, ratio, &spriteOwnership, &inputViewport, &scriptOverlay)) {
            const QRectF previousViewport = view_->inputViewport();
            view_->setFrame(image, ratio, spriteOwnership, inputViewport, std::move(scriptOverlay));
            if (previousViewport != view_->inputViewport())
                for (unsigned player = 0; player < MaxGunPlayers; ++player)
                    updateGunAim(player,gunAims_[player],gunAimOffscreen_[player]);
        }
    });
    connect(&session_, &EmulationSession::audioSamples, audio_, [this](const QByteArray& pcm, int rate) {
        audio_->play(pcm, rate);
    }, Qt::DirectConnection);
    connect(&session_, &EmulationSession::audioReset, audio_, &AudioOutput::clear, Qt::DirectConnection);
    connect(audio_, &AudioOutput::clockFeedback, &session_, &EmulationSession::updateAudioClock, Qt::DirectConnection);
    scWindow_=new ScKeyboardWidget(this,false,*scCaptureAction_);
    scPanel_=new ScKeyboardWidget(surface,true,*scCaptureAction_);
    surfaceLayout->addWidget(scPanel_,1,0);
    surfaceLayout->setRowStretch(0,3);
    for(auto* keyboard : {scWindow_,scPanel_}) {
        keyboard->changed=[this](const QByteArray& keys){session_.setScKeys(keys);};
        keyboard->dismiss=[this]{scKeyboardAction_->setChecked(false);};
    }
    connect(scKeyboardAction_,&QAction::toggled,this,&MainWindow::updateScKeyboard);
    connect(scKeyboardAction_,&QAction::triggered,this,[this](bool on){
        if(gamepadMode_ && on)showGamepadMenu(false);
    });
    connect(&session_, &EmulationSession::scChanged,this,[this](unsigned profile){
        scCaptureAction_->setChecked(false);
        scMenu_->menuAction()->setVisible(profile!=0);
        scWindow_->configure(profile);
        scPanel_->configure(profile);
        scKeyboardAction_->setChecked(profile!=0);
        updateScKeyboard();
    });
    picoWindows_=new PicoWindows(session_,dataPath_,this);
    picoWindows_->setWorkspaceWidthPercent(settings_.value(QStringLiteral("ui/picoPanelWidth"),50).toInt());
    connect(input_, &InputManager::picoPenMoved,picoWindows_,&PicoWindows::movePen);
    connect(picoWindows_,&PicoWindows::mouseMotion,this,[this](double dx,double dy){deliverMouseMotion(0,dx,dy);});
    connect(picoWindows_,&PicoWindows::mouseButtonsChanged,this,[this](unsigned buttons){
        gunMasks_[0]=((buttons&1)?2u:0u)|((buttons&2)?1u:0u)|((buttons&4)?256u:0u);
        session_.setButtons(0,padMasks_[0]|gunMasks_[0]);
    });
    connect(picoWindows_, &PicoWindows::workspaceChanged,this,[this]{
        view_->setPicoPanelWidth(picoWindows_->workspaceWidth());
#ifdef Q_OS_ANDROID
        if(androidPad_) androidPad_->setPanelWidth(picoWindows_->workspaceWidth());
#endif
        if(gamepadPicoAction_){gamepadPicoAction_->setVisible(picoWindows_->active());gamepadPicoAction_->setChecked(picoWindows_->workspaceOpen());}
        updatePicoHints();
        if(!gamepadMenuVisible_)restoreInputFocus();
        updateInputEnabled();
    });
    // Switching either accessory must release held keys and commands,
    // without disturbing a connected gamepad.
    const auto releasePcKeyboard = [this] {
        const auto held = std::exchange(heldCommandChords_, {});
        for (int command : held) handleInputCommand(command, false, true);
        input_->releaseKeyboard();
    };
    connect(picoWindows_, &PicoWindows::keyboardCaptureChanged, this, releasePcKeyboard);
    connect(scCaptureAction_, &QAction::toggled, this, releasePcKeyboard);
    connect(&session_, &EmulationSession::picoChanged,this,[this](const QByteArray& hash,unsigned profile){
        picoWindows_->setGame(hash,profile);picoMenu_->menuAction()->setVisible(profile!=0);picoSeparator_->setVisible(profile!=0);
        if(picoWindows_->hasMouse())view_->setAnalogMousePlayer(0,ControllerType::Mouse);
    });
    connect(&session_, &EmulationSession::gameLoaded, this, [this](const QString& path, double, const QString& contentName, ConsoleProfile profile) {
        view_->resetShaderHistory();
        setLoadingUi(false);
        currentRom_ = path;
        activeInputProfile_ = profile;
        input_->setProfile(activeInputProfile_);
        updateGunConfiguration();
        currentGameName_ = displayName(contentName);
        clearDebugProjectForGame(path, contentName);
        setWindowTitle(QStringLiteral("%1 — Kega Refusion").arg(currentGameName_));
        recentPaths_.removeAll(path);
        if (!DataFolders::isSessionTemporaryPath(dataPath_, path)) {
            recentPaths_.prepend(path);
            while (recentPaths_.size() > 10) recentPaths_.removeLast();
        }
        updateRecentMenu();
        if (gamepadMode_) showGamepadMenu(false);
        refreshGamepadMenu();
        restoreInputFocus();
        updateInputEnabled();
        updateMovieActions();
        updateGameSpeedActions();
        view_->setInputDisplay(session_.inputDisplay());
    });
    connect(&session_, &EmulationSession::gameClosed, this, [this] {
        setLoadingUi(false);
        currentRom_.clear(); currentGameName_.clear();
        scCaptureAction_->setChecked(false);
        scMenu_->menuAction()->setVisible(false);
        scKeyboardAction_->setChecked(false);
        picoWindows_->setGame({},0);picoMenu_->menuAction()->setVisible(false);picoSeparator_->setVisible(false);
        ++debugProjectContext_;
        debugProjectPending_.reset();
        if (cpuDebuggerDialog_) cpuDebuggerDialog_->cancelProjectImport();
        updateDebugProjectActions();
        padMasks_.fill(0); gunMasks_.fill(0);
        view_->clearGame();
        gamepadMenu_->clearBackground();
        view_->setInputDisplay(session_.inputDisplay());
        movieMode_ = 0;
        moviePending_ = false;
        moviePath_.clear();
        updateMovieActions();
        updateGameSpeedActions();
        setWindowTitle(QStringLiteral("Kega Refusion"));
        for (auto* action : {pauseAction_,resetAction_,hardResetAction_,fastForwardAction_,
                             rewindAction_,saveAction_,loadAction_,saveFileAction_,loadFileAction_}) action->setEnabled(false);
        if (gamepadMode_) showGamepadMenu(true);
        else restoreInputFocus();
        refreshGamepadMenu();
        if (gamepadMode_) { gamepadMenu_->resetSelection();gamepadMenu_->showLibrary(); }
        updateInputEnabled();
    });
    connect(&session_, &EmulationSession::pausedChanged, this, [this](bool paused) {
        setPausedUi(paused);
    });
    connect(&session_, &EmulationSession::effectivePauseChanged, view_, &GameView::setPausedStatus);
    connect(&session_, &EmulationSession::rewindingChanged, view_, &GameView::setRewindStatus);
    connect(&session_, &EmulationSession::rewindProgress, view_, &GameView::setRewindProgress);
    connect(&session_, &EmulationSession::stateSlotsChanged, this, [this](int selected, unsigned occupied) {
        occupiedSlots_ = occupied;
        gamepadSlotDates_.clear();refreshGamepadSlots();
        if(gamepadMenuVisible_ && gamepadMenu_->activePage() &&
           (gamepadMenu_->activePage()==gamepadSlotsMenu_ || gamepadMenu_->activePage()->property("gamepadSlot").isValid()))requestGamepadSlots();
        if (selected >= 0 && selected == stateSlot_ && session_.hasGame())
            view_->showStateSlots(stateSlot_, occupiedSlots_);
    });
    connect(&session_, &EmulationSession::notification, this, [](const QString& text) {
        qWarning("%s", qPrintable(text));
    });
    connect(&session_, &EmulationSession::actionCompleted, this, [this](const QString& text) {
        view_->showOsd(text, 2000, QStringLiteral("action"));
    });
    connect(&session_, &EmulationSession::actionNotice, this, [this](const QString& text) {
        view_->showOsd(Localization::text(text), 2000, QStringLiteral("action"));
    });
    connect(&session_, &EmulationSession::errorOccurred, this, [this](const QString& text) {
        if (loading_) input_->setProfile(activeInputProfile_);
        setLoadingUi(false);
        moviePending_ = false;
        closeAfterMovie_ = false;
        updateMovieActions();
        updateInputEnabled();
        if(gamepadMenuVisible_ && gamepadMenu_->library()->isVisible())gamepadMenu_->library()->setMessage(text);
        else if (!smokeTest_) GamepadDialogs::warning(this, QStringLiteral("Kega Refusion"), text);
    });

    inputTimer_ = new QTimer(this);
    inputTimer_->setInterval(8);
    connect(inputTimer_, &QTimer::timeout, this, &MainWindow::updateInputEnabled);
    inputTimer_->start();
#ifdef Q_OS_ANDROID
    menuBar()->hide();
    setGamepadMode(true);
    connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state) {
        if (state!=Qt::ApplicationActive) {
            inputTimer_->stop();
            androidPad_->release();
            releaseInput(true);
            session_.setBackgroundPaused(true);
            audio_->clear();
            if (netplay_->active() && state==Qt::ApplicationSuspended) netplay_->leaveSession();
            // Android can reclaim a stopped process without another callback.
            // Only flush changed cartridge/BRAM data, never create a save state.
            if (androidResources_.leave(state==Qt::ApplicationHidden || state==Qt::ApplicationSuspended)) {
                memoryRecovery_->stop();
                session_.flushBattery();
                settings_.sync();
            }
        } else {
            audio_->refreshOutputDevice();
            if (androidResources_.resume() && session_.hasGame() && !gamepadMenuVisible_ && !netplay_->active() && !videoExporting_)
                showGamepadMenu(true);
            gamepadMenu_->library()->trimImages(true);
            if (androidResources_.pressure) memoryRecovery_->start();
            if (androidTrimNotice_ && session_.hasGame()) {
                view_->showOsd(Localization::text(QStringLiteral("Мало памяти. История перемотки сокращена.")));
            }
            androidTrimNotice_=false;
            inputTimer_->start();
            updateInputEnabled();
            view_->update();
        }
    });
#else
    if (settings_.value(QStringLiteral("ui/startInGamepadMode"), false).toBool())
        QTimer::singleShot(0, this, [this] { setGamepadMode(true); });
    if (settings_.value(QStringLiteral("window/fullscreen"), false).toBool())
        QTimer::singleShot(0, this, [this] { setFullscreenMode(true); });
#endif
    qApp->installEventFilter(this);
#ifdef Q_OS_WIN
    qApp->installNativeEventFilter(this);
#endif
}

MainWindow::~MainWindow() {
    if (coverageTimer_) coverageTimer_->stop();
    if (coverageDialog_) {
        disconnect(coverageDialog_, nullptr, this, nullptr);
        DebugCoverageCommand command;
        command.kind = DebugCoverageCommand::Stop;
        session_.coverageCommand(command);
    }
    if (traceTimer_) traceTimer_->stop();
    if (traceDialog_) {
        disconnect(traceDialog_, nullptr, this, nullptr);
        DebugTraceCommand command;
        command.kind = DebugTraceCommand::Stop;
        session_.traceCommand(command);
    }
    if (debuggerTimer_) debuggerTimer_->stop();
    if (cpuDebuggerDialog_) {
        disconnect(cpuDebuggerDialog_, nullptr, this, nullptr);
        DebuggerCommand request;
        request.kind = DebuggerCommand::Detach;
        session_.debuggerCommand(request);
    }
    if (inspectionTimer_) inspectionTimer_->stop();
    session_.requestInspection({});
#ifdef Q_OS_WIN
    qApp->removeNativeEventFilter(this);
#endif
    if (volumeSaveTimer_ && volumeSaveTimer_->isActive()) flushVolumePreference();
    if (netplay_) netplay_->leaveSession();
    inputTimer_->stop();
#ifdef Q_OS_ANDROID
    delete androidPad_;
    androidPad_=nullptr;
#endif
    session_.shutdown();
    // Join the PCM producer before stopping the audio worker.
    audio_->shutdown();
    netplay_->finishTemporarySessions();
}

void MainWindow::createGamepadMenu() {
    gamepadMenu_->configureLibrary(settings_,dataPath_);
#ifdef Q_OS_ANDROID
    gamepadMenu_->library()->catalog()->setImageLimit(AndroidResourcePolicy::imageSlots(androidSmall_));
    memoryRecovery_=new QTimer(this);
    memoryRecovery_->setSingleShot(true);
    memoryRecovery_->setInterval(60000);
    connect(memoryRecovery_,&QTimer::timeout,this,[this] {
        if (QGuiApplication::applicationState()!=Qt::ApplicationActive) return;
        if (QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<jboolean>("lowMemory")) {
            memoryRecovery_->start();
            return;
        }
        androidResources_.pressure=false;
        gamepadMenu_->library()->catalog()->setImageLimit(AndroidResourcePolicy::imageSlots(androidSmall_));
        session_.setRewindMemoryMiB(settings_.value("emulation/rewindMemoryMiB").toInt());
    });
    androidPad_=new AndroidPad(view_,input_,gamepadMenu_,settings_);
    connect(androidPad_,&AndroidPad::trimMemory,this,&MainWindow::trimAndroidMemory);
    connect(androidPad_,&AndroidPad::audioFocus,this,[this](bool available,bool duck) {
        androidAudioFocus_=available;
        androidDuck_=duck;
        audio_->setVolume(duck ? volume_/4 : volume_);
        audio_->setMuted(!available || muteAction_->isChecked());
        if(!available) {
            audio_->clear();
            if (!netplay_->active() && !gamepadMenuVisible_) showGamepadMenu(true);
        }
    });
    connect(androidPad_,&AndroidPad::rootBack,this,[this] {
        if(session_.hasGame()) gamepadMenu_->navigate(MenuNavigation::Back);
        else QJniObject(QNativeInterface::QAndroidApplication::context()).callMethod<void>("minimize");
    });
    connect(androidPad_,&AndroidPad::openMenu,this,[this]{
        if(androidPad_->editing()) androidPad_->finishEditing();
        else showGamepadMenu(true);
    });
    connect(androidPad_,&AndroidPad::editLayout,this,[this]{
        if (session_.hasGame() && !netplay_->active()) showGamepadMenu(false);
    });
    connect(gamepadMenu_->library(),&GamepadLibrary::chooseDocument,androidPad_,&AndroidPad::chooseDocument);
    connect(androidPad_,&AndroidPad::documentChosen,this,[this](const QString& uri,const QString& name,bool tree){
        const QString path=AndroidStorage::mount(settings_,uri,name,tree);
        if(path.isEmpty()) {
            gamepadMenu_->library()->setMessage(Localization::text(QStringLiteral("Нет доступа к файлу или папке")));
            return;
        }
        if (tree) gamepadMenu_->library()->addDocumentRoot(path);
        else openRom(path,true);
    });
#endif
    gamepadMenu_->library()->setMediaRoot(DataFolders::path(dataPath_,QStringLiteral("library-media")));
    connect(gamepadMenu_->library(),&GamepadLibrary::openRequested,this,[this](const QString& path,int member,const QString& name,qint64 size) {
        if(loading_||moviePending_||videoExporting_)return;
        const RomArchive::Entry entry{name,member,size};
        openRom(path,true,member>=0?&entry:nullptr);
    });
    connect(gamepadMenu_->library(),&GamepadLibrary::missingPaths,this,[this](const QStringList& paths) {
        for(const auto& path:paths)recentPaths_.removeAll(path);
        settings_.setValue(QStringLiteral("recent/files"),recentPaths_);
        updateRecentMenu();
    });
    connect(gamepadMenu_->library(),&GamepadLibrary::recentRemoved,this,[this](const QString& path) {
        recentPaths_.removeAll(path);
        settings_.setValue(QStringLiteral("recent/files"),recentPaths_);
        updateRecentMenu();
    });
    auto add = [this](const QString& text, int section, auto callback) {
        auto* action = new QAction(Localization::text(text), this);
        connect(action, &QAction::triggered, this, callback);
        gamepadMenu_->addEntry(action, section);
        return action;
    };
    gamepadResumeAction_ = add(QStringLiteral("Вернуться в игру"), 0, [this] { showGamepadMenu(false); });
    gamepadMenu_->addEntry(saveAction_);
    gamepadMenu_->addEntry(loadAction_);
    gamepadSlotsMenu_=new QMenu(Localization::text(QStringLiteral("Сохранения")),this);
    gamepadSlotsMenu_->setObjectName(QStringLiteral("gamepadSlotsMenu"));
    gamepadSlotAction_=gamepadSlotsMenu_->menuAction();
    gamepadMenu_->addEntry(gamepadSlotAction_,0,true);
    for(int slot=0;slot<10;++slot){
        auto* menu=gamepadSlotsMenu_->addMenu(QString::number(slot));gamepadSlotMenus_[slot]=menu;
        menu->setProperty("gamepadSlot",slot);
        auto* save=menu->addAction(Localization::text(QStringLiteral("Сохранить")));
        auto* load=menu->addAction(Localization::text(QStringLiteral("Загрузить")));
        gamepadSaveSlots_[slot]=save;gamepadLoadSlots_[slot]=load;
        connect(save,&QAction::triggered,this,[this,slot]{
            if(!saveAction_->isEnabled())return;
            setSlot(slot);showGamepadMenu(false);saveAction_->trigger();
        });
        connect(load,&QAction::triggered,this,[this,slot]{
            if(!loadAction_->isEnabled() || !(occupiedSlots_&(1u<<slot)))return;
            setSlot(slot);showGamepadMenu(false);loadAction_->trigger();
        });
    }
    gamepadSlotsMenu_->addAction(saveFileAction_);gamepadSlotsMenu_->addAction(loadFileAction_);
    auto* console=new QMenu(Localization::text(QStringLiteral("Консоль")),this);
    console->addMenu(discDriveMenu_);
    console->addMenu(scMenu_);
    gamepadPicoAction_=console->addAction(QStringLiteral("Sega Pico"));
    gamepadPicoAction_->setObjectName(QStringLiteral("gamepadPicoAction"));gamepadPicoAction_->setCheckable(true);
    gamepadPicoAction_->setVisible(false);
    connect(gamepadPicoAction_,&QAction::triggered,this,[this](bool on){picoWindows_->setWorkspaceOpen(on);if(on)showGamepadMenu(false);});
    console->addAction(pauseAction_);console->addAction(resetAction_);console->addAction(hardResetAction_);
    console->addMenu(regionMenu_);console->addMenu(gameSpeedMenu_);
    console->addAction(fastForwardAction_);console->addAction(rewindAction_);
    console->addAction(frameAdvanceAction_);console->addAction(frameBackAction_);
    discDriveMenu_->menuAction()->setProperty("gamepadHideWhenDisabled",true);
    gamepadMenu_->addEntry(console->menuAction());
    auto* actions=new QMenu(Localization::text(QStringLiteral("Действия")),this);
    actions->addAction(screenshotAction_);
    auto* inputMovies=actions->addMenu(Localization::text(QStringLiteral("Ввод")));
    inputMovies->setObjectName(QStringLiteral("gamepadMoviesMenu"));
    for(auto* action:{movieRecordAction_,moviePlayAction_,movieResumeAction_,movieTakeoverAction_,movieRerecordAction_,movieStopAction_})inputMovies->addAction(action);
    auto* scriptsAction=findChild<QAction*>(QStringLiteral("luaScriptsAction"));
    scriptsAction->setProperty("gamepadOpensPage",true);actions->addAction(scriptsAction);
    actions->addMenu(videoMenu_);actions->addAction(findChild<QAction*>(QStringLiteral("achievementsAction")));actions->addAction(cheatsAction_);
    cheatsAction_->setProperty("gamepadOpensPage",true);
    findChild<QAction*>(QStringLiteral("achievementsAction"))->setProperty("gamepadOpensPage",true);
    gamepadMenu_->addEntry(actions->menuAction());
    netplay_->setGamepadMenu(gamepadMenu_);
    auto* online=findChild<QMenu*>(QStringLiteral("onlineMenu"));
    actions->addMenu(online);
    for(auto* a:online->actions())if(a->objectName()!=QStringLiteral("netplayLeaveAction"))a->setProperty("gamepadOpensPage",true);

    add(QStringLiteral("Библиотека"),0,[this]{gamepadMenu_->showLibrary();})->setProperty("gamepadEmptyDefault",true);
#ifndef Q_OS_ANDROID
    auto* gamepadExitAction = add(QStringLiteral("Выход"), 0, [] {});
    gamepadExitAction->setObjectName(QStringLiteral("gamepadExit"));
    gamepadExitAction->setProperty("gamepadBottom",true);
    auto* confirmExit=new QMenu(Localization::text(QStringLiteral("Выйти из эмулятора?")),this);
    confirmExit->setProperty("gamepadDefaultBack",true);
    confirmExit->setProperty("gamepadHeading",Localization::text(QStringLiteral("Выйти из эмулятора?")));
    gamepadExitAction->setMenu(confirmExit);
    auto* confirmYes=confirmExit->addAction(Localization::text(QStringLiteral("Да, выйти")));
    connect(confirmYes,&QAction::triggered,this,[this]{close();});
#endif
    auto* image=new QMenu(Localization::text(QStringLiteral("Изображение")),this);
    image->setObjectName(QStringLiteral("gamepadImageMenu"));
#ifdef Q_OS_ANDROID
    androidPad_->configureMenu(image->addMenu(Localization::text(QStringLiteral("Экранные кнопки"))));
#else
    image->addAction(fullscreenAction_);
#endif
    image->addMenu(findChild<QMenu*>(QStringLiteral("aspectMenu")));
    image->addAction(findChild<QAction*>(QStringLiteral("integerScaleAction")));
    auto* shaders=new QMenu(Localization::text(QStringLiteral("Шейдер")),image);
    // Built-in effects use the original exclusive QAction group and callbacks.
    for(auto* action:findChild<QMenu*>(QStringLiteral("shaderMenu"))->actions())
        if(action->isCheckable())shaders->addAction(action);
    shaders->addAction(findChild<QAction*>(QStringLiteral("shaderLoad")));
    gamepadShaderParameters_=shaders->addMenu(Localization::text(QStringLiteral("Параметры…")));
    gamepadShaderParameters_->setObjectName(QStringLiteral("gamepadShaderParameters"));
    gamepadShaderParameters_->setEnabled(shaderParametersAction_->isEnabled());
    connect(shaderParametersAction_,&QAction::changed,this,[this]{gamepadShaderParameters_->setEnabled(shaderParametersAction_->isEnabled());});
    image->addMenu(shaders);image->addAction(osdAction_);image->addAction(fpsAction_);
    image->addAction(findChild<QAction*>(QStringLiteral("inputDisplayAction")));
    image->addMenu(findChild<QMenu*>(QStringLiteral("runTimerMenu")));
    auto* sound=new QMenu(Localization::text(QStringLiteral("Звук")),this);
    sound->setObjectName(QStringLiteral("gamepadSoundMenu"));
    auto* menuSounds=sound->addAction(Localization::text(QStringLiteral("Звуки меню")));
    menuSounds->setObjectName(QStringLiteral("gamepadMenuSounds"));menuSounds->setCheckable(true);
    menuSounds->setChecked(settings_.value(QStringLiteral("ui/gamepadSounds"),true).toBool());
    gamepadMenu_->setSoundsEnabled(menuSounds->isChecked());
    connect(menuSounds,&QAction::toggled,this,[this](bool enabled){
        settings_.setValue(QStringLiteral("ui/gamepadSounds"),enabled);
        gamepadMenu_->setSoundsEnabled(enabled);audio_->setMenuSoundsEnabled(enabled&&gamepadMenuVisible_);
    });
    connect(gamepadMenu_,&GamepadMenu::soundRequested,audio_,&AudioOutput::playMenuSound);
    gamepadVolumeAction_=new QAction(this);gamepadVolumeAction_->setProperty("gamepadAdjustable",true);
    connect(gamepadVolumeAction_,&QAction::triggered,this,[this]{setVolume(volume_+5);});
    sound->addAction(gamepadVolumeAction_);sound->addAction(muteAction_);sound->addAction(smsFmAction_);
    gamepadMenu_->setActionHint(smsFmAction_,Localization::text(QStringLiteral("Применяется после сброса или загрузки игры")));
    auto* latency=sound->addMenu(Localization::text(QStringLiteral("Задержка звука")));
    auto* latencyGroup=new QActionGroup(latency);latencyGroup->setExclusive(true);
    const QString latencyLabels[]={Localization::text(QStringLiteral("Обычный")),Localization::text(QStringLiteral("Низкая задержка")),Localization::text(QStringLiteral("Повышенная устойчивость"))};
    for(int i=0;i<3;++i){auto* action=latency->addAction(latencyLabels[i]);action->setCheckable(true);latencyGroup->addAction(action);
        action->setObjectName(QStringLiteral("gamepadLatency%1").arg(i));gamepadLatencyActions_.push_back(action);connect(action,&QAction::triggered,this,[this,i]{setAudioLatency(i);});}
    gamepadLowPassAction_=sound->addAction(Localization::text(QStringLiteral("Фильтр низких частот (Low-pass)")));
    gamepadLowPassAction_->setObjectName(QStringLiteral("gamepadAudioLowPass"));
    gamepadLowPassAction_->setCheckable(true);
    connect(gamepadLowPassAction_,&QAction::triggered,this,&MainWindow::setAudioLowPass);
    gamepadMenu_->addEntry(image->menuAction(),1);gamepadMenu_->addEntry(sound->menuAction(),1);
    gamepadMenu_->setInputManager(input_);
    new GamepadControls(*input_,*gamepadMenu_,[this]{return movieMode_ != 0 || moviePending_ || session_.networkClient() || session_.networkLinkCable();});
    auto* settings=add(QStringLiteral("Настройки…"), 1, [this] { editSettings(); });
    settings->setObjectName(QStringLiteral("gamepadSettings"));settings->setProperty("gamepadOpensPage",true);
    connect(gamepadMenu_,&GamepadMenu::pageOpened,this,[this](QMenu* page){
        refreshGamepadMenu();
        if(page==gamepadShaderParameters_)populateGamepadShaderParameters();
        if(page==gamepadSlotsMenu_)requestGamepadSlots();
        else if(page->property("gamepadSlot").isValid()){
            setSlot(page->property("gamepadSlot").toInt());
            gamepadMenu_->library()->catalog()->requestImages({page->property("previewPath").toString()});
        }
    });
    connect(&session_,&EmulationSession::stateSlotDetailsReady,this,
            [this](quint64 request,unsigned occupied,const QVector<qint64>& modified,const QStringList& paths){
        if(request!=gamepadSlotRequest_)return;
        gamepadSlotsPending_=false;
        if(gamepadSlotsDirty_){gamepadSlotsDirty_=false;requestGamepadSlots();return;}
        if(!gamepadMenuVisible_)return;
        occupiedSlots_=occupied;gamepadSlotDates_=modified;
        for(int i=0;i<10;++i){gamepadSlotMenus_[i]->setProperty("previewPath",paths.value(i));gamepadSlotMenus_[i]->setProperty("gamepadHasPreview",true);}
        if(auto* page=gamepadMenu_->activePage();page&&page->property("gamepadSlot").isValid())gamepadMenu_->library()->catalog()->requestImages({page->property("previewPath").toString()});
        refreshGamepadSlots();
    });
    connect(&session_,&EmulationSession::statePreviewSaved,gamepadMenu_->library()->catalog(),&GameLibrary::savePreview);
    connect(gamepadMenu_->library()->catalog(),&GameLibrary::imagesChanged,gamepadMenu_,[this]{if(gamepadMenuVisible_)gamepadMenu_->update();});
    connect(saveAction_,&QAction::changed,this,&MainWindow::refreshGamepadSlots);
    connect(loadAction_,&QAction::changed,this,&MainWindow::refreshGamepadSlots);
    gamepadThemeAction_=new QAction(this);
    gamepadThemeAction_->setObjectName(QStringLiteral("gamepadThemeAction"));
    gamepadMenu_->addEntry(gamepadThemeAction_,1,true);
    gamepadMenu_->setTheme(GamepadMenu::Theme(std::clamp(settings_.value(QStringLiteral("ui/gamepadTheme"),0).toInt(),0,2)));
    connect(gamepadThemeAction_,&QAction::triggered,this,[this]{setGamepadTheme((int(gamepadMenu_->theme())+1)%3);});
#ifndef Q_OS_ANDROID
    add(QStringLiteral("Настольный режим"), 1, [this] { setGamepadMode(false); });
    gamepadMenu_->addEntry(gamepadExitAction, 1);
#endif
    connect(gamepadMenu_, &GamepadMenu::activated, this, [this](QAction* action) {
        if (!action || !action->isEnabled() || loading_ || moviePending_ || (videoExporting_ && action!=videoStopAction_)) return;
        if (action == saveAction_ || action == loadAction_ || action == resetAction_ || action == hardResetAction_ ||
            action == frameAdvanceAction_ || action == frameBackAction_ || action == fastForwardAction_ || action == rewindAction_ || action == screenshotAction_)
            showGamepadMenu(false);
        action->trigger();
        refreshGamepadMenu();
    });
#ifdef Q_OS_ANDROID
    connect(gamepadMenu_, &GamepadMenu::touchValueChanged, this, [this](QAction* action,double value){
        if (loading_ || moviePending_ || videoExporting_) return;
        if (action==gamepadVolumeAction_) setVolume(qRound(value));
        else if(action->property("shaderParameterId").isValid()) {
            const auto id=action->property("shaderParameterId").toString();
            if(setShaderParameter(id,value)) {
                for(const auto& parameter:view_->shaderParameters()) if(parameter.id==id) {
                    action->setText(Localization::text(parameter.label)+QStringLiteral(": %1").arg(parameter.value,0,'g',6));
                    gamepadMenu_->setTouchRange(action,parameter.value,parameter.minimum,parameter.maximum,parameter.step>0?parameter.step:.01,Localization::text(parameter.label));
                    break;
                }
            }
        }
    });
#endif
    connect(gamepadMenu_, &GamepadMenu::adjusted, this, [this](QAction* action, int direction) {
        if (loading_ || moviePending_ || videoExporting_) return;
        if (action == gamepadSlotAction_) setSlot(stateSlot_+10+direction);
        if(action->property("shaderParameterId").isValid())adjustGamepadShaderParameter(action,direction);
        if (action == gamepadVolumeAction_) setVolume(volume_+5*direction);
        if (action == gamepadThemeAction_) setGamepadTheme((int(gamepadMenu_->theme())+3+direction)%3);
        refreshGamepadMenu();
    });
    connect(gamepadMenu_, &GamepadMenu::backRequested, this, [this] {
        if (session_.hasGame()) showGamepadMenu(false);
        else gamepadMenu_->showLibrary();
    });
    connect(this, &MainWindow::volumeChanged, this, [this] { if (gamepadMenuVisible_) refreshGamepadMenu(); });
    connect(input_, &InputManager::systemMenuRequested, this, [this] {
        if (!gamepadMenuVisible_ && picoWindows_->returnToWorkspaceNavigation()) return;
        if (!gamepadMode_) setGamepadMode(true);
        else showGamepadMenu(!gamepadMenuVisible_);
        if(gamepadMenuVisible_){if(gamepadExportPage_)gamepadMenu_->openPage(gamepadExportPage_);gamepadMenu_->useNavigation();}
    });
    // Dispatch outside inputTimer_'s timeout. Actions can run nested event loops
    // (settings, file picker, confirmation); that same timer cannot reenter its
    // timeout while it is still delivering a controller event.
    connect(input_, &InputManager::menuNavigated, this, [this](MenuNavigation navigation){
        const auto epoch=gamepadNavigationEpoch_;
        QMetaObject::invokeMethod(this,[this,epoch,navigation]{
            if(epoch!=gamepadNavigationEpoch_)return;
            gamepadMenu_->useGamepad();updatePicoHints();
            if(!gamepadMenuVisible_&&scPanel_&&scPanel_->isVisible())scPanel_->navigate(navigation);
            else if(!gamepadMenuVisible_&&picoWindows_->workspacePenActive()&&navigation==MenuNavigation::Back)picoWindows_->returnToWorkspaceNavigation();
            else if(!gamepadMenuVisible_&&picoWindows_->workspaceNavigating())picoWindows_->navigate(navigation);
            else gamepadMenu_->navigate(navigation);
        },Qt::QueuedConnection);
    });
    connect(input_, &InputManager::menuConfirmChanged, this, [this](bool pressed){
        const auto epoch=gamepadNavigationEpoch_;
        QMetaObject::invokeMethod(this,[this,epoch,pressed]{
            if(epoch!=gamepadNavigationEpoch_)return;
            if(pressed)gamepadMenu_->useGamepad();
            updatePicoHints();
            if(!gamepadMenuVisible_&&scPanel_&&scPanel_->isVisible())scPanel_->confirm(pressed);
            else if(!gamepadMenuVisible_&&picoWindows_->workspaceNavigating())picoWindows_->confirm(pressed);
            else gamepadMenu_->setConfirmPressed(pressed);
        },Qt::QueuedConnection);
    });
    connect(input_, &InputManager::menuNavigationCancelled, gamepadMenu_, &GamepadMenu::cancelPress);
    connect(input_, &InputManager::menuNavigationCancelled,this,[this]{++gamepadNavigationEpoch_;if(scPanel_)scPanel_->confirm(false);if(picoWindows_)picoWindows_->cancelWorkspaceInput();});
    connect(input_, &InputManager::menuDeviceChanged, gamepadMenu_, &GamepadMenu::setDeviceHints);
    connect(input_, &InputManager::menuDeviceChanged, this, &MainWindow::updatePicoHints);
    refreshGamepadMenu();
}
void MainWindow::setAudioLatency(int value) {
    const auto profile=AudioQueue::normalizeProfile(value);
    if(profile!=audio_->latencyProfile())audio_->setLatencyProfile(profile);
    settings_.setValue(QStringLiteral("audio/latencyProfile"),int(profile));
    if(gamepadLowPassAction_)refreshGamepadMenu();
}
void MainWindow::setAudioLowPass(bool enabled) {
    if(settings_.value(QStringLiteral("audio/lowPass"),false).toBool()!=enabled){
        settings_.setValue(QStringLiteral("audio/lowPass"),enabled);session_.setAudioLowPass(enabled);
    }
    if(gamepadLowPassAction_)refreshGamepadMenu();
}
void MainWindow::requestGamepadSlots() {
    if(!gamepadMenuVisible_ || !session_.hasGame())return;
    if(gamepadSlotsPending_){gamepadSlotsDirty_=true;return;}
    gamepadSlotsPending_=true;session_.requestSlotDetails(++gamepadSlotRequest_);
}
void MainWindow::refreshGamepadSlots() {
    if(!gamepadSlotsMenu_)return;
    QString reason;
    if(!session_.hasGame())reason=Localization::text(QStringLiteral("Сначала откройте игру"));
    else if(session_.tasActive())reason=Localization::text(QStringLiteral("Недоступно в редакторе TAS"));
    else if(moviePending_ || loading_ || videoExporting_)reason=Localization::text(QStringLiteral("Дождитесь завершения операции"));
    for(int slot=0;slot<10;++slot){
        auto* menu=gamepadSlotMenus_[slot];if(!menu)continue;
        const bool occupied=occupiedSlots_&(1u<<slot);
        const auto stamp=gamepadSlotDates_.value(slot);
        const QString status=!occupied?Localization::text(QStringLiteral("Пусто")):
            stamp>0?QLocale().toString(QDateTime::fromMSecsSinceEpoch(stamp).toLocalTime(),QLocale::ShortFormat):Localization::text(QStringLiteral("Занято"));
        menu->setTitle(Localization::text(QStringLiteral("Слот %1 — %2")).arg(slot).arg(status));
        gamepadSaveSlots_[slot]->setEnabled(saveAction_->isEnabled());
        gamepadLoadSlots_[slot]->setEnabled(loadAction_->isEnabled()&&occupied);
        gamepadSaveSlots_[slot]->setProperty("gamepadDisabledReason",reason);
        gamepadLoadSlots_[slot]->setProperty("gamepadDisabledReason",!reason.isEmpty()?reason:
            achievementsHardcore_?Localization::text(QStringLiteral("Недоступно в Hardcore")):
            !occupied?Localization::text(QStringLiteral("Слот пуст")):Localization::text(QStringLiteral("Недоступно сейчас")));
        gamepadMenu_->setActionHint(menu->menuAction(),stamp>0?status:QString());
        gamepadMenu_->setActionHint(gamepadSaveSlots_[slot],occupied?Localization::text(QStringLiteral("Предыдущее сохранение останется в резервной копии")):status);
    }
}
void MainWindow::setGamepadTheme(int theme) {
    theme=std::clamp(theme,0,2);
    gamepadMenu_->setTheme(GamepadMenu::Theme(theme));
    settings_.setValue(QStringLiteral("ui/gamepadTheme"),theme);
    picoWindows_->setWorkspaceTheme(gamepadMenu_->darkTheme());
    refreshGamepadMenu();
}
void MainWindow::refreshGamepadMenu() {
    if (!gamepadResumeAction_) return;
    if(picoWindows_)picoWindows_->setWorkspaceTheme(gamepadMenu_->darkTheme());
    QString disabledReason;
    if(!session_.hasGame())disabledReason=Localization::text(QStringLiteral("Сначала откройте игру"));
    else if(loading_ || moviePending_ || videoExporting_)disabledReason=Localization::text(QStringLiteral("Дождитесь завершения операции"));
    else if(achievementsHardcore_)disabledReason=Localization::text(QStringLiteral("Недоступно в Hardcore"));
    else if(movieMode_)disabledReason=Localization::text(QStringLiteral("Параметры зафиксированы записью ввода"));
    for(auto* action:{saveAction_,loadAction_,resetAction_,hardResetAction_,regionMenu_->menuAction(),rewindAction_,frameAdvanceAction_,frameBackAction_})
        action->setProperty("gamepadDisabledReason",disabledReason);
    const QString themeNames[]={Localization::text(QStringLiteral("Автоматически")),
        Localization::text(QStringLiteral("Светлая")),Localization::text(QStringLiteral("Тёмная"))};
    gamepadThemeAction_->setText(Localization::text(QStringLiteral("Тема: %1")).arg(themeNames[int(gamepadMenu_->theme())]));
    gamepadMenu_->setGameTitle(currentGameName_);
    gamepadResumeAction_->setEnabled(session_.hasGame() && !loading_);
    gamepadSlotAction_->setEnabled(session_.hasGame() && !loading_);
    gamepadSlotAction_->setText(Localization::text(QStringLiteral("Сохранения: слот %1")).arg(stateSlot_));
    refreshGamepadSlots();
    for(int i=0;i<gamepadLatencyActions_.size();++i)gamepadLatencyActions_[i]->setChecked(i==int(audio_->latencyProfile()));
    gamepadLowPassAction_->setChecked(settings_.value(QStringLiteral("audio/lowPass"),false).toBool());
    gamepadVolumeAction_->setText(Localization::text(QStringLiteral("Громкость: %1%")).arg(volume_));
    gamepadMenu_->setTouchRange(gamepadVolumeAction_,volume_,0,100,1,
                               Localization::text(QStringLiteral("Громкость")),QString::number(volume_)+"%");
}
void MainWindow::updateScKeyboard() {
    const bool show=scMenu_->menuAction()->isVisible() && scKeyboardAction_->isChecked();
    scWindow_->setVisible(show && !gamepadMode_);
    const bool panel=show && gamepadMode_ && !gamepadMenuVisible_;
    static_cast<QGridLayout*>(centralWidget()->layout())->setRowStretch(1,panel ? 2 : 0);
    scPanel_->setVisible(panel);
    updateInputEnabled();
}

void MainWindow::setGamepadMode(bool enabled) {
#ifdef Q_OS_ANDROID
    if (!enabled) return;
#endif
    if (gamepadMode_ == enabled) return;
    gamepadMode_ = enabled;
    picoWindows_->setGamepadMode(enabled,view_);
    updateScKeyboard();
    if(scriptPanels_)scriptPanels_->setGamepadMode(enabled);
    if(enabled&&luaScriptsDialog_)luaScriptsDialog_->hide();
    settings_.setValue(QStringLiteral("ui/startInGamepadMode"),enabled);
    const QSignalBlocker blocker(gamepadModeAction_);
    gamepadModeAction_->setChecked(enabled);
    menuBar()->setVisible(!enabled && !isFullScreen());
    showGamepadMenu(enabled);
}
void MainWindow::restoreInputFocus() {
    // Shared desktop actions also run inside the couch UI. Do not focus the
    // covered native video window when returning from a form or file picker.
    if (gamepadMenuVisible_) gamepadMenu_->restoreFocus();
    else view_->setFocus();
}

void MainWindow::showGamepadMenu(bool visible) {
    visible = visible && gamepadMode_;
    if (gamepadMenuVisible_ == visible) return;
#ifdef Q_OS_ANDROID
    if (visible && androidPad_->editing()) { androidPad_->finishEditing(); return; }
#endif
    gamepadMenuVisible_ = visible;
    if(scKeyboardAction_->isChecked())updateScKeyboard();
#ifdef Q_OS_ANDROID
    androidPad_->setPlaying(!visible && session_.hasGame());
#endif
    picoWindows_->setWorkspaceSuspended(visible);
    input_->setMenuNavigation(visible || scPanel_->isVisible(), isActiveWindow() || input_->backgroundGamepadEnabled());
    releaseInput(true);
    if (visible) {
        audio_->setMenuSoundsEnabled(gamepadMenu_->soundsEnabled());
        view_->releaseMouseCapture();
        refreshGamepadMenu();
        gamepadMenu_->setEnabled(!loading_ && !moviePending_ && (!videoExporting_ || gamepadExportPage_));
        gamepadMenu_->resetSelection();
        const QRectF game = view_->gameRect();
        gamepadMenu_->setBackground(view_->captureGameImage(), game.height()>0?game.width()/game.height():4.0/3.0,
            view_->aspectMode()==GameView::AspectMode::Stretch);
        gamepadMenu_->setDeviceHints({}, {}, {});
        gamepadMenu_->show(); gamepadMenu_->raise(); gamepadMenu_->setFocus();
        if(gamepadExportPage_)gamepadMenu_->openPage(gamepadExportPage_);
        else if(!session_.hasGame())gamepadMenu_->showLibrary();
    } else { gamepadMenu_->hide(); gamepadMenu_->clearBackground(); restoreInputFocus(); }
    // Only the existing background-pause reason belongs to this menu.
    // Manual/debugger pauses remain intact, and online sessions continue.
    bool pause=visible || menuPauseActive_ || QApplication::activeModalWidget() || QApplication::activePopupWidget();
#ifdef Q_OS_ANDROID
    pause |= androidPad_->editing() || QApplication::applicationState()!=Qt::ApplicationActive;
#endif
    session_.setBackgroundPaused(!videoExporting_ && !netplay_->active() && pause);
}

void MainWindow::buildMenus() {
#ifdef Q_OS_WIN
    menuBar()->setNativeMenuBar(false);
#endif
    auto shortcut = [this](QAction* action) {
        action->setShortcutContext(Qt::WindowShortcut);
        addAction(action);
    };
    QMenu* fileMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Файл")));
    openGameAction_ = fileMenu->addAction(Localization::text(QStringLiteral("Открыть игру…")));
    openGameAction_->setShortcut(QKeySequence::Open);
    shortcut(openGameAction_);
    connect(openGameAction_, &QAction::triggered, this, &MainWindow::openGameDialog);
    closeGameAction_ = fileMenu->addAction(Localization::text(QStringLiteral("Закрыть игру")));
    closeGameAction_->setEnabled(false);
    connect(closeGameAction_, &QAction::triggered, this, [this] {
        if (!session_.hasGame() || loading_ || videoExporting_) return;
        if(tasDialog_ && !tasDialog_->confirmDiscard())return;
        releaseInput();
        loading_ = true; // Block new opens until the worker has flushed and unloaded.
        updateMovieActions();
        updateInputEnabled();
        session_.closeGame();
    });
    recentMenu_ = fileMenu->addMenu(Localization::text(QStringLiteral("Недавние игры")));
    updateRecentMenu();
    movieMenu_ = fileMenu->addMenu(Localization::text(QStringLiteral("Ввод")));
    movieMenu_->setObjectName(QStringLiteral("movieMenu"));
    movieRecordAction_ = movieMenu_->addAction(Localization::text(QStringLiteral("Начать запись…")));
    movieRecordAction_->setObjectName(QStringLiteral("movieRecord"));
    connect(movieRecordAction_, &QAction::triggered, this, [this] {
        const QString path = chooseMovieSavePath(false);
        if (path.isEmpty()) return;
        moviePending_ = true;
        moviePendingMode_ = 1;
        updateMovieActions();
        showGamepadMenu(false);session_.startMovieRecording(path);
    });
    movieResumeAction_ = movieMenu_->addAction(Localization::text(QStringLiteral("Продолжить запись…")));
    movieResumeAction_->setObjectName(QStringLiteral("movieResume"));
    connect(movieResumeAction_, &QAction::triggered, this, [this] {
        chooseInputFile(movieResumeAction_,Localization::text(QStringLiteral("Продолжить запись ввода")),
            DataFolders::path(dataPath_,QStringLiteral("movies")),
            Localization::text(QStringLiteral("Записи ввода (*.krm);;Все файлы (*)")),{"krm"},[this](const QString& path){
                showGamepadMenu(false);moviePending_=true;moviePendingMode_=1;updateMovieActions();
                session_.resumeMovieRecording(path);return true;
            });
    });
    moviePlayAction_ = movieMenu_->addAction(Localization::text(QStringLiteral("Воспроизвести…")));
    moviePlayAction_->setObjectName(QStringLiteral("moviePlay"));
    connect(moviePlayAction_, &QAction::triggered, this, [this] {
        chooseInputFile(moviePlayAction_,Localization::text(QStringLiteral("Воспроизвести запись ввода")),
            DataFolders::path(dataPath_,QStringLiteral("movies")),
            Localization::text(QStringLiteral("Записи ввода (*.krm);;Все файлы (*)")),{"krm"},[this](const QString& path){
                showGamepadMenu(false);moviePending_=true;moviePendingMode_=2;updateMovieActions();
                session_.playMovie(path);return true;
            });
    });
    movieMenu_->addSeparator();
    movieTakeoverAction_ = movieMenu_->addAction(Localization::text(QStringLiteral("Перехватить управление")));
    movieTakeoverAction_->setObjectName(QStringLiteral("movieTakeover"));
    connect(movieTakeoverAction_, &QAction::triggered, this, [this] {
        releaseInput();
        moviePending_ = true;
        moviePendingMode_ = 0;
        updateMovieActions();
        session_.takeOverMovie();
        restoreInputFocus();
    });
    movieRerecordAction_ = movieMenu_->addAction(Localization::text(QStringLiteral("Записывать с этого места…")));
    movieRerecordAction_->setObjectName(QStringLiteral("movieRerecord"));
    connect(movieRerecordAction_, &QAction::triggered, this, [this] {
        const QString path = chooseMovieSavePath(true);
        if (path.isEmpty()) return;
        moviePending_ = true;
        moviePendingMode_ = 1;
        updateMovieActions();
        showGamepadMenu(false);session_.rerecordMovie(path);
    });
    movieStopAction_ = movieMenu_->addAction(Localization::text(QStringLiteral("Остановить")));
    movieStopAction_->setObjectName(QStringLiteral("movieStop"));
    connect(movieStopAction_, &QAction::triggered, this, [this] {
        releaseInput();
        moviePending_ = true;
        moviePendingMode_ = 0;
        updateMovieActions();
        session_.stopMovie();
        restoreInputFocus();
    });
    movieMenu_->addSeparator();
    tasAction_=movieMenu_->addAction(Localization::text(QStringLiteral("Редактор ввода (TAS)…")));
    tasAction_->setObjectName(QStringLiteral("tasEditor"));
    connect(tasAction_,&QAction::triggered,this,[this] {
        if(!tasDialog_) {
            tasDialog_=new TasEditorDialog(this);
            tasDialog_->setDefaultDirectory(DataFolders::path(dataPath_,QStringLiteral("movies")));
            connect(tasDialog_,&TasEditorDialog::command,this,[this](const TasCommand& command){
                if(!session_.tasCommand(command))view_->showOsd(Localization::text(QStringLiteral("Очередь команд TAS заполнена.")),1500,QStringLiteral("tas"));
                else if(command.kind==TasCommand::Record && command.value){activateWindow();restoreInputFocus();updateInputEnabled();}
            });
        }
        tasDialog_->show();tasDialog_->raise();tasDialog_->activateWindow();
    });
    videoMenu_ = fileMenu->addMenu(Localization::text(QStringLiteral("Видео")));
    videoMenu_->setObjectName(QStringLiteral("videoMenu"));
    videoStartAction_ = videoMenu_->addAction(Localization::text(QStringLiteral("Начать запись…")));
    videoStartAction_->setObjectName(QStringLiteral("videoRecord"));
    connect(videoStartAction_, &QAction::triggered, this, &MainWindow::startVideoCapture);
    videoExportAction_ = videoMenu_->addAction(Localization::text(QStringLiteral("Экспортировать запись ввода…")));
    videoExportAction_->setObjectName(QStringLiteral("videoExport"));
    videoExportAction_->setToolTip(Localization::text(QStringLiteral("Откройте игру, для которой сохранена запись ввода.")));
    connect(videoExportAction_, &QAction::triggered, this, &MainWindow::exportInputVideo);
    videoMenu_->addSeparator();
    videoStopAction_ = videoMenu_->addAction(Localization::text(QStringLiteral("Остановить запись")));
    videoStopAction_->setObjectName(QStringLiteral("videoStop"));
    connect(videoStopAction_, &QAction::triggered, this, &MainWindow::stopVideoCapture);
    updateMovieActions();
    discDriveMenu_ = fileMenu->addMenu(QStringLiteral("Sega CD"));
    discDriveMenu_->setObjectName(QStringLiteral("discDriveMenu"));
    changeDiscAction_ = discDriveMenu_->addAction(Localization::text(QStringLiteral("Сменить диск…")));
    changeDiscAction_->setObjectName(QStringLiteral("changeDisc"));
    connect(changeDiscAction_, &QAction::triggered, this, [this] {
        const QString initial = discIndex_ >= 0 && discIndex_ < discPaths_.size()
            ? QFileInfo(discPaths_[discIndex_]).absolutePath()
            : settings_.value(QStringLiteral("files/lastDirectory"), QDir::homePath()).toString();
        chooseInputFile(changeDiscAction_,Localization::text(QStringLiteral("Сменить диск")),initial,
            Localization::text(QStringLiteral("Диски Sega CD (*.cue *.iso *.chd);;Все файлы (*)")),{"cue","iso","chd"},
            [this](const QString& path){showGamepadMenu(false);session_.changeDisc(path);return true;});
    });
    ejectDiscAction_ = discDriveMenu_->addAction(Localization::text(QStringLiteral("Извлечь диск")));
    ejectDiscAction_->setObjectName(QStringLiteral("ejectDisc"));
    ejectDiscAction_->setCheckable(true);
    connect(ejectDiscAction_, &QAction::triggered, this, [this](bool ejected) {
        releaseInput();
        session_.setDiscEjected(ejected);
        ejectDiscAction_->setChecked(discEjected_);
        restoreInputFocus();
    });
    discMenu_ = discDriveMenu_->addMenu(Localization::text(QStringLiteral("Диски плейлиста")));
    discMenu_->setObjectName(QStringLiteral("discSelectionMenu"));
    discGroup_ = new QActionGroup(this);
    discGroup_->setExclusive(true);
    updateDiscMenu();
    fileMenu->addSeparator();
    screenshotAction_ = fileMenu->addAction(Localization::text(QStringLiteral("Сохранить скриншот")));
    screenshotAction_->setObjectName(QStringLiteral("saveScreenshot"));
    screenshotAction_->setAutoRepeat(false);
    screenshotAction_->setEnabled(false);
    screenshotAction_->setToolTip(Localization::text(QStringLiteral("Чистое изображение игры без OSD")));
    connect(screenshotAction_, &QAction::triggered, this, &MainWindow::saveScreenshot);
    fileMenu->addSeparator();
    auto* luaAction = fileMenu->addAction(Localization::text(QStringLiteral("Скрипты…")));
    luaAction->setObjectName(QStringLiteral("luaScriptsAction"));
    connect(luaAction, &QAction::triggered, this, &MainWindow::showLuaScripts);
    fileMenu->addSeparator();
    QAction* quitAction = fileMenu->addAction(Localization::text(QStringLiteral("Выход")));
    quitAction->setShortcut(QKeySequence::Quit);
    shortcut(quitAction);
    connect(quitAction, &QAction::triggered, this, &QWidget::close);

    QMenu* emulationMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Эмуляция")));
    resetAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Сброс")));
    resetAction_->setAutoRepeat(false);
    resetAction_->setEnabled(false);
    connect(resetAction_, &QAction::triggered, this, [this] {
        releaseInput();
        session_.resetGame();
    });
    hardResetAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Перезапуск питания")));
    hardResetAction_->setAutoRepeat(false);
    hardResetAction_->setEnabled(false);
    connect(hardResetAction_, &QAction::triggered, this, [this] {
        releaseInput(); session_.hardResetGame();
    });
    emulationMenu->addSeparator();
    pauseAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Пауза")));
    pauseAction_->setCheckable(true);
    pauseAction_->setAutoRepeat(false);
    pauseAction_->setEnabled(false);
    connect(pauseAction_, &QAction::toggled, this, [this](bool paused) {
        session_.setPaused(paused);
    });
    frameAdvanceAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Следующий кадр")));
    frameAdvanceAction_->setAutoRepeat(false);
    frameAdvanceAction_->setEnabled(false);
    connect(frameAdvanceAction_, &QAction::triggered, this, [this] { session_.advanceFrame(); });
    frameBackAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Предыдущий кадр")));
    frameBackAction_->setAutoRepeat(false);
    frameBackAction_->setEnabled(false);
    connect(frameBackAction_, &QAction::triggered, this, [this] { session_.backFrame(); });
    QAction* achievementsAction = emulationMenu->addAction(Localization::text(QStringLiteral("Достижения…")));
    achievementsAction->setObjectName(QStringLiteral("achievementsAction"));
    connect(achievementsAction, &QAction::triggered, this, &MainWindow::showAchievements);
    regionMenu_ = emulationMenu->addMenu(Localization::text(QStringLiteral("Регион")));
    regionMenu_->setObjectName(QStringLiteral("regionMenu"));
    auto* regionGroup = new QActionGroup(this);
    const QStringList regions{Localization::text(QStringLiteral("Авто")), Localization::text(QStringLiteral("Япония (NTSC-J)")),
        Localization::text(QStringLiteral("США (NTSC-U)")), Localization::text(QStringLiteral("Европа (PAL)"))};
    for (int region = 0; region < regions.size(); ++region) {
        QAction* action = regionMenu_->addAction(regions[region]);
        action->setObjectName(QStringLiteral("region%1").arg(region));
        action->setCheckable(true); action->setChecked(region == region_);
        regionGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, region] {
            releaseInput(); region_ = region;
            settings_.setValue(QStringLiteral("emulation/region"), region);
            session_.setRegion(region);
        });
    }
    gameSpeedMenu_ = emulationMenu->addMenu(Localization::text(QStringLiteral("Скорость игры")));
    gameSpeedMenu_->setObjectName(QStringLiteral("gameSpeedMenu"));
    slowDownAction_ = gameSpeedMenu_->addAction(Localization::text(QStringLiteral("Замедлить на 5%")));
    slowDownAction_->setObjectName(QStringLiteral("slowDownAction"));
    slowDownAction_->setAutoRepeat(false);
    connect(slowDownAction_, &QAction::triggered, this, [this] {
        setGameSpeedPercent(effectiveGameSpeedPercent() - 5);
    });
    speedUpAction_ = gameSpeedMenu_->addAction(Localization::text(QStringLiteral("Ускорить на 5%")));
    speedUpAction_->setObjectName(QStringLiteral("speedUpAction"));
    speedUpAction_->setAutoRepeat(false);
    connect(speedUpAction_, &QAction::triggered, this, [this] {
        setGameSpeedPercent(effectiveGameSpeedPercent() + 5);
    });
    gameSpeedMenu_->addSeparator();
    normalSpeedAction_ = gameSpeedMenu_->addAction(Localization::text(QStringLiteral("Вернуть 100%")));
    normalSpeedAction_->setObjectName(QStringLiteral("normalSpeedAction"));
    connect(normalSpeedAction_, &QAction::triggered, this, [this] { setGameSpeedPercent(100); });
    updateGameSpeedActions();
    fastForwardAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Ускорение")));
    fastForwardAction_->setObjectName(QStringLiteral("fastForwardAction"));
    fastForwardAction_->setCheckable(true);
    fastForwardAction_->setAutoRepeat(false);
    fastForwardAction_->setEnabled(false);
    connect(fastForwardAction_, &QAction::toggled, this, [this](bool enabled) {
        if (enabled) cancelOppositeSpeedMode(FastForwardCommand);
        updateFastForward();
    });
    rewindAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Перемотка назад")));
    rewindAction_->setObjectName(QStringLiteral("rewindAction"));
    rewindAction_->setAutoRepeat(false);
    rewindAction_->setCheckable(true); rewindAction_->setEnabled(false);
    connect(rewindAction_, &QAction::toggled, this, [this](bool enabled) {
        if (enabled) cancelOppositeSpeedMode(RewindCommand);
        updateRewind();
    });
    QAction* focusPause = emulationMenu->addAction(Localization::text(QStringLiteral("Пауза при потере фокуса")));
    focusPause->setCheckable(true); focusPause->setChecked(pauseOnFocusLoss_);
    connect(focusPause, &QAction::toggled, this, [this](bool enabled) {
        pauseOnFocusLoss_ = enabled;
        settings_.setValue(QStringLiteral("emulation/pauseOnFocusLoss"), enabled);
        updateInputEnabled();
    });
    emulationMenu->addSeparator();
    saveAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Быстрое сохранение")));
    saveAction_->setAutoRepeat(false);
    saveAction_->setEnabled(false);
    connect(saveAction_, &QAction::triggered, this, [this] {
        session_.saveState(stateSlot_);
    });
    loadAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Быстрая загрузка")));
    loadAction_->setAutoRepeat(false);
    loadAction_->setEnabled(false);
    connect(loadAction_, &QAction::triggered, this, [this] {
        releaseInput();
        session_.loadState(stateSlot_);
    });
    saveFileAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Сохранить в файл…")));
    saveFileAction_->setObjectName(QStringLiteral("saveStateFileAction"));
    saveFileAction_->setAutoRepeat(false);
    saveFileAction_->setEnabled(false);
    connect(saveFileAction_, &QAction::triggered, this, [this] {
        if (!session_.hasGame() || loading_ || moviePending_ || session_.networkClient()) return;
        releaseInput();
        QString stem = currentGameName_.left(80);
        for (qsizetype i = 0; i < stem.size(); ++i)
            if (stem.at(i).unicode() < 32 || QStringLiteral("\\/:*?\"<>|").contains(stem.at(i)))
                stem[i] = QLatin1Char('_');
        if (stem.trimmed().isEmpty()) stem = QStringLiteral("game");
        const QString directory = DataFolders::path(dataPath_, QStringLiteral("states"));
        QString path = GamepadDialogs::getSaveFileName(this,
            Localization::text(QStringLiteral("Сохранить в файл")),
            QDir(directory).filePath(stem + QStringLiteral(".krs")),
            Localization::text(QStringLiteral("Сохранения Kega Refusion (*.krs);;Все файлы (*)")));
        restoreInputFocus();
        if (path.isEmpty()) return;
        if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".krs");
        showGamepadMenu(false);session_.saveStateToFile(QFileInfo(path).absoluteFilePath());
    });
    loadFileAction_ = emulationMenu->addAction(Localization::text(QStringLiteral("Загрузить из файла…")));
    loadFileAction_->setObjectName(QStringLiteral("loadStateFileAction"));
    loadFileAction_->setAutoRepeat(false);
    loadFileAction_->setEnabled(false);
    connect(loadFileAction_, &QAction::triggered, this, [this] {
        if (!session_.hasGame() || loading_ || moviePending_ || achievementsHardcore_ || session_.networkClient()) return;
        chooseInputFile(loadFileAction_,Localization::text(QStringLiteral("Загрузить из файла")),
            DataFolders::path(dataPath_,QStringLiteral("states")),
            Localization::text(QStringLiteral("Сохранения Kega Refusion (*.krs);;Все файлы (*)")),{"krs"},
            [this](const QString& path){showGamepadMenu(false);session_.loadStateFromFile(QFileInfo(path).absoluteFilePath());return true;});
    });
    QMenu* slotMenu = emulationMenu->addMenu(Localization::text(QStringLiteral("Слот сохранения")));
    QActionGroup* slotGroup = new QActionGroup(this);
    slotGroup->setExclusive(true);
    for (int slot = 0; slot < 10; ++slot) {
        QAction* action = slotMenu->addAction(QString::number(slot));
        action->setCheckable(true);
        action->setChecked(slot == stateSlot_);
        slotGroup->addAction(action);
        slotActions_.append(action);
        connect(action, &QAction::triggered, this, [this, slot] { setSlot(slot); });
    }
    connect(&session_, &EmulationSession::gameLoaded, this, [this](const QString&, double) {
        pauseAction_->setEnabled(true);
        resetAction_->setEnabled(true);
        hardResetAction_->setEnabled(true);
        fastForwardAction_->setEnabled(true);
        rewindAction_->setEnabled(rewindEnabled_);
        saveAction_->setEnabled(true);
        loadAction_->setEnabled(true);
        updateMovieActions();
    });

    QMenu* viewMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Вид")));
    gamepadModeAction_ = viewMenu->addAction(Localization::text(QStringLiteral("Интерфейс для геймпада")));
    gamepadModeAction_->setObjectName(QStringLiteral("gamepadModeAction"));
    gamepadModeAction_->setCheckable(true);
    connect(gamepadModeAction_, &QAction::toggled, this, &MainWindow::setGamepadMode);
    viewMenu->addSeparator();
    QMenu* aspectMenu = viewMenu->addMenu(Localization::text(QStringLiteral("Соотношение сторон")));
    aspectMenu->setObjectName(QStringLiteral("aspectMenu"));
    QActionGroup* aspectGroup = new QActionGroup(this);
    aspectGroup->setExclusive(true);
    using AspectMode = GameView::AspectMode;
    struct AspectChoice { QString label; AspectMode mode; };
    const AspectChoice choices[] = {
        {Localization::text(QStringLiteral("Как на консоли")), AspectMode::Console},
        {QStringLiteral("4:3"), AspectMode::FourThree},
        {Localization::text(QStringLiteral("Квадратные пиксели")), AspectMode::SquarePixels},
        {Localization::text(QStringLiteral("Растянуть")), AspectMode::Stretch},
    };
    const int aspect = settings_.value(QStringLiteral("view/aspect"), 0).toInt();
    for (const auto& choice : choices) {
        QAction* action = aspectMenu->addAction(choice.label);
        action->setCheckable(true);
        aspectGroup->addAction(action);
        if (int(choice.mode) == aspect) {
            action->setChecked(true);
            view_->setAspectMode(choice.mode);
        }
        connect(action, &QAction::triggered, this, [this, mode = choice.mode] {
            view_->setAspectMode(mode);
            settings_.setValue(QStringLiteral("view/aspect"), int(mode));
        });
    }
    if (!aspectGroup->checkedAction()) aspectGroup->actions().first()->setChecked(true);
    QAction* integerAction = viewMenu->addAction(Localization::text(QStringLiteral("Целочисленный масштаб")));
    integerAction->setObjectName(QStringLiteral("integerScaleAction"));
    integerAction->setCheckable(true);
    integerAction->setChecked(settings_.value(QStringLiteral("view/integer"), false).toBool());
    connect(integerAction, &QAction::toggled, this, [this](bool enabled) {
        view_->setIntegerScaling(enabled);
        settings_.setValue(QStringLiteral("view/integer"), enabled);
    });
    QMenu* shaderMenu = viewMenu->addMenu(Localization::text(QStringLiteral("Шейдер")));
    shaderMenu->setObjectName(QStringLiteral("shaderMenu"));
    auto* shaderGroup = new QActionGroup(this);
    shaderOffAction_ = shaderMenu->addAction(Localization::text(QStringLiteral("Выключен")));
    shaderOffAction_->setObjectName(QStringLiteral("shaderOff"));
    shaderOffAction_->setCheckable(true);
    shaderGroup->addAction(shaderOffAction_);
    const std::array<int, 3> blarggFilters{2, 3, 4};
    const std::array<QString, 3> blarggLabels{
        Localization::text(QStringLiteral("Композитный (Blargg)")),
        Localization::text(QStringLiteral("S-Video (Blargg)")),
        Localization::text(QStringLiteral("RGB (Blargg)"))
    };
    for (unsigned index = 0; index < blarggFilters.size(); ++index) {
        const int filter = blarggFilters[index];
        QAction* action = shaderMenu->addAction(blarggLabels[index]);
        action->setObjectName(QStringLiteral("blargg%1").arg(filter));
        action->setCheckable(true);
        shaderGroup->addAction(action);
        blarggActions_[filter] = action;
        connect(action, &QAction::triggered, this, [this, filter] {
            applyShaderPreset({}, filter);
        });
    }
    gameGearLcdAction_ = shaderMenu->addAction(Localization::text(QStringLiteral("LCD-шлейф")));
    gameGearLcdAction_->setObjectName(QStringLiteral("gameGearLcd"));
    gameGearLcdAction_->setCheckable(true);
    gameGearLcdAction_->setVisible(false);
    connect(gameGearLcdAction_, &QAction::triggered, this, [this](bool enabled) {
        setGameGearLcdEnabled(enabled);
        updateShaderActions();
    });
    shaderMenu->addSeparator();
    shaderDitherAction_ = shaderMenu->addAction(Localization::text(QStringLiteral("Сглаживание дизеринга")));
    shaderDitherAction_->setObjectName(QStringLiteral("shaderDither"));
    shaderMmpxAction_ = shaderMenu->addAction(QStringLiteral("MMPX Advanced"));
    shaderMmpxAction_->setObjectName(QStringLiteral("shaderMmpx"));
    shaderCustomAction_ = shaderMenu->addAction(Localization::text(QStringLiteral("Пользовательский")));
    shaderCustomAction_->setObjectName(QStringLiteral("shaderCustom"));
    for (QAction* action : {shaderDitherAction_, shaderMmpxAction_, shaderCustomAction_}) {
        action->setCheckable(true); shaderGroup->addAction(action);
    }
    shaderCustomAction_->setEnabled(false);
    connect(shaderOffAction_, &QAction::triggered, this, [this] {
        if (applyShaderPreset({}) && gameGearLcdAction_->isVisible()) {
            setGameGearLcdEnabled(false);
            updateShaderActions();
        }
    });
    connect(shaderDitherAction_, &QAction::triggered, this, [this] { applyShaderPreset(QStringLiteral(":/shaders/refusion-dither.glslp")); });
    connect(shaderMmpxAction_, &QAction::triggered, this, [this] { applyShaderPreset(QStringLiteral(":/shaders/mmpx-advanced.glslp")); });
    shaderMenu->addSeparator();
    QAction* shaderLoad = shaderMenu->addAction(Localization::text(QStringLiteral("Загрузить GLSL-пресет…")));
    shaderLoad->setObjectName(QStringLiteral("shaderLoad"));
    connect(shaderLoad, &QAction::triggered, this, [this,shaderLoad] {
        chooseInputFile(shaderLoad,Localization::text(QStringLiteral("Загрузить GLSL-пресет")),
            DataFolders::path(dataPath_,QStringLiteral("shaders")),
            Localization::text(QStringLiteral("GLSL-пресеты (*.glslp);;GLSL-шейдеры (*.glsl)")),{"glslp","glsl"},
            [this](const QString& path){return applyShaderPreset(path);});
    });
    shaderParametersAction_ = shaderMenu->addAction(Localization::text(QStringLiteral("Параметры…")));
    shaderParametersAction_->setObjectName(QStringLiteral("shaderParameters"));
    connect(shaderParametersAction_, &QAction::triggered, this, &MainWindow::editShaderParameters);
    updateShaderActions();
    viewMenu->addSeparator();
    runTimerMode_ = qBound(0, settings_.value(QStringLiteral("view/runTimerMode"), 0).toInt(), 2);
    osdAction_ = viewMenu->addAction(Localization::text(QStringLiteral("Экранные сообщения (OSD)")));
    osdAction_->setObjectName(QStringLiteral("osdAction"));
    osdAction_->setCheckable(true);
    osdAction_->setChecked(settings_.value(QStringLiteral("view/osd"), true).toBool());
    connect(osdAction_, &QAction::toggled, this, [this](bool enabled) {
        settings_.setValue(QStringLiteral("view/osd"), enabled);
        view_->setOsdEnabled(enabled);
        session_.setRunTimerEnabled(enabled && runTimerMode_ != 0);
    });
    fpsAction_ = viewMenu->addAction(Localization::text(QStringLiteral("FPS эмуляции")));
    fpsAction_->setObjectName(QStringLiteral("emulationFpsAction"));
    fpsAction_->setCheckable(true);
    fpsAction_->setChecked(settings_.value(QStringLiteral("view/emulationFps"), false).toBool());
    auto bindOverlay = [this](QAction* action, const QString& key, auto apply) {
        const auto refresh = [this, action, apply] {
            apply(osdAction_->isChecked() && action->isChecked());
        };
        connect(action, &QAction::toggled, this, [this, key, refresh](bool enabled) {
            settings_.setValue(key, enabled);
            refresh();
        });
        connect(osdAction_, &QAction::toggled, this, refresh);
        refresh();
    };
    bindOverlay(fpsAction_, QStringLiteral("view/emulationFps"), [this](bool enabled) {
        session_.setEmulationFpsEnabled(enabled);
        view_->setEmulationFpsEnabled(enabled);
    });
    QAction* inputDisplayAction = viewMenu->addAction(
        Localization::text(QStringLiteral("Показывать нажатия на геймпадах")));
    inputDisplayAction->setObjectName(QStringLiteral("inputDisplayAction"));
    inputDisplayAction->setCheckable(true);
    inputDisplayAction->setChecked(settings_.value(QStringLiteral("view/inputDisplay"), false).toBool());
    bindOverlay(inputDisplayAction, QStringLiteral("view/inputDisplay"), [this](bool enabled) {
        session_.setInputDisplayEnabled(enabled);
        view_->setInputDisplayEnabled(enabled);
        if (enabled) view_->setInputDisplay(session_.inputDisplay());
    });
    QMenu* runTimerMenu = viewMenu->addMenu(Localization::text(QStringLiteral("Время игры")));
    runTimerMenu->setObjectName(QStringLiteral("runTimerMenu"));
    auto* runTimerGroup = new QActionGroup(this);
    runTimerGroup->setExclusive(true);
    const QStringList runTimerLabels{
        Localization::text(QStringLiteral("Выключен")),
        Localization::text(QStringLiteral("Время")),
        Localization::text(QStringLiteral("Кадры"))};
    const QStringList runTimerActionNames{
        QStringLiteral("runTimerOffAction"), QStringLiteral("runTimerTimeAction"),
        QStringLiteral("runTimerFramesAction")};
    for (int mode = 0; mode < runTimerLabels.size(); ++mode) {
        QAction* action = runTimerMenu->addAction(runTimerLabels.at(mode));
        action->setObjectName(runTimerActionNames.at(mode));
        action->setCheckable(true);
        action->setChecked(mode == runTimerMode_);
        runTimerGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode] {
            runTimerMode_ = mode;
            settings_.setValue(QStringLiteral("view/runTimerMode"), mode);
            view_->setRunTimerMode(static_cast<GameView::RunTimerMode>(mode));
            session_.setRunTimerEnabled(osdAction_->isChecked() && mode != 0);
        });
    }
    view_->setRunTimerMode(static_cast<GameView::RunTimerMode>(runTimerMode_));
    session_.setRunTimerEnabled(osdAction_->isChecked() && runTimerMode_ != 0);
    scMenu_=viewMenu->addMenu(QStringLiteral("SC-3000"));
    scMenu_->setObjectName(QStringLiteral("scMenu"));
    scMenu_->menuAction()->setVisible(false);
    scKeyboardAction_=scMenu_->addAction(Localization::text(QStringLiteral("Показывать клавиатуру")));
    scKeyboardAction_->setObjectName(QStringLiteral("scKeyboardAction"));
    scKeyboardAction_->setCheckable(true);
    scCaptureAction_=scMenu_->addAction(Localization::text(QStringLiteral("Ввод с клавиатуры ПК")));
    scCaptureAction_->setObjectName(QStringLiteral("scCaptureAction"));
    scCaptureAction_->setCheckable(true);
    picoSeparator_=viewMenu->addSeparator();picoSeparator_->setVisible(false);
    picoMenu_=viewMenu->addMenu(QStringLiteral("Sega Pico"));picoMenu_->menuAction()->setVisible(false);
    picoMenu_->addAction(Localization::text(QStringLiteral("Книга")),this,[this]{if(gamepadMode_)showGamepadMenu(false);picoWindows_->toggleWindow(0);})->setObjectName("picoBookAction");
    picoMenu_->addAction(Localization::text(QStringLiteral("Планшет")),this,[this]{if(gamepadMode_)showGamepadMenu(false);picoWindows_->toggleWindow(1);})->setObjectName("picoTabletAction");
    picoMenu_->addAction(Localization::text(QStringLiteral("Устройства")),this,[this]{if(gamepadMode_)showGamepadMenu(false);picoWindows_->toggleWindow(2);})->setObjectName("picoDevicesAction");
    viewMenu->addSeparator();
    fullscreenAction_ = viewMenu->addAction(Localization::text(QStringLiteral("Полный экран")));
#ifdef Q_OS_ANDROID
    fullscreenAction_->setEnabled(false);
#endif
    fullscreenAction_->setAutoRepeat(false);
    fullscreenAction_->setCheckable(true);
    connect(fullscreenAction_, &QAction::toggled, this, &MainWindow::setFullscreenMode);

    QMenu* soundMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Звук")));
    muteAction_ = soundMenu->addAction(Localization::text(QStringLiteral("Без звука")));
    muteAction_->setCheckable(true);
    muteAction_->setAutoRepeat(false);
    muteAction_->setChecked(settings_.value(QStringLiteral("audio/muted"), false).toBool());
    audio_->setMuted(muteAction_->isChecked());
    view_->setMutedStatus(muteAction_->isChecked());
    connect(muteAction_, &QAction::toggled, this, [this](bool muted) {
#ifdef Q_OS_ANDROID
        audio_->setMuted(muted || !androidAudioFocus_);
#else
        audio_->setMuted(muted);
#endif
        view_->setMutedStatus(muted);
        settings_.setValue(QStringLiteral("audio/muted"), muted);
    });
    smsFmAction_ = soundMenu->addAction(Localization::text(QStringLiteral("FM-синтезатор (Master System)")));
    smsFmAction_->setObjectName(QStringLiteral("smsFmAction"));
    smsFmAction_->setCheckable(true);
    smsFmAction_->setChecked(smsFmEnabled_);
    smsFmAction_->setVisible(false);
    smsFmAction_->setToolTip(Localization::text(QStringLiteral(
        "Применяется при следующей загрузке игры или перезапуске питания.")));
    connect(smsFmAction_, &QAction::toggled, this, &MainWindow::setSmsFmEnabled);
    volume_ = qBound(0, settings_.value(QStringLiteral("audio/volume"), 80).toInt(), 100);
    savedVolume_ = volume_;
    audio_->setVolume(volume_);
    volumeSaveTimer_ = new QTimer(this);
    volumeSaveTimer_->setSingleShot(true);
    volumeSaveTimer_->setInterval(400);
    connect(volumeSaveTimer_, &QTimer::timeout, this, &MainWindow::flushVolumePreference);
    QWidget* volumePanel = new QWidget(soundMenu);
    QVBoxLayout* volumeLayout = new QVBoxLayout(volumePanel);
    volumeLayout->setContentsMargins(12, 6, 12, 8);
    volumeLayout->addWidget(new QLabel(Localization::text(QStringLiteral("Громкость")), volumePanel));
    auto* volumeSlider = new QSlider(Qt::Horizontal, volumePanel);
    volumeSlider->setObjectName(QStringLiteral("masterVolumeSlider"));
    volumeSlider->setRange(0, 100);
    volumeSlider->setMinimumWidth(160);
    volumeSlider->setValue(volume_);
    volumeLayout->addWidget(volumeSlider);
    QWidgetAction* volumeAction = new QWidgetAction(soundMenu);
    volumeAction->setDefaultWidget(volumePanel);
    soundMenu->addAction(volumeAction);
    connect(volumeSlider, &QSlider::valueChanged, this, &MainWindow::setVolume);
    connect(this, &MainWindow::volumeChanged, volumeSlider, &QSlider::setValue);
    QMenu* onlineMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Сетевая игра")));
    onlineMenu->setObjectName(QStringLiteral("onlineMenu"));
    QAction* createSessionAction = onlineMenu->addAction(Localization::text(QStringLiteral("Создать сеанс…")));
    createSessionAction->setObjectName(QStringLiteral("netplayCreateAction"));
    connect(createSessionAction, &QAction::triggered, this,[this]{
        if(session_.tasActive()){view_->showOsd(Localization::text(QStringLiteral("Сначала закройте текущий проект TAS.")),1800,QStringLiteral("tas"));return;}
        netplay_->createSession();
    });
    QAction* joinSessionAction = onlineMenu->addAction(Localization::text(QStringLiteral("Присоединиться…")));
    joinSessionAction->setObjectName(QStringLiteral("netplayJoinAction"));
    connect(joinSessionAction, &QAction::triggered, this,[this]{
        if(session_.tasActive()){view_->showOsd(Localization::text(QStringLiteral("Сначала закройте текущий проект TAS.")),1800,QStringLiteral("tas"));return;}
        netplay_->joinSession();
    });
    createSessionAction->setEnabled(!netplay_->active());
    joinSessionAction->setEnabled(!netplay_->active());
    connect(netplay_, &NetplayController::activeChanged, this,
            [createSessionAction, joinSessionAction](bool active) {
        createSessionAction->setEnabled(!active);
        joinSessionAction->setEnabled(!active);
    });
    QAction* showLobbyAction = onlineMenu->addAction(Localization::text(QStringLiteral("Лобби")));
    showLobbyAction->setObjectName(QStringLiteral("netplayLobbyAction"));
    connect(showLobbyAction, &QAction::triggered, netplay_, &NetplayController::showLobby);
    onlineMenu->addSeparator();
    netplayLeaveAction_ = onlineMenu->addAction(Localization::text(QStringLiteral("Выйти из сеанса")));
    netplayLeaveAction_->setObjectName(QStringLiteral("netplayLeaveAction"));
    netplayLeaveAction_->setEnabled(netplay_->active());
    connect(netplayLeaveAction_, &QAction::triggered, netplay_, &NetplayController::leaveSession);
    auto* cheatsMenu = menuBar()->addMenu(Localization::text(QStringLiteral("Читы")));
    cheatsMenu->setObjectName(QStringLiteral("cheatsMenu"));
    cheatsAction_ = cheatsMenu->addAction(Localization::text(QStringLiteral("Коды / Game Genie…")));
    cheatsAction_->setEnabled(false);
    connect(cheatsAction_, &QAction::triggered, this, &MainWindow::editCheats);
    cheatSearchAction_ = cheatsMenu->addAction(Localization::text(QStringLiteral("Поиск читов…")));
    cheatSearchAction_->setEnabled(false);
    connect(cheatSearchAction_, &QAction::triggered, this, &MainWindow::showCheatSearch);
    connect(cheatsAction_, &QAction::changed, this, [this] {
        const bool enabled=cheatsAction_->isEnabled();
        cheatSearchAction_->setEnabled(enabled);
        if (!enabled && cheatSearchDialog_) cheatSearchDialog_->close();
    });
    QMenu* settingsMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Настройки")));
    QAction* emulatorSettingsAction = settingsMenu->addAction(Localization::text(QStringLiteral("Настройки эмулятора…")));
    emulatorSettingsAction->setObjectName(QStringLiteral("emulatorSettingsAction"));
    connect(emulatorSettingsAction, &QAction::triggered, this, [this] { editSettings(); });
    QAction* controlsAction = settingsMenu->addAction(Localization::text(QStringLiteral("Управление…")));
    connect(controlsAction, &QAction::triggered, this, &MainWindow::editControls);
    debugMenu_ = menuBar()->addMenu(Localization::text(QStringLiteral("&Отладка")));
    debugMenu_->setObjectName(QStringLiteral("debugMenu"));
    debugMenu_->menuAction()->setVisible(false);
    cpuDebuggerAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Отладчик процессоров…")));
    cpuDebuggerAction_->setObjectName(QStringLiteral("cpuDebuggerAction"));
    cpuDebuggerAction_->setEnabled(false);
    connect(cpuDebuggerAction_, &QAction::triggered, this, &MainWindow::showCpuDebugger);
    traceAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Трассировка…")));
    traceAction_->setObjectName(QStringLiteral("traceAction"));
    traceAction_->setEnabled(false);
    connect(traceAction_, &QAction::triggered, this, &MainWindow::showTraceDialog);
    coverageAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Покрытие кода и данных…")));
    coverageAction_->setObjectName(QStringLiteral("coverageAction"));
    coverageAction_->setEnabled(false);
    connect(coverageAction_, &QAction::triggered, this, &MainWindow::showCoverageDialog);
    debugGraphicsAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Графика…")));
    debugGraphicsAction_->setObjectName(QStringLiteral("debugGraphicsAction"));
    connect(debugGraphicsAction_, &QAction::triggered, this, &MainWindow::showDebugGraphics);
    debugAudioAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Звуковые каналы…")));
    debugAudioAction_->setObjectName(QStringLiteral("debugAudioAction"));
    connect(debugAudioAction_, &QAction::triggered, this, &MainWindow::showDebugAudio);
    debugMemoryAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Память…")));
    debugMemoryAction_->setObjectName(QStringLiteral("debugMemoryAction"));
    connect(debugMemoryAction_, &QAction::triggered, this, &MainWindow::showDebugMemory);
    debugWatchAction_ = debugMenu_->addAction(Localization::text(QStringLiteral("Наблюдение памяти…")));
    cheatsMenu->addAction(debugWatchAction_);
    debugWatchAction_->setObjectName(QStringLiteral("debugWatchAction"));
    connect(debugWatchAction_, &QAction::triggered, this, &MainWindow::showDebugWatch);
    debugMenu_->addSeparator();
    auto* projectMenu = debugMenu_->addMenu(Localization::text(QStringLiteral("Проект отладки")));
    projectMenu->setObjectName(QStringLiteral("debugProjectMenu"));
    debugProjectStatus_ = projectMenu->addAction(QString());
    debugProjectStatus_->setEnabled(false);
    projectMenu->addSeparator();
    debugProjectOpenAction_ = projectMenu->addAction(Localization::text(QStringLiteral("Открыть проект…")));
    debugProjectSaveAction_ = projectMenu->addAction(Localization::text(QStringLiteral("Сохранить проект")));
    debugProjectSaveAsAction_ = projectMenu->addAction(Localization::text(QStringLiteral("Сохранить проект как…")));
    connect(debugProjectOpenAction_, &QAction::triggered, this, &MainWindow::openDebugProject);
    connect(debugProjectSaveAction_, &QAction::triggered, this, [this] { saveDebugProjectFile(false); });
    connect(debugProjectSaveAsAction_, &QAction::triggered, this, [this] { saveDebugProjectFile(true); });
    updateDebugProjectActions();
    exportBlockedMenus_ = {emulationMenu, onlineMenu, settingsMenu, debugMenu_};
    updateVideoActions();
    QMenu* helpMenu = menuBar()->addMenu(Localization::text(QStringLiteral("&Справка")));
    auto* updatesAction = helpMenu->addAction(Localization::text(QStringLiteral("Проверить обновления…")));
    updatesAction->setObjectName(QStringLiteral("checkUpdatesAction"));
    connect(updatesAction, &QAction::triggered, this, [this] { checkForUpdates(); });
    helpMenu->addSeparator();
    QAction* aboutAction = helpMenu->addAction(Localization::text(QStringLiteral("О программе")));
    aboutAction->setObjectName(QStringLiteral("aboutAction"));
    connect(aboutAction, &QAction::triggered, this, [this] {
        QMessageBox about(QMessageBox::Information, Localization::text(QStringLiteral("О Kega Refusion")),
            Localization::text(QStringLiteral("<b>Kega Refusion</b><br>Компактный эмулятор на базе Genesis Plus GX (Libretro)."
            "<br><br>Игры: MD, GEN, BIN, SMD, SMP, 32X, SMS, GG, SG, 68K.<br>Sega CD: CUE, ISO, CHD, M3U.<br>MegaLD: MMI.<br>AtGames Firecore: ATF, BIN.<br>Sega Pico: PCO, BIN, MD.<br>Sega SC-3000: SC.<br>"
            "Поддерживаются архивы ZIP и 7z.")) +
            QStringLiteral("<br><br>") + Localization::text(QStringLiteral("Версия: %1"))
                .arg(QApplication::applicationVersion().toHtmlEscaped()) +
            QStringLiteral("<br><a href='https://github.com/citrongames/Kega-Refusion'>GitHub</a>") +
            QStringLiteral("<br><br>") + Localization::text(QStringLiteral("Авторы:")) +
            QStringLiteral("<br>vova791 — ") + Localization::text(QStringLiteral("Салата Владимир")).toHtmlEscaped() +
            QStringLiteral("<br>Codex ChatGPT<br><br>") +
            Localization::text(QStringLiteral("Оригинальный код: GPLv3+ с исключением для ядра. Без гарантий.")) +
            QStringLiteral("<br><a href=\"https://github.com/citrongames/Kega-Refusion/blob/master/LICENSING.md\">") +
            Localization::text(QStringLiteral("Лицензии и условия распространения")) +
            QStringLiteral("</a>"), QMessageBox::Ok, this);
        about.setObjectName(QStringLiteral("aboutDialog"));
        about.setIconPixmap(windowIcon().pixmap(64,64));
        about.setTextFormat(Qt::RichText);
        about.setTextInteractionFlags(Qt::TextBrowserInteraction);
        about.setWindowFlags(Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint |
                             Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
        about.exec();
    });
}

void MainWindow::checkForUpdates(bool interactive) {
    if (!interactive && !settings_.value(QStringLiteral("updates/checkOnStartup"), true).toBool()) return;
    if (installingUpdate_ || restartingUpdate_) {
        if (interactive) showUpdateDialog();
        return;
    }
    if (checkingForUpdates_) {
        if (interactive) {
            updateCheckInteractive_ = true;
            showUpdateDialog();
        }
        return;
    }
    updateCheckInteractive_ = interactive;
    checkingForUpdates_ = true;
    availableUpdateVersion_.clear();
    availableUpdateNotes_.clear();
    updateError_.clear();
    if (interactive) showUpdateDialog();
    else refreshUpdateDialog();
    updateService_->check();
}

void MainWindow::showUpdateDialog(bool activate) {
    if (!updateDialog_) {
        updateDialog_ = new UpdateDialog(this);
        updateDialog_->setCheckOnStartup(settings_.value(QStringLiteral("updates/checkOnStartup"), true).toBool());
        connect(updateDialog_, &UpdateDialog::checkOnStartupChanged, this, [this](bool enabled) {
            if (settings_.value(QStringLiteral("updates/checkOnStartup"), true).toBool() != enabled)
                settings_.setValue(QStringLiteral("updates/checkOnStartup"), enabled);
        });
        connect(updateDialog_, &UpdateDialog::checkRequested, this, [this] { checkForUpdates(); });
        connect(updateDialog_, &UpdateDialog::installRequested, this, [this] {
            if (checkingForUpdates_ || installingUpdate_ || restartingUpdate_ || availableUpdateVersion_.isEmpty()) return;
            updateCheckInteractive_ = true;
            installingUpdate_ = true;
            updateError_.clear();
            updateBytesReceived_ = updateBytesTotal_ = 0;
            refreshUpdateDialog();
            updateService_->install();
        });
    }
    refreshUpdateDialog();
    updateDialog_->setAttribute(Qt::WA_ShowWithoutActivating, !activate);
    updateDialog_->show();
    if (activate) {
        updateDialog_->raise();
        updateDialog_->activateWindow();
    }
}

void MainWindow::refreshUpdateDialog() {
    if (!updateDialog_) return;
    if (checkingForUpdates_) {
        updateDialog_->setChecking();
        return;
    }
    if (!availableUpdateVersion_.isEmpty())
        updateDialog_->setRelease(availableUpdateVersion_, availableUpdateNotes_);
    else updateDialog_->setNoUpdate();
    if (restartingUpdate_) updateDialog_->setRestarting();
    else if (installingUpdate_) updateDialog_->setProgress(updateBytesReceived_, updateBytesTotal_);
    else if (!updateError_.isEmpty()) updateDialog_->setError(updateError_, !availableUpdateVersion_.isEmpty());
}

void MainWindow::applyDebugMasks() {
    debugVideoDisabled_ &= debugVideoAvailable_;
    debugAudioDisabled_ &= debugAudioAvailable_;
    if (achievementsHardcore_) debugVideoDisabled_ = 0;
    updateDebugDialogs();
    if (!loading_ && (debugVideoAvailable_ || debugAudioAvailable_))
        session_.setDebugMasks(debugVideoDisabled_, debugAudioDisabled_);
}

void MainWindow::updateDebugDialogs() {
    updateCpuDebugger();
    updateTraceDialog();
    updateCoverageDialog();
    updateDebugProjectActions();
    if (debugMemoryAction_)
        debugMemoryAction_->setEnabled(session_.hasGame() && !loading_ &&
                                       !videoExporting_ && !achievementsHardcore_);
    scheduleInspection();
    if (debugGraphicsAction_) {
        debugGraphicsAction_->setVisible(debugVideoAvailable_ != 0);
        debugGraphicsAction_->setEnabled(!loading_ && !videoExporting_ && !achievementsHardcore_);
    }
    if (debugAudioAction_) {
        debugAudioAction_->setVisible(debugAudioAvailable_ != 0);
        debugAudioAction_->setEnabled(!loading_ && !videoExporting_);
    }
    if (debugGraphicsDialog_)
        debugGraphicsDialog_->setControls(debugVideoAvailable_, debugVideoDisabled_,
                                          achievementsHardcore_, !loading_ && !videoExporting_, debugBackdropColor_, debugFirecore_);
    if (debugAudioDialog_)
        debugAudioDialog_->setControls(debugAudioAvailable_, debugAudioDisabled_,
                                       !loading_ && !videoExporting_, debugAudioGains_);
}

void MainWindow::showDebugGraphics() {
    if (!debugGraphicsDialog_) {
        debugGraphicsDialog_ = new DebugGraphicsDialog(this);
        connect(debugGraphicsDialog_, &DebugGraphicsDialog::inspectionChanged,
                this, &MainWindow::scheduleInspection);
        connect(debugGraphicsDialog_, &DebugGraphicsDialog::memoryRequested,
                this, [this](quint32 domain, quint32 offset) {
            showDebugMemory();
            debugMemoryDialog_->navigateTo(domain,offset);
        });
        connect(debugGraphicsDialog_, &DebugGraphicsDialog::maskChanged, this,
                [this](quint32 disabled) {
            if (loading_) return;
            debugVideoDisabled_ = disabled;
            applyDebugMasks();
        });
        connect(debugGraphicsDialog_, &DebugGraphicsDialog::backdropChanged, this,
                [this](quint32 rgb) {
            if (loading_) return;
            debugBackdropColor_ = QColor::fromRgb(rgb);
            session_.setDebugBackdrop(rgb);
            updateDebugDialogs();
        });
    }
    updateDebugDialogs();
    debugGraphicsDialog_->show();
    debugGraphicsDialog_->raise();
    debugGraphicsDialog_->activateWindow();
}

void MainWindow::showDebugAudio() {
    if (!debugAudioDialog_) {
        debugAudioDialog_ = new DebugAudioDialog(this);
        connect(debugAudioDialog_, &DebugAudioDialog::inspectionChanged,
                this, &MainWindow::scheduleInspection);
        connect(debugAudioDialog_, &DebugAudioDialog::maskChanged, this,
                [this](quint64 disabled) {
            if (loading_) return;
            debugAudioDisabled_ = disabled;
            applyDebugMasks();
        });
        connect(debugAudioDialog_, &DebugAudioDialog::gainChanged, this,
                [this](unsigned channel, unsigned percent) {
            if (loading_ || channel >= debugAudioGains_.size() ||
                !(debugAudioAvailable_ & (quint64(1) << channel))) return;
            debugAudioGains_[channel] = percent;
            session_.setDebugAudioGain(channel, percent);
        });
    }
    updateDebugDialogs();
    debugAudioDialog_->show();
    debugAudioDialog_->raise();
    debugAudioDialog_->activateWindow();
}

void MainWindow::showDebugMemory() {
    if (!debugMemoryDialog_) {
        debugMemoryDialog_ = new DebugMemoryDialog(this);
        connect(debugMemoryDialog_, &DebugMemoryDialog::watchRequested, this, [this](const DebugWatchEntry& entry) {
            ensureDebugWatch();
            debugWatchDialog_->addWatch(entry);
            showDebugWatch();
        });
        connect(debugMemoryDialog_, &DebugMemoryDialog::inspectionChanged,
                this, &MainWindow::scheduleInspection);
        connect(debugMemoryDialog_, &DebugMemoryDialog::inspectionInstanceChanged, this, [this] {
            if (debugGraphicsDialog_) debugGraphicsDialog_->setSnapshot({});
            if (debugAudioDialog_) debugAudioDialog_->setSnapshot({});
        });
        connect(debugMemoryDialog_, &DebugMemoryDialog::writeRequested, this, [this](const DebugMemoryWrite& write) {
            if (!session_.writeDebugMemory(write))
                debugMemoryDialog_->finishMemoryWrite(Localization::text(QStringLiteral(
                    "Запись памяти пока недоступна.")));
        });
    }
    debugMemoryDialog_->show();
    debugMemoryDialog_->raise();
    debugMemoryDialog_->activateWindow();
    scheduleInspection();
}

QString MainWindow::cpuDebuggerBlockedReason() const {
    if (loading_) return Localization::text(QStringLiteral("Загрузка…"));
    if (!session_.hasGame()) return Localization::text(QStringLiteral("Игра не загружена"));
    if (achievementsHardcore_ || videoExporting_ || session_.networkActive() ||
        (netplay_ && netplay_->active()))
        return Localization::text(QStringLiteral("Отладчик недоступен в Hardcore, сетевой игре и при экспорте видео."));
    return {};
}

void MainWindow::ensureCpuDebugger() {
    if (!cpuDebuggerDialog_) {
        cpuDebuggerDialog_ = new CpuDebuggerDialog(this);
        cpuDebuggerDialog_->setScriptLabels(scriptAnnotations_.labels);
        connect(cpuDebuggerDialog_, &CpuDebuggerDialog::projectChanged, this, &MainWindow::debugProjectChanged);
        connect(cpuDebuggerDialog_, &CpuDebuggerDialog::projectStateChanged, this, &MainWindow::updateDebugProjectActions);
        connect(cpuDebuggerDialog_, &CpuDebuggerDialog::projectApplied, this, &MainWindow::finishDebugProjectApply);
        connect(cpuDebuggerDialog_, &CpuDebuggerDialog::command, this, [this](const DebuggerCommand& command) {
            if (command.kind == DebuggerCommand::Detach) {
                debuggerTimer_->stop();
            } else if (!cpuDebuggerBlockedReason().isEmpty() &&
                       command.kind != DebuggerCommand::Configure && command.kind != DebuggerCommand::Validate &&
                       !(command.kind == DebuggerCommand::Navigate && command.navigationRequestId)) {
                return;
            } else if (command.kind == DebuggerCommand::Attach) {
                debuggerTimer_->start();
            }
            session_.debuggerCommand(command);
        });
    }
}

void MainWindow::showCpuDebugger() {
    if (!cpuDebuggerBlockedReason().isEmpty()) return;
    ensureCpuDebugger();
    cpuDebuggerDialog_->show();
    cpuDebuggerDialog_->raise();
    cpuDebuggerDialog_->activateWindow();
}

void MainWindow::updateCpuDebugger() {
    const QString blocked = cpuDebuggerBlockedReason();
    if (cpuDebuggerAction_) cpuDebuggerAction_->setEnabled(blocked.isEmpty());
    if (!debuggerTimer_ || !cpuDebuggerDialog_ || !cpuDebuggerDialog_->isVisible()) return;
    if (!blocked.isEmpty()) {
        if (debuggerTimer_->isActive()) {
            debuggerTimer_->stop();
            DebuggerCommand request;
            request.kind = DebuggerCommand::Detach;
            session_.debuggerCommand(request);
        }
        DebuggerSnapshot snapshot;
        snapshot.status = blocked;
        cpuDebuggerDialog_->setSnapshot(snapshot);
    } else if (!debuggerTimer_->isActive()) {
        auto request = cpuDebuggerDialog_->refreshCommand();
        request.kind = DebuggerCommand::Attach;
        session_.debuggerCommand(request);
        debuggerTimer_->start();
    }
}

void MainWindow::refreshCpuDebugger() {
    if (!cpuDebuggerDialog_ || !cpuDebuggerDialog_->isVisible()) {
        debuggerTimer_->stop();
        return;
    }
    if (!cpuDebuggerBlockedReason().isEmpty()) {
        updateCpuDebugger();
        return;
    }
    session_.debuggerCommand(cpuDebuggerDialog_->refreshCommand());
}

bool MainWindow::debugCaptureRestricted() const {
    return achievementsHardcore_ || videoExporting_ || session_.networkActive() || (netplay_ && netplay_->active());
}

void MainWindow::updateDebugMenuVisibility() {
    if (debugMenu_) debugMenu_->menuAction()->setVisible(
        debugVideoAvailable_ || debugAudioAvailable_ || session_.hasGame() || traceHasRecords_ || coverageHasCapture_ || !debugProjectGame_.isEmpty());
}

QString MainWindow::traceBlockedReason() const {
    if (loading_) return Localization::text(QStringLiteral("Загрузка…"));
    if (debugCaptureRestricted())
        return Localization::text(QStringLiteral("Трассировка недоступна в Hardcore, сетевой игре и при экспорте видео."));
    return {};
}

void MainWindow::showLuaScripts() {
    if (!luaScriptsDialog_) {
        luaScriptsDialog_=new LuaScriptsDialog(this);
        luaScriptsDialog_->setMachineRevisionProvider([this] { return session_.scriptMachineRevision(); });
        luaScriptsDialog_->setScriptsDirectoryProvider([this] {
            return DataFolders::path(dataPath_, QStringLiteral("scripts"));
        });
        connect(luaScriptsDialog_,&LuaScriptsDialog::commandRequested,this,[this](const ScriptCommand& command) {
            if (!session_.scriptCommand(command)) {
                luaScriptsDialog_->rejectCommand(command,
                    Localization::text(QStringLiteral("Очередь команд Lua заполнена.")));
            }
        });
    }
    luaScriptsDialog_->setExecutionAvailable(session_.hasGame() && !loading_ && !achievementsHardcore_ && !videoExporting_);
    if(gamepadMode_) {
        if(!gamepadScripts_)gamepadScripts_=new GamepadScripts(*gamepadMenu_,*luaScriptsDialog_,*scriptPanels_);
        showGamepadMenu(true);gamepadScripts_->open();return;
    }
    luaScriptsDialog_->show();
    luaScriptsDialog_->raise();
    luaScriptsDialog_->activateWindow();
}

void MainWindow::showTraceDialog() {
    if (!traceBlockedReason().isEmpty()) return;
    if (!traceDialog_) {
        traceDialog_ = new TraceDialog(this);
        connect(traceDialog_, &TraceDialog::commandRequested, this, [this](const DebugTraceCommand& command) {
            if (command.kind == DebugTraceCommand::Stop) {
                if (!traceDialog_->isVisible()) traceTimer_->stop();
            } else if (!traceBlockedReason().isEmpty()) {
                return;
            } else if (command.kind == DebugTraceCommand::Refresh && !traceTimer_->isActive()) {
                traceTimer_->start();
            }
            session_.traceCommand(command);
        });
        connect(traceDialog_, &TraceDialog::navigateRequested, this, [this](quint32 cpu, quint32 address) {
            if (!cpuDebuggerBlockedReason().isEmpty()) return;
            showCpuDebugger();
            cpuDebuggerDialog_->navigateTo(cpu, address);
        });
    }
    traceDialog_->show();
    traceDialog_->raise();
    traceDialog_->activateWindow();
}

void MainWindow::updateTraceDialog() {
    const QString blocked = traceBlockedReason();
    if (traceAction_) traceAction_->setEnabled(blocked.isEmpty() && (session_.hasGame() || traceHasRecords_));
    updateDebugMenuVisibility();
    if (!traceTimer_ || !traceDialog_ || !traceDialog_->isVisible()) return;
    if (blocked.isEmpty()) {
        if (!traceTimer_->isActive()) {
            traceTimer_->start();
            refreshTraceDialog();
        }
    } else {
        if (traceTimer_->isActive()) {
            traceTimer_->stop();
            DebugTraceCommand command;
            command.kind = DebugTraceCommand::Stop;
            session_.traceCommand(command);
        }
        DebugTraceSnapshot snapshot;
        snapshot.status = blocked;
        traceDialog_->setSnapshot(snapshot);
    }
}

void MainWindow::refreshTraceDialog() {
    if (!traceDialog_ || !traceDialog_->isVisible()) {
        traceTimer_->stop();
        return;
    }
    if (!traceBlockedReason().isEmpty()) {
        updateTraceDialog();
        return;
    }
    DebugTraceCommand command;
    command.kind = DebugTraceCommand::Refresh;
    session_.traceCommand(command);
}

QString MainWindow::coverageBlockedReason() const {
    if (loading_) return Localization::text(QStringLiteral("Загрузка…"));
    if (debugCaptureRestricted())
        return Localization::text(QStringLiteral("Покрытие недоступно в Hardcore, сетевой игре и при экспорте видео."));
    return {};
}

void MainWindow::showCoverageDialog() {
    if (!coverageBlockedReason().isEmpty()) return;
    if (!coverageDialog_) {
        coverageDialog_ = new CoverageDialog(this);
        connect(coverageDialog_, &CoverageDialog::commandRequested, this, [this](const DebugCoverageCommand& command) {
            if (command.kind == DebugCoverageCommand::Stop) {
                if (!coverageDialog_->isVisible()) coverageTimer_->stop();
            } else if (!coverageBlockedReason().isEmpty()) {
                return;
            } else if (command.kind == DebugCoverageCommand::Refresh && !coverageTimer_->isActive()) {
                coverageTimer_->start();
            }
            session_.coverageCommand(command);
        });
        connect(coverageDialog_, &CoverageDialog::navigateRequested, this,
                [this](quint32 instance, quint32 domain, quint32 offset) {
            if (!session_.hasGame() || !coverageBlockedReason().isEmpty()) return;
            showDebugMemory();
            debugMemoryDialog_->navigateTo(instance, domain, offset);
        });
    }
    coverageDialog_->show();
    coverageDialog_->raise();
    coverageDialog_->activateWindow();
}

void MainWindow::updateCoverageDialog() {
    const QString blocked = coverageBlockedReason();
    if (coverageAction_) coverageAction_->setEnabled(blocked.isEmpty() && (session_.hasGame() || coverageHasCapture_));
    updateDebugMenuVisibility();
    if (!coverageTimer_ || !coverageDialog_ || !coverageDialog_->isVisible()) return;
    if (blocked.isEmpty()) {
        if (!coverageTimer_->isActive()) {
            coverageTimer_->start();
            refreshCoverageDialog();
        }
    } else {
        if (coverageTimer_->isActive()) {
            coverageTimer_->stop();
            DebugCoverageCommand command;
            command.kind = DebugCoverageCommand::Stop;
            session_.coverageCommand(command);
        }
        DebugCoverageSnapshot snapshot;
        snapshot.status = blocked;
        coverageDialog_->setSnapshot(snapshot);
    }
}

void MainWindow::refreshCoverageDialog() {
    if (!coverageDialog_ || !coverageDialog_->isVisible()) {
        coverageTimer_->stop();
        return;
    }
    if (!coverageBlockedReason().isEmpty()) {
        updateCoverageDialog();
        return;
    }
    session_.coverageCommand(coverageDialog_->refreshCommand());
}

void MainWindow::scheduleInspection() {
    if (!inspectionTimer_ || inspectionRefreshQueued_) return;
    inspectionRefreshQueued_ = true;
    ++inspectionSerial_; // Reject queued data immediately when context/selection changes.
    QTimer::singleShot(0,this,[this] {
        inspectionRefreshQueued_ = false;
        refreshInspection();
    });
}

void MainWindow::refreshInspection() {
    DebugInspectionRequest request;
    if (debugMemoryDialog_)
        request = debugMemoryDialog_->request();
    if (debugGraphicsDialog_ && debugGraphicsDialog_->isVisible())
        request.parts |= debugGraphicsDialog_->request().parts;
    if (debugAudioDialog_ && debugAudioDialog_->isVisible())
        request.parts |= debugAudioDialog_->request().parts;
    if (debugWatchDialog_ && debugWatchDialog_->isVisible()) {
        if (!(request.parts & KR_INSPECT_MEMORY)) request.length=0;
        request.parts |= KR_INSPECT_MEMORY;
        request.watchCatalog=true;
        request.watches=debugWatchDialog_->entries();
        request.scriptWatches=debugWatchDialog_->scriptEntries();
    }
    const bool blocked = !session_.hasGame() || loading_ || videoExporting_ || achievementsHardcore_;
    if (blocked || !request.parts) {
        inspectionTimer_->stop();
        if (inspectionActive_) {
            ++inspectionSerial_;
            session_.requestInspection({});
            inspectionActive_ = false;
        }
        if (blocked) {
            DebugInspectionSnapshot empty;
            empty.status = Localization::text(achievementsHardcore_
                ? QStringLiteral("Просмотр состояния недоступен в Hardcore.")
                : videoExporting_ ? QStringLiteral("Просмотр состояния недоступен при экспорте видео.")
                : loading_ ? QStringLiteral("Загрузка…") : QStringLiteral("Игра не загружена"));
            if (debugMemoryDialog_) debugMemoryDialog_->setSnapshot(empty);
            if (debugWatchDialog_) debugWatchDialog_->setSnapshot(empty);
            if (debugGraphicsDialog_) debugGraphicsDialog_->setSnapshot(empty);
            if (debugAudioDialog_) debugAudioDialog_->setSnapshot(empty);
        }
        return;
    }
    request.serial = ++inspectionSerial_;
    inspectionActive_ = true;
    session_.requestInspection(request);
    if (!inspectionTimer_->isActive()) inspectionTimer_->start();
}

void MainWindow::chooseInputFile(QAction* action,const QString& title,const QString& directory,
                                  const QString& nativeFilter,const QStringList& suffixes,
                                  std::function<bool(const QString&)> selected) {
    if(!action||!action->isEnabled())return;
    releaseInput();
    if(gamepadMenuVisible_){
        gamepadMenu_->chooseFile(title,directory,suffixes,[this,guard=QPointer<QAction>(action),selected=std::move(selected)](const QString& path){
            // Conditions may change while the asynchronous browser is open.
            if(!guard||!guard->isEnabled()||loading_||moviePending_||videoExporting_)return true;
            return selected(path);
        });
        return;
    }
    const QString path=GamepadDialogs::getOpenFileName(this,title,directory,nativeFilter);
    restoreInputFocus();
    if(!path.isEmpty()&&action->isEnabled())selected(path);
}

bool MainWindow::applyShaderPreset(const QString& path, int blarggFilter) {
    QString error;
    if (!view_->setShaderPreset(path, &error, blarggFilter)) {
        updateShaderActions();
        if(gamepadMenuVisible_&&gamepadMenu_->filePicker()&&gamepadMenu_->filePicker()->isVisible())
            gamepadMenu_->filePicker()->setMessage(error);
        else if (!smokeTest_) GamepadDialogs::warning(this, Localization::text(QStringLiteral("Шейдер")), error);
        return false;
    }
    settings_.setValue(QStringLiteral("view/shaderPreset"), path);
    if (blarggFilter) setGameGearLcdEnabled(false);
    if (blarggFilter_ != blarggFilter) {
        blarggFilter_ = blarggFilter;
        settings_.setValue(QStringLiteral("view/blarggFilter"), blarggFilter);
    }
    const QString prefix = shaderParameterPrefix(path);
    for (const auto& parameter : view_->shaderParameters()) {
        const float value = settings_.value(prefix + parameter.id, parameter.value).toFloat();
        view_->setShaderParameter(parameter.id, value);
    }
    updateShaderActions();
    return true;
}

void MainWindow::setGameGearLcdEnabled(bool enabled) {
    if (gameGearLcdEnabled_ == enabled) return;
    if (enabled && blarggFilter_ && !applyShaderPreset({})) return;
    gameGearLcdEnabled_ = enabled;
    settings_.setValue(QStringLiteral("view/gameGearLcd"), enabled);
    session_.setGameGearLcd(enabled);
}

void MainWindow::updateShaderActions() {
    if (!shaderOffAction_) return;
    const QString path = view_->shaderPreset();
    gameGearLcdAction_->setChecked(gameGearLcdEnabled_);
    if (blarggFilter_ >= 2 && blarggFilter_ <= 4)
        blarggActions_[blarggFilter_]->setChecked(true);
    else if (path.isEmpty()) {
        if (gameGearLcdEnabled_ && gameGearLcdAction_->isVisible()) {
            if (auto* selected = shaderOffAction_->actionGroup()->checkedAction())
                selected->setChecked(false);
        } else {
            shaderOffAction_->setChecked(true);
        }
    }
    else if (path == QLatin1String(":/shaders/refusion-dither.glslp"))
        shaderDitherAction_->setChecked(true);
    else if (path == QLatin1String(":/shaders/mmpx-advanced.glslp"))
        shaderMmpxAction_->setChecked(true);
    else shaderCustomAction_->setChecked(true);
    shaderParametersAction_->setEnabled(!view_->shaderParameters().isEmpty());
}

bool MainWindow::setShaderParameter(const QString& id,double value) {
    if(!view_->setShaderParameter(id,float(value)))return false;
    settings_.setValue(shaderParameterPrefix(view_->shaderPreset())+id,value);return true;
}
void MainWindow::populateGamepadShaderParameters() {
    gamepadShaderParameters_->clear();
    const auto parameters=view_->shaderParameters();
    for(const auto& parameter:parameters){
        auto* action=gamepadShaderParameters_->addAction(Localization::text(parameter.label)+QStringLiteral(": %1").arg(parameter.value,0,'g',6));
        action->setProperty("shaderParameterId",parameter.id);
        gamepadMenu_->setTouchRange(action,parameter.value,parameter.minimum,parameter.maximum,parameter.step>0?parameter.step:.01,Localization::text(parameter.label));
        action->setProperty("gamepadAdjustable",true);
        connect(action,&QAction::triggered,this,[this,action]{adjustGamepadShaderParameter(action,1);});
    }
}
void MainWindow::adjustGamepadShaderParameter(QAction* action,int direction) {
    const QString id=action->property("shaderParameterId").toString();
    for(const auto& parameter:view_->shaderParameters())if(parameter.id==id){
        const double step=parameter.step>0?parameter.step:0.01;
        const double value=std::clamp(double(parameter.value)+direction*step,double(parameter.minimum),double(parameter.maximum));
        if(setShaderParameter(id,value)) {
            action->setText(Localization::text(parameter.label)+QStringLiteral(": %1").arg(value,0,'g',6));
            gamepadMenu_->setTouchRange(action,value,parameter.minimum,parameter.maximum,step,Localization::text(parameter.label));
        }
        return;
    }
}

void MainWindow::editShaderParameters() {
    const auto parameters = view_->shaderParameters();
    if (parameters.isEmpty()) return;
    releaseInput();
    QDialog dialog(this, Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    dialog.setObjectName(QStringLiteral("shaderParametersDialog"));
    dialog.setWindowTitle(Localization::text(QStringLiteral("Параметры шейдера")));
    auto* layout = new QVBoxLayout(&dialog);
    auto* form = new QFormLayout;
    layout->addLayout(form);
    for (const auto& parameter : parameters) {
        auto* value = new QDoubleSpinBox(&dialog);
        value->setDecimals(6);
        value->setRange(parameter.minimum, parameter.maximum);
        value->setSingleStep(parameter.step);
        value->setValue(parameter.value);
        value->setObjectName(parameter.id);
        form->addRow(Localization::text(parameter.label), value);
        connect(value, &QDoubleSpinBox::valueChanged, &dialog, [this, id = parameter.id](double selected) {
            setShaderParameter(id,selected);
        });
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    buttons->button(QDialogButtonBox::Close)->setText(Localization::text(QStringLiteral("Закрыть")));
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    dialog.exec(); restoreInputFocus();
}

void MainWindow::updateDiscMenu() {
    if (!discMenu_) return;
    const bool hasDisc = !discPaths_.isEmpty();
    discDriveMenu_->setEnabled(hasDisc);
    discDriveMenu_->setTitle(discSides_ ? QStringLiteral("MegaLD") : QStringLiteral("Sega CD"));
    discMenu_->setTitle(Localization::text(discSides_ ? QStringLiteral("Стороны диска") : QStringLiteral("Диски плейлиста")));
    changeDiscAction_->setVisible(!discSides_);
    ejectDiscAction_->setVisible(!discSides_);
    const bool discCommandsEnabled = hasDisc && !discSides_ && movieMode_ == 0 && !moviePending_ && !videoExporting_;
    changeDiscAction_->setEnabled(discCommandsEnabled);
    ejectDiscAction_->setEnabled(discCommandsEnabled);
    ejectDiscAction_->setChecked(hasDisc && discEjected_);
    discMenu_->clear();
    discMenu_->setEnabled(discPaths_.size() > 1 && movieMode_ == 0 && !moviePending_ && !videoExporting_);
    for (int index = 0; index < discPaths_.size(); ++index) {
        QAction* action = discMenu_->addAction(
            discSides_ ? Localization::text(QStringLiteral("Сторона %1")).arg(index+1) :
                QStringLiteral("%1. %2").arg(index + 1).arg(QFileInfo(discPaths_[index]).fileName()));
        action->setObjectName(QStringLiteral("discChoice%1").arg(index));
        action->setToolTip(discPaths_[index]);
        action->setCheckable(true);
        action->setChecked(index == discIndex_);
        discGroup_->addAction(action);
        connect(action, &QAction::triggered, this, [this, index] {
            releaseInput();
            session_.selectDisc(index);
            if (discIndex_ >= 0 && discIndex_ < discGroup_->actions().size())
                discGroup_->actions()[discIndex_]->setChecked(true);
            restoreInputFocus();
        });
    }
}

void MainWindow::updateRecentMenu() {
    recentMenu_->clear();
    QStringList existing;
    for (const QString& path : recentPaths_) {
        if (DataFolders::isSessionTemporaryPath(dataPath_, path) || !QFileInfo::exists(path)) continue;
        existing.append(path);
        QAction* action = recentMenu_->addAction(QFileInfo(path).fileName());
        action->setToolTip(path);
        connect(action, &QAction::triggered, this, [this, path] { openRom(path); });
    }
    recentPaths_ = existing;
    settings_.setValue(QStringLiteral("recent/files"),recentPaths_);
    if(gamepadMenu_ && gamepadMenu_->library())gamepadMenu_->library()->setRecent(recentPaths_);
    recentMenu_->setEnabled(!existing.isEmpty() && !videoExporting_);
}

void MainWindow::setSlot(int slot) {
    stateSlot_ = (slot + 10) % 10;
    settings_.setValue(QStringLiteral("emulation/slot"), stateSlot_);
    if (stateSlot_ < slotActions_.size()) slotActions_[stateSlot_]->setChecked(true);
    if (session_.hasGame()) session_.requestSlotStatus(stateSlot_);
}

void MainWindow::saveScreenshot() {
    if (!session_.hasGame() || loading_) return;
    const QImage image = view_->captureGameImage();
    auto failed = [this](const QString& error) {
        view_->showOsd(Localization::text(QStringLiteral("Не удалось сохранить скриншот: %1")).arg(error), 4000,
                       QStringLiteral("screenshot"));
        qWarning("Screenshot failed: %s", qPrintable(error));
    };
    if (image.isNull()) {
        failed(Localization::text(QStringLiteral("кадр игры ещё не готов")));
        return;
    }
    const QDir directory(DataFolders::path(dataPath_, QStringLiteral("screenshots")));
    if (!QDir().mkpath(directory.absolutePath())) {
        failed(Localization::text(QStringLiteral("не удалось создать папку %1")).arg(QDir::toNativeSeparators(directory.absolutePath())));
        return;
    }
    QString name = currentGameName_.left(80);
    for (qsizetype i = 0; i < name.size(); ++i) {
        const QChar ch = name.at(i);
        if (ch.unicode() < 32 || QStringLiteral("\\/:*?\"<>|").contains(ch))
            name[i] = QLatin1Char('_');
    }
    if (name.trimmed().isEmpty()) name = QStringLiteral("game");
    const QString stem = name + QLatin1Char('_') +
                         QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz"));
    const bool jpeg = settings_.value(QStringLiteral("screenshot/format"), QStringLiteral("png"))
                          .toString() == QLatin1String("jpeg");
    const QString extension = jpeg ? QStringLiteral("jpg") : QStringLiteral("png");
    for (int suffix = 0; suffix < 1000; ++suffix) {
        const QString filename = stem + (suffix ? QStringLiteral("-%1").arg(suffix) : QString()) +
                                 QLatin1Char('.') + extension;
        QFile file(directory.filePath(filename));
        // NewOnly also protects existing captures if the clock moves backwards
        // or another emulator process saves into the same directory.
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            if (file.exists()) continue;
            failed(file.errorString());
            return;
        }
        QImageWriter writer(&file, jpeg ? "JPEG" : "PNG");
        if (jpeg) writer.setQuality(95);
        QString error;
        if (!writer.write(image)) error = writer.errorString();
        else if (!file.flush()) error = file.errorString();
        file.close();
        if (!error.isEmpty()) {
            file.remove();
            failed(error);
            return;
        }
        view_->showOsd(Localization::text(QStringLiteral("Скриншот сохранён: %1")).arg(filename), 2600,
                       QStringLiteral("screenshot"));
        qInfo("Screenshot saved: %s", qPrintable(QDir::toNativeSeparators(file.fileName())));
        return;
    }
    failed(Localization::text(QStringLiteral("не удалось подобрать свободное имя файла")));
}

void MainWindow::setVolume(int value) {
    value = qBound(0, value, 100);
    if (value == volume_) return;
    volume_ = value;
#ifdef Q_OS_ANDROID
    audio_->setVolume(androidDuck_ ? value/4 : value);
#else
    audio_->setVolume(value);
#endif
    view_->showOsd(Localization::text(QStringLiteral("Громкость: %1%"))
                       .arg(value), 1200, QStringLiteral("volume"));
    emit volumeChanged(value);
    volumeSaveTimer_->start();
}

void MainWindow::flushVolumePreference() {
    if (!volumeSaveTimer_) return;
    volumeSaveTimer_->stop();
    if (volume_ == savedVolume_) return;
    settings_.setValue(QStringLiteral("audio/volume"), volume_);
    savedVolume_ = volume_;
}

void MainWindow::setLoadingUi(bool loading, const QString& fileName) {
    loading_ = loading;
    updateDebugDialogs();
    if (cheatsAction_) cheatsAction_->setEnabled(session_.hasGame() && cheatsSupported_ && !loading &&
                                                  movieMode_ == 0 && !videoExporting_ && !achievementsHardcore_);
    updateMovieActions();
    updateFrameActions();
    if (loading) view_->setLightgunInputEnabled(false);
    view_->setLoading(loading, fileName);
    if (screenshotAction_) screenshotAction_->setEnabled(session_.hasGame() && !loading);
}

void MainWindow::openGameDialog() {
    if (loading_ || videoExporting_) return;
    releaseInput();
    const QString path = GamepadDialogs::getOpenFileName(
        this, Localization::text(QStringLiteral("Открыть игру")),
        settings_.value(QStringLiteral("files/lastDirectory"), QDir::homePath()).toString(),
        Localization::text(QStringLiteral("Игры Sega (*.md *.gen *.bin *.atf *.pco *.smd *.smp *.sms *.gg *.sg *.sc *.68k *.32x *.cue *.iso *.chd *.m3u *.mmi *.zip *.7z);;Диски Sega CD (*.cue *.iso *.chd *.m3u);;MegaLD (*.mmi);;Sega Pico (*.pco *.bin *.md);;AtGames Firecore (*.atf *.bin);;Архивы (*.zip *.7z);;Все файлы (*)")));
    if (!path.isEmpty()) openRom(path);
    else restoreInputFocus();
}

void MainWindow::openRom(const QString& path, bool allowPatches, const RomArchive::Entry* selectedMember) {
    if(tasDialog_ && !tasDialog_->confirmDiscard())return;
    if (loading_ || videoExporting_) return;
    const QFileInfo file(path);
    if (!file.exists() || !file.isFile()) {
        if(gamepadMenuVisible_ && gamepadMenu_->library() && gamepadMenu_->library()->isVisible()) {
            gamepadMenu_->library()->setMessage(Localization::text(QStringLiteral("Файл больше недоступен. Выберите другую игру.")));
            recentPaths_.removeAll(path);updateRecentMenu();gamepadMenu_->library()->catalog()->remove(path);return;
        }
        const QString text = Localization::text(QStringLiteral("Файл не найден: %1")).arg(path);
        if (!smokeTest_) GamepadDialogs::warning(this, QStringLiteral("Kega Refusion"), text);
        return;
    }
    releaseInput();
    setLoadingUi(true, file.fileName());
    std::optional<RomArchive::Entry> archiveEntry;
    if(selectedMember && RomArchive::isArchive(path))archiveEntry=*selectedMember;
    // The couch browser already listed the archive in a worker. Extraction in
    // the existing loader revalidates the selected index, name and size.
    if (RomArchive::isArchive(path) && !archiveEntry) {
        QString error;
        const auto entries = RomArchive::list(path, &error);
        if (!error.isEmpty() || entries.isEmpty()) {
            if (!smokeTest_) setLoadingUi(false);
            if (!smokeTest_) GamepadDialogs::warning(this, QStringLiteral("Kega Refusion"),
                error.isEmpty() ? Localization::text(QStringLiteral("В архиве нет поддерживаемых игр.")) : error);
            // Let the session report the same failure to the smoke-test observer.
            if (smokeTest_) session_.loadGame(path, -1, allowPatches);
            else { restoreInputFocus(); updateInputEnabled(); }
            return;
        }
        if (entries.size() == 1) archiveEntry = entries.first();
        else if (!smokeTest_) {
            QDialog dialog(this, Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
            dialog.setWindowTitle(Localization::text(QStringLiteral("Выбор игры из архива")));
            dialog.resize(620, 420);
            dialog.setMinimumSize(380, 260);
            auto* layout = new QVBoxLayout(&dialog);
            auto* label = new QLabel(Localization::text(QStringLiteral("Выберите игру для загрузки:")), &dialog);
            layout->addWidget(label);
            auto* list = new QListWidget(&dialog);
            list->setObjectName(QStringLiteral("archiveGameList"));
            list->setAccessibleName(Localization::text(QStringLiteral("Игры в архиве")));
            list->setSelectionMode(QAbstractItemView::SingleSelection);
            list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
            list->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
            list->setTextElideMode(Qt::ElideNone);
            for (const auto& entry : entries) {
                auto* item = new QListWidgetItem(entry.name, list);
                item->setData(Qt::UserRole, entry.index);
                item->setToolTip(Localization::text(QStringLiteral("%1\n%2 КиБ")).arg(entry.name).arg((entry.size+1023)/1024));
            }
            list->setCurrentRow(0);
            layout->addWidget(list, 1);
            auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
            auto* loadButton = buttons->button(QDialogButtonBox::Ok);
            loadButton->setText(Localization::text(QStringLiteral("Загрузить")));
            loadButton->setDefault(true);
            buttons->button(QDialogButtonBox::Cancel)->setText(Localization::text(QStringLiteral("Отмена")));
            layout->addWidget(buttons);
            connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
            connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
            connect(list, &QListWidget::itemDoubleClicked, &dialog, &QDialog::accept);
            list->setFocus();
            // The network ROM picker can also select a multi-game archive.
            // Reuse the desktop selection/validation inside the couch form.
            if(gamepadMenuVisible_)setLoadingUi(false);
            const int result=gamepadMenuVisible_?GamepadForm::exec(*gamepadMenu_,dialog):dialog.exec();
            if (result != QDialog::Accepted || !list->currentItem()) {
                setLoadingUi(false);
                restoreInputFocus();
                updateInputEnabled();
                return;
            }
            archiveEntry = entries.at(list->currentRow());
            setLoadingUi(true,file.fileName());
        }
    }
    // Queue the selected profile's port connections before the load command,
    // so the first emulated frame already has the correct console devices.
    input_->setProfile(isCdPath(path) ? ConsoleProfile::MegaDrive :
                       profileFor(QFileInfo(archiveEntry ? archiveEntry->name : path)));
    settings_.setValue(QStringLiteral("files/lastDirectory"), file.absolutePath());
    if (archiveEntry) session_.loadGame(file.absoluteFilePath(), *archiveEntry, allowPatches);
    else session_.loadGame(file.absoluteFilePath(), -1, allowPatches);
}

void MainWindow::editSettings(int initialPage) {
    if (videoExporting_) return;
    releaseInput();
    input_->setEnabled(false);
    QDialog dialog(this, Qt::Dialog | Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowSystemMenuHint | Qt::WindowCloseButtonHint);
    dialog.setObjectName(QStringLiteral("emulatorSettingsDialog"));
    dialog.setWindowTitle(Localization::text(QStringLiteral("Настройки эмулятора — Kega Refusion")));
    const QSize workArea = dialog.screen()->availableGeometry().size();
    const QSize target = QSize(1100, 720).boundedTo(workArea - QSize(48, 72));
    dialog.setMinimumSize(QSize(800, 560).boundedTo(target));
    dialog.resize(target);
    dialog.setSizeGripEnabled(true);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(20, 18, 20, 16);
    layout->setSpacing(14);
    auto* content = new QHBoxLayout;
    content->setSpacing(18);
    auto* navigation = new QListWidget(&dialog);
    navigation->setObjectName(QStringLiteral("settingsNavigation"));
    navigation->setFixedWidth(236);
    navigation->setIconSize(QSize(24, 24));
    navigation->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    navigation->setStyleSheet(QStringLiteral(
        "QListWidget { outline: none; padding: 4px; } "
        "QListWidget::item { min-height: 44px; padding: 2px 12px; border-radius: 5px; } "
        "QListWidget::item:selected { background: palette(highlight); color: palette(highlighted-text); }"));
    navigation->setSpacing(4);
    navigation->addItems({Localization::text(QStringLiteral("Общие")), Localization::text(QStringLiteral("Игры")),
                          Localization::text(QStringLiteral("Перемотка")), Localization::text(QStringLiteral("Запись")),
                          Localization::text(QStringLiteral("Достижения")), Localization::text(QStringLiteral("Звук")), QStringLiteral("BIOS"),
                          Localization::text(QStringLiteral("Управление")),
                          Localization::text(QStringLiteral("Сетевая игра")),
                          Localization::text(QStringLiteral("Папки"))});
    navigation->addItem(Localization::text(QStringLiteral("Паки")));
    for (int row = 0; row < navigation->count(); ++row)
        navigation->item(row)->setIcon(settingsSectionIcon(row, dialog.palette()));
    auto* pages = new QStackedWidget(&dialog);
    pages->setObjectName(QStringLiteral("settingsPages"));
    content->addWidget(navigation);
    content->addWidget(pages, 1);
    layout->addLayout(content, 1);

    const auto addPage = [pages](const QString& title, const QString& description) {
        auto* page = new QWidget(pages);
        auto* pageLayout = new QVBoxLayout(page);
        pageLayout->setContentsMargins(14, 8, 14, 8);
        pageLayout->setSpacing(14);
        auto* heading = new QLabel(title, page);
        auto headingFont = heading->font();
        headingFont.setPointSize(headingFont.pointSize() + 3);
        headingFont.setBold(true);
        heading->setFont(headingFont);
        pageLayout->addWidget(heading);
        auto* summary = new QLabel(description, page);
        summary->setWordWrap(true);
        pageLayout->addWidget(summary);
        auto* form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);
        form->setHorizontalSpacing(20);
        form->setVerticalSpacing(14);
        pageLayout->addLayout(form);
        pageLayout->addStretch();
        auto* scroll = new QScrollArea(pages);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidget(page);
        pages->addWidget(scroll);
        return form;
    };

    auto* general = addPage(Localization::text(QStringLiteral("Общие")),
        Localization::text(QStringLiteral("Изображение и скорость работы эмулятора.")));
    auto* language = new QComboBox(&dialog);
    language->setObjectName(QStringLiteral("interfaceLanguage"));
    language->addItem(Localization::text(QStringLiteral("Как в системе")), QStringLiteral("system"));
    for (const auto& entry : Localization::availableLanguages()) language->addItem(entry.name, entry.code);
    const QString selectedLanguage = Localization::selectedLanguage();
    const int languageIndex = language->findData(selectedLanguage);
    language->setCurrentIndex(languageIndex >= 0 ? languageIndex : 0);
    general->addRow(Localization::text(QStringLiteral("Язык интерфейса:")), language);
    auto* languageHelp = new QLabel(Localization::text(QStringLiteral(
        "Изменение языка применяется после перезапуска. Если перевода нет, используется английский.")), &dialog);
    languageHelp->setWordWrap(true);
    general->addRow(languageHelp);
    auto* startupGamepad = new QCheckBox(Localization::text(QStringLiteral("Запускать в интерфейсе для геймпада")), &dialog);
    startupGamepad->setObjectName(QStringLiteral("startupGamepadMode"));
    startupGamepad->setChecked(settings_.value(QStringLiteral("ui/startInGamepadMode"), false).toBool());
#ifdef Q_OS_ANDROID
    startupGamepad->hide();
#else
    general->addRow(startupGamepad);
#endif
    auto* gamepadTheme=new QComboBox(&dialog);
    gamepadTheme->setObjectName(QStringLiteral("gamepadTheme"));
    gamepadTheme->addItem(Localization::text(QStringLiteral("Автоматически")));
    gamepadTheme->addItem(Localization::text(QStringLiteral("Светлая")));
    gamepadTheme->addItem(Localization::text(QStringLiteral("Тёмная")));
    gamepadTheme->setCurrentIndex(int(gamepadMenu_->theme()));
    general->addRow(Localization::text(QStringLiteral("Тема интерфейса для геймпада:")),gamepadTheme);
#ifndef Q_OS_ANDROID
    const bool checkUpdatesOnStartup = settings_.value(QStringLiteral("updates/checkOnStartup"), true).toBool();
    auto* startupUpdates = new QCheckBox(Localization::text(QStringLiteral("Проверять обновления при запуске")), &dialog);
    startupUpdates->setObjectName(QStringLiteral("checkUpdatesOnStartup"));
    startupUpdates->setChecked(checkUpdatesOnStartup);
    general->addRow(startupUpdates);
#endif
    const bool jpeg = settings_.value(QStringLiteral("screenshot/format"), QStringLiteral("png"))
                          .toString() == QLatin1String("jpeg");
    auto* screenshotFormat = new QComboBox(&dialog);
    screenshotFormat->setObjectName(QStringLiteral("screenshotFormat"));
    screenshotFormat->addItem(Localization::text(QStringLiteral("PNG (без потерь)")), QStringLiteral("png"));
    screenshotFormat->addItem(QStringLiteral("JPEG"), QStringLiteral("jpeg"));
    screenshotFormat->setCurrentIndex(jpeg ? 1 : 0);
    general->addRow(Localization::text(QStringLiteral("Формат скриншотов:")), screenshotFormat);
    const bool osdEnabled = osdAction_->isChecked();
    auto* showOsd = new QCheckBox(Localization::text(QStringLiteral("Показывать экранные сообщения (OSD)")), &dialog);
    showOsd->setObjectName(QStringLiteral("osdEnabled"));
    showOsd->setChecked(osdEnabled);
    general->addRow(showOsd);

#ifndef Q_OS_ANDROID
    const bool hideIdleCursor = settings_.value(QStringLiteral("view/hideIdleCursor"), true).toBool();
    const int cursorIdleSeconds = qBound(1, settings_.value(QStringLiteral("view/cursorIdleSeconds"), 1).toInt(), 60);
    auto* hideCursor = new QCheckBox(Localization::text(QStringLiteral("Скрывать неподвижный курсор через")), &dialog);
    hideCursor->setChecked(hideIdleCursor);
    auto* cursorDelay = new QSpinBox(&dialog);
    cursorDelay->setRange(1, 60);
    cursorDelay->setSuffix(Localization::text(QStringLiteral(" с")));
    cursorDelay->setValue(cursorIdleSeconds);
    cursorDelay->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    cursorDelay->setEnabled(hideIdleCursor);
    connect(hideCursor, &QCheckBox::toggled, cursorDelay, &QWidget::setEnabled);
    general->addRow(hideCursor, cursorDelay);
#endif
    auto* speed = new QComboBox(&dialog);
    speed->setObjectName(QStringLiteral("fastForwardFactor"));
    for (int factor : {2, 3, 4, 6, 8, 12, 16, 32, 0})
        speed->addItem(factor ? QStringLiteral("×%1").arg(factor)
                              : Localization::text(QStringLiteral("Без ограничения")), factor);
    speed->setCurrentIndex(speed->findData(fastForwardFactor_));
    speed->setToolTip(Localization::text(QStringLiteral("Скорость при удержании Tab или назначенной кнопки ускорения.")));
    general->addRow(Localization::text(QStringLiteral("Скорость ускорения:")), speed);

    auto* games = addPage(Localization::text(QStringLiteral("Игры")),
        Localization::text(QStringLiteral("Совместимость картриджей и загрузка Sega CD.")));
    const ExpansionMode cdMode = readExpansionMode(settings_, QStringLiteral("emulation/cdMode"),
                                                   QStringLiteral("emulation/attachCd"));
    const ExpansionMode x32Mode = readExpansionMode(settings_, QStringLiteral("emulation/x32Mode"),
                                                    QStringLiteral("emulation/attach32x"));
    auto* cdAttachment = new QComboBox(&dialog);
    cdAttachment->setObjectName(QStringLiteral("cdAttachment"));
    auto* x32Attachment = new QComboBox(&dialog);
    x32Attachment->setObjectName(QStringLiteral("x32Attachment"));
    for (auto* combo : {cdAttachment, x32Attachment}) {
        combo->addItem(Localization::text(QStringLiteral("Автоматически")), QStringLiteral("auto"));
        combo->addItem(Localization::text(QStringLiteral("Подключено")), QStringLiteral("connected"));
        combo->addItem(Localization::text(QStringLiteral("Отключено")), QStringLiteral("disconnected"));
    }
    cdAttachment->setCurrentIndex(cdAttachment->findData(expansionModeValue(cdMode)));
    x32Attachment->setCurrentIndex(x32Attachment->findData(expansionModeValue(x32Mode)));
    games->addRow(Localization::text(QStringLiteral("Sega CD для обычных игр:")), cdAttachment);
    games->addRow(Localization::text(QStringLiteral("32X для обычных игр:")), x32Attachment);
    auto* attachmentHelp = new QLabel(Localization::text(QStringLiteral(
        "Для обычных игр Mega Drive: «Автоматически» выбирает устройство по игре, «Подключено» "
        "всегда подключает его, «Отключено» отключает. Игры Sega CD и 32X подключают нужное устройство "
        "независимо от выбора. Для Sega CD нужен BIOS региона; 32X использует встроенные BIOS, "
        "если оригинальные не установлены. Изменения применятся при следующей загрузке или перезапуске питания.")), &dialog);
    attachmentHelp->setWordWrap(true);
    games->addRow(attachmentHelp);
    const Cd32xRamCart ramCart = cd32xRamCartFromMiB(
        settings_.value(QStringLiteral("emulation/cd32xRamCartMiB"), 0).toInt());
    auto* cd32xRamCart = new QComboBox(&dialog);
    cd32xRamCart->setObjectName(QStringLiteral("cd32xRamCart"));
    cd32xRamCart->addItem(Localization::text(QStringLiteral("Выключено")), 0);
    const QString sizeFormat = Localization::text(QStringLiteral("%1 МиБ"));
    for (const auto cart : {Cd32xRamCart::MiB4, Cd32xRamCart::MiB8, Cd32xRamCart::MiB16})
        cd32xRamCart->addItem(sizeFormat.arg(int(cart)), int(cart));
    cd32xRamCart->setCurrentIndex(cd32xRamCart->findData(int(ramCart)));
    cd32xRamCart->setToolTip(Localization::text(QStringLiteral(
        "Экспериментальное ОЗУ для Sega CD + 32X. "
        "Включает режим совместимости загрузчиков, как в ares. "
        "Применяется при загрузке или перезапуске питания.")));
    games->addRow(Localization::text(QStringLiteral("ОЗУ программ CD32X:")), cd32xRamCart);
    const bool applyPatches = settings_.value(QStringLiteral("emulation/autoApplyPatches"), false).toBool();
    auto* patches = new QCheckBox(Localization::text(QStringLiteral("Автоматически применять патчи IPS/BPS")), &dialog);
    patches->setObjectName(QStringLiteral("autoApplyPatches"));
    patches->setChecked(applyPatches);
    games->addRow(patches);
    auto* patchesHelp = new QLabel(Localization::text(QStringLiteral(
        "При загрузке патчи ищутся рядом с ROM, затем в папке «Патчи». "
        "Для цепочки можно добавить Game.bps и файлы с номерами от 1 без пропусков, "
        "например Game.1.ips и Game.2.bps. Для каждого шага BPS имеет приоритет над IPS.")), &dialog);
    patchesHelp->setWordWrap(true);
    games->addRow(patchesHelp);
    const bool fixChecksum = settings_.value(QStringLiteral("emulation/autoFixChecksum"), false).toBool();
    auto* checksum = new QCheckBox(Localization::text(QStringLiteral("Автоисправлять контрольную сумму ROM")), &dialog);
    checksum->setObjectName(QStringLiteral("autoFixChecksum"));
    checksum->setChecked(fixChecksum);
    games->addRow(checksum);
    auto* checksumHelp = new QLabel(Localization::text(QStringLiteral(
        "Исправляется только копия ROM в памяти. Настройка применится при следующей "
        "загрузке игры или перезапуске питания.")), &dialog);
    checksumHelp->setWordWrap(true);
    games->addRow(checksumHelp);
    const bool fastCd = settings_.value(QStringLiteral("emulation/fastCdLoading"), false).toBool();
    auto* cdLoading = new QComboBox(&dialog);
    cdLoading->setObjectName(QStringLiteral("cdLoadingMode"));
    cdLoading->addItem(Localization::text(QStringLiteral("Обычная (как на консоли)")), false);
    cdLoading->addItem(Localization::text(QStringLiteral("Ускоренная")), true);
    cdLoading->setCurrentIndex(fastCd ? 1 : 0);
    games->addRow(Localization::text(QStringLiteral("Загрузка CD:")), cdLoading);
    auto* cdHelp = new QLabel(Localization::text(QStringLiteral(
        "Ускоренный режим убирает задержки поиска дорожек. "
        "Если игра зависает или звук рассинхронизируется, верните обычный режим.")), &dialog);
    cdHelp->setWordWrap(true);
    games->addRow(cdHelp);
    const bool perGameCdBackup = settings_.value(QStringLiteral("emulation/perGameCdBackup"), true).toBool();
    auto* cdBackup = new QCheckBox(Localization::text(QStringLiteral("Отдельная память сохранений Sega CD и MegaLD для каждой игры")), &dialog);
    cdBackup->setObjectName(QStringLiteral("perGameCdBackup"));
    cdBackup->setChecked(perGameCdBackup);
    games->addRow(cdBackup);
    auto* cdBackupHelp = new QLabel(Localization::text(QStringLiteral(
        "Если выключено, используется общая память. Применится при следующем открытии игры.")), &dialog);
    cdBackupHelp->setWordWrap(true);
    games->addRow(cdBackupHelp);
    const bool noSpriteLimit = settings_.value(QStringLiteral("emulation/removeSpriteLimit"), false).toBool();
    auto* spriteLimit = new QComboBox(&dialog);
    spriteLimit->setObjectName(QStringLiteral("spriteLimitMode"));
    spriteLimit->addItem(Localization::text(QStringLiteral("Как на консоли")), false);
    spriteLimit->addItem(Localization::text(QStringLiteral("Снять ограничение")), true);
    spriteLimit->setCurrentIndex(noSpriteLimit ? 1 : 0);
    spriteLimit->setToolTip(Localization::text(QStringLiteral(
        "Уменьшает мигание спрайтов; в отдельных играх может нарушать графические эффекты.")));
    games->addRow(Localization::text(QStringLiteral("Лимит спрайтов:")), spriteLimit);
    const bool movieActive = movieMode_ != 0;
    cdAttachment->setEnabled(!movieActive && !achievementsHardcore_);
    x32Attachment->setEnabled(!movieActive && !achievementsHardcore_);
    cd32xRamCart->setEnabled(!movieActive && !achievementsHardcore_);
    checksum->setEnabled(!movieActive && !achievementsHardcore_);
    cdLoading->setEnabled(!movieActive && !achievementsHardcore_);
    spriteLimit->setEnabled(!movieActive && !achievementsHardcore_);
    connect(&session_, &EmulationSession::achievementsHardcoreChanged, &dialog,
            [this, checksum, cdLoading, spriteLimit, cdAttachment, x32Attachment, cd32xRamCart](bool active) {
        const bool editable = movieMode_ == 0 && !active;
        cdAttachment->setEnabled(editable);
        x32Attachment->setEnabled(editable);
        cd32xRamCart->setEnabled(editable);
        checksum->setEnabled(editable);
        cdLoading->setEnabled(editable);
        spriteLimit->setEnabled(editable);
    });

    auto* rewind = addPage(Localization::text(QStringLiteral("Перемотка")),
        Localization::text(QStringLiteral("Запись истории игры для возврата к предыдущим кадрам.")));
    auto* recordHistory = new QCheckBox(Localization::text(QStringLiteral("Записывать историю перемотки")), &dialog);
    recordHistory->setObjectName(QStringLiteral("rewindHistoryEnabled"));
    recordHistory->setChecked(rewindEnabled_);
    rewind->addRow(recordHistory);
    auto* rewindAudio = new QCheckBox(Localization::text(QStringLiteral("Звук при перемотке назад")), &dialog);
    rewindAudio->setObjectName(QStringLiteral("rewindAudioEnabled"));
    rewindAudio->setChecked(settings_.value(QStringLiteral("emulation/rewindAudio"), true).toBool());
    rewind->addRow(rewindAudio);
    const int memoryMiB = qBound(16, settings_.value(QStringLiteral("emulation/rewindMemoryMiB"), 128).toInt(), 1024);
    auto* rewindMemory = new QSpinBox(&dialog);
    rewindMemory->setObjectName(QStringLiteral("rewindMemoryLimit"));
    rewindMemory->setRange(16, 1024);
    rewindMemory->setSingleStep(16);
    rewindMemory->setSuffix(Localization::text(QStringLiteral(" МиБ")));
    rewindMemory->setValue(memoryMiB);
    rewind->addRow(Localization::text(QStringLiteral("Память перемотки:")), rewindMemory);
    auto* rewindSpeedMode = new QComboBox(&dialog);
    rewindSpeedMode->setObjectName(QStringLiteral("rewindSpeedMode"));
    rewindSpeedMode->addItem(Localization::text(QStringLiteral("Ускорять при удержании")), true);
    rewindSpeedMode->addItem(Localization::text(QStringLiteral("Постоянная")), false);
    rewindSpeedMode->setToolTip(Localization::text(QStringLiteral(
        "Скорость удваивается каждые 2 секунды от 1× до 16×.")));
    rewindSpeedMode->setCurrentIndex(rewindAccelerate_ ? 0 : 1);
    rewind->addRow(Localization::text(QStringLiteral("Режим скорости:")), rewindSpeedMode);
    auto* rewindFixedSpeed = new QComboBox(&dialog);
    rewindFixedSpeed->setObjectName(QStringLiteral("rewindFixedSpeed"));
    for (int factor : {1, 2, 4, 8, 16})
        rewindFixedSpeed->addItem(QStringLiteral("%1×").arg(factor), factor);
    rewindFixedSpeed->setCurrentIndex(rewindFixedSpeed->findData(rewindFixedFactor_));
    rewindFixedSpeed->setEnabled(!rewindAccelerate_);
    connect(rewindSpeedMode, &QComboBox::currentIndexChanged, rewindFixedSpeed,
            [rewindSpeedMode, rewindFixedSpeed] {
        rewindFixedSpeed->setEnabled(!rewindSpeedMode->currentData().toBool());
    });
    rewind->addRow(Localization::text(QStringLiteral("Постоянная скорость:")), rewindFixedSpeed);
    auto* rewindHelp = new QLabel(Localization::text(QStringLiteral(
        "Память выделяется по мере записи. При заполнении или уменьшении лимита удаляются самые старые кадры. 1 МиБ = 1 048 576 байт.")), &dialog);
    rewindHelp->setWordWrap(true);
    rewind->addRow(rewindHelp);
    rewindMemory->setToolTip(Localization::text(QStringLiteral(
        "Лимит сохранённой истории. Рабочие буферы эмулятора учитываются отдельно.")));
    // The history memory limit remains adjustable while a recording is active.

    auto* recording = addPage(Localization::text(QStringLiteral("Ввод")),
        Localization::text(QStringLiteral("Формат счётчика записи и воспроизведения на экране игры.")));
    const QString counterUnit = settings_.value(QStringLiteral("recording/counterUnit"),
        QStringLiteral("time")).toString();
    auto* recordingCounterUnit = new QComboBox(&dialog);
    recordingCounterUnit->setObjectName(QStringLiteral("recordingCounterUnit"));
    recordingCounterUnit->addItem(Localization::text(QStringLiteral("Время (чч:мм:сс)")), QStringLiteral("time"));
    recordingCounterUnit->addItem(Localization::text(QStringLiteral("Кадры")), QStringLiteral("frames"));
    recordingCounterUnit->setCurrentIndex(counterUnit == QLatin1String("frames") ? 1 : 0);
    recording->addRow(Localization::text(QStringLiteral("Счётчик на экране:")), recordingCounterUnit);

    const bool achievementEnabled = settings_.value(QStringLiteral("achievements/enabled"), true).toBool();
    const bool achievementHardcoreRequested = settings_.value(QStringLiteral("achievements/hardcore"), false).toBool();
    bool achievementEnabledApplied = achievementEnabled;
    bool achievementHardcoreApplied = achievementHardcoreRequested;
    auto* achievements = addPage(Localization::text(QStringLiteral("Достижения")),
        Localization::text(QStringLiteral("RetroAchievements: учёт достижений доступен после входа в аккаунт.")));
    auto* achievementEnabledBox = new QCheckBox(Localization::text(QStringLiteral("Включить достижения")), &dialog);
    achievementEnabledBox->setObjectName(QStringLiteral("achievementsEnabled"));
    achievementEnabledBox->setChecked(achievementEnabled);
    achievements->addRow(achievementEnabledBox);
    auto* achievementMode = new QComboBox(&dialog);
    achievementMode->setObjectName(QStringLiteral("achievementMode"));
    achievementMode->addItem(QStringLiteral("Softcore"), false);
    achievementMode->addItem(QStringLiteral("Hardcore"), true);
    if (!AchievementsHardcoreApproved) {
        achievementMode->setItemData(1, 0, Qt::UserRole - 1);
        achievementMode->setItemData(1, Localization::text(QStringLiteral(
            "Hardcore требует одобрения Kega Refusion сервисом RetroAchievements. Сейчас доступен Softcore.")),
            Qt::ToolTipRole);
    }
    achievementMode->setCurrentIndex(AchievementsHardcoreApproved && achievementHardcoreRequested ? 1 : 0);
    achievementMode->setEnabled(achievementEnabled);
    connect(achievementEnabledBox, &QCheckBox::toggled, achievementMode, &QWidget::setEnabled);
    achievements->addRow(Localization::text(QStringLiteral("Режим:")), achievementMode);
    auto* achievementToasts = new QCheckBox(Localization::text(QStringLiteral("Показывать уведомления о достижениях")), &dialog);
    achievementToasts->setObjectName(QStringLiteral("achievementNotifications"));
    achievementToasts->setChecked(achievementNotifications_);
    achievementToasts->setToolTip(Localization::text(QStringLiteral("При выключенных уведомлениях достижения продолжают засчитываться.")));
    achievements->addRow(achievementToasts);
    auto* hideAvailability = new QCheckBox(Localization::text(QStringLiteral("Скрывать уведомления об отсутствии достижений или Hardcore")), &dialog);
    hideAvailability->setObjectName(QStringLiteral("hideAchievementAvailability"));
    hideAvailability->setChecked(hideAchievementAvailability_);
    hideAvailability->setEnabled(achievementToasts->isChecked());
    connect(achievementToasts, &QCheckBox::toggled, hideAvailability, &QWidget::setEnabled);
    achievements->addRow(hideAvailability);
    auto* achievementSound = new QCheckBox(Localization::text(QStringLiteral("Звук открытия достижения")), &dialog);
    achievementSound->setObjectName(QStringLiteral("achievementSound"));
    achievementSound->setChecked(achievementSound_);
    achievementSound->setEnabled(achievementToasts->isChecked());
    connect(achievementToasts, &QCheckBox::toggled, achievementSound, &QWidget::setEnabled);
    achievements->addRow(achievementSound);
    auto* achievementPosition = new AchievementPositionPicker(achievementPosition_, &dialog);
    achievements->addRow(Localization::text(QStringLiteral("Положение уведомлений:")), achievementPosition);
    auto* accountStatus = new QLabel(achievementsState_.status.isEmpty()
        ? Localization::text(QStringLiteral("Войдите в RetroAchievements.")) : achievementsState_.status, &dialog);
    accountStatus->setObjectName(QStringLiteral("achievementAccountStatus"));
    accountStatus->setWordWrap(true);
    achievements->addRow(accountStatus);
    auto* achievementUser = new QLineEdit(&dialog);
    achievementUser->setObjectName(QStringLiteral("achievementUsername"));
    achievementUser->setText(achievementsState_.username);
    achievements->addRow(Localization::text(QStringLiteral("Имя пользователя:")), achievementUser);
    auto* achievementPassword = new QLineEdit(&dialog);
    achievementPassword->setObjectName(QStringLiteral("achievementPassword"));
    achievementPassword->setEchoMode(QLineEdit::Password);
    achievements->addRow(Localization::text(QStringLiteral("Пароль:")), achievementPassword);
    auto* accountButtons = new QWidget(&dialog);
    auto* accountButtonsLayout = new QHBoxLayout(accountButtons);
    accountButtonsLayout->setContentsMargins(0, 0, 0, 0);
    auto* loginButton = new QPushButton(Localization::text(QStringLiteral("Войти")), accountButtons);
    auto* logoutButton = new QPushButton(Localization::text(QStringLiteral("Выйти")), accountButtons);
    logoutButton->setEnabled(achievementsState_.loggedIn);
    accountButtonsLayout->addWidget(loginButton);
    accountButtonsLayout->addWidget(logoutButton);
    accountButtonsLayout->addStretch();
    achievements->addRow(accountButtons);
    auto* accountHint = new QLabel(&dialog);
    accountHint->setWordWrap(true);
    achievements->addRow(accountHint);
    const auto updateAccountControls = [this, achievementEnabledBox,
                                        achievementUser, achievementPassword, loginButton,
                                        logoutButton, accountHint] {
        const bool active = achievementEnabledBox->isChecked();
        achievementUser->setEnabled(active);
        achievementPassword->setEnabled(active);
        loginButton->setEnabled(active);
        logoutButton->setEnabled(active && achievementsState_.loggedIn);
        accountHint->setText(active
            ? Localization::text(QStringLiteral("Вход и выход применяются сразу."))
            : Localization::text(QStringLiteral("Включите достижения для входа в аккаунт.")));
    };
    connect(achievementEnabledBox, &QCheckBox::toggled, &dialog, updateAccountControls);
    updateAccountControls();
    connect(loginButton, &QPushButton::clicked, &dialog,
            [this, achievementEnabledBox, achievementMode, achievementUser,
             achievementPassword, accountStatus, &achievementEnabledApplied,
             &achievementHardcoreApplied] {
        if (!achievementEnabledBox->isChecked()) return;
        const QString user = achievementUser->text().trimmed();
        const QString password = achievementPassword->text();
        if (user.isEmpty() || password.isEmpty()) {
            accountStatus->setText(Localization::text(QStringLiteral("Введите имя пользователя и пароль.")));
            return;
        }
        const bool hardcore = AchievementsHardcoreApproved &&
                              achievementMode->currentData().toBool();
        if (!achievementEnabledApplied || hardcore != achievementHardcoreApplied) {
            settings_.setValue(QStringLiteral("achievements/enabled"), true);
            settings_.setValue(QStringLiteral("achievements/hardcore"), hardcore);
            session_.configureAchievements(true, hardcore);
            achievementEnabledApplied = true;
            achievementHardcoreApplied = hardcore;
        }
        session_.loginAchievements(user, password);
        achievementPassword->clear();
        accountStatus->setText(Localization::text(QStringLiteral("Вход в RetroAchievements…")));
    });
    connect(logoutButton, &QPushButton::clicked, &dialog, [this, accountStatus] {
        session_.logoutAchievements();
        accountStatus->setText(Localization::text(QStringLiteral("Выход из RetroAchievements…")));
    });
    connect(&session_, &EmulationSession::achievementsChanged, &dialog,
            [accountStatus, updateAccountControls](const AchievementsState& state) {
        accountStatus->setText(state.status);
        updateAccountControls();
    });
    const QString hardcoreHelp = AchievementsHardcoreApproved
        ? Localization::text(QStringLiteral("Hardcore отключает загрузку состояния, перемотку и покадровые шаги; "
                         "включение режима перезапускает текущую игру."))
        : Localization::text(QStringLiteral("Hardcore требует одобрения Kega Refusion сервисом RetroAchievements. "
                         "Сейчас доступен Softcore."));
    auto* achievementHelp = new QLabel(Localization::text(QStringLiteral(
        "Пароль не сохраняется; после входа хранится только токен. "
        "Вход и выход выполняются сразу; остальные изменения — после «ОК». ")) + hardcoreHelp, &dialog);
    achievementHelp->setWordWrap(true);
    achievements->addRow(achievementHelp);
    auto* accountFile = new QLabel(Localization::text(QStringLiteral("Файл входа: %1")).arg(
        QDir::toNativeSeparators(QDir(dataPath_).filePath(QStringLiteral("retroachievements-account.ini")))), &dialog);
    accountFile->setTextFormat(Qt::PlainText);
    accountFile->setWordWrap(true);
    accountFile->setTextInteractionFlags(Qt::TextSelectableByMouse);
    achievements->addRow(accountFile);

    auto* clearBadges = new QPushButton(Localization::text(QStringLiteral("Очистить кэш картинок")), &dialog);
    clearBadges->setObjectName(QStringLiteral("clearAchievementPictures"));
    auto* cacheStatus = new QLabel(Localization::text(QStringLiteral(
        "Удаляются только скачанные картинки. Достижения, прогресс и вход сохраняются.")), &dialog);
    cacheStatus->setWordWrap(true);
    achievements->addRow(clearBadges);
    achievements->addRow(cacheStatus);
    connect(clearBadges, &QPushButton::clicked, &dialog, [this, clearBadges, cacheStatus] {
        clearBadges->setEnabled(false);
        cacheStatus->setText(Localization::text(QStringLiteral("Очистка картинок…")));
        achievementNetwork_->clearBadgeCache();
    });
    connect(achievementNetwork_, &AchievementNetwork::badgeCacheCleared, &dialog,
            [clearBadges, cacheStatus](bool success) {
        clearBadges->setEnabled(true);
        cacheStatus->setText(success ? Localization::text(QStringLiteral("Кэш картинок очищен."))
            : Localization::text(QStringLiteral("Не все картинки удалось удалить. Проверьте доступ к папке кэша.")));
    });

    auto* sound = addPage(Localization::text(QStringLiteral("Звук")),
        Localization::text(QStringLiteral("Устройство воспроизведения звука игры.")));
    sound->setRowWrapPolicy(QFormLayout::WrapLongRows);
    auto* settingsVolume = new QSlider(Qt::Horizontal, &dialog);
    settingsVolume->setObjectName(QStringLiteral("settingsMasterVolumeSlider"));
    settingsVolume->setRange(0, 100);
    settingsVolume->setValue(volume_);
    auto* volumeValue = new QLabel(QStringLiteral("%1%").arg(settingsVolume->value()), &dialog);
    volumeValue->setMinimumWidth(volumeValue->fontMetrics().horizontalAdvance(QStringLiteral("100%")));
    auto* settingsVolumeRow = new QHBoxLayout;
    settingsVolumeRow->addWidget(settingsVolume, 1);
    settingsVolumeRow->addWidget(volumeValue);
    sound->addRow(Localization::text(QStringLiteral("Громкость")), settingsVolumeRow);
    connect(settingsVolume, &QSlider::valueChanged, this, &MainWindow::setVolume);
    connect(this, &MainWindow::volumeChanged, settingsVolume, &QSlider::setValue);
    connect(settingsVolume, &QSlider::valueChanged, volumeValue, [volumeValue](int value) {
        volumeValue->setText(QStringLiteral("%1%").arg(value));
    });
    auto* outputDevice = new QComboBox(&dialog);
    outputDevice->setObjectName(QStringLiteral("audioOutputDevice"));
    outputDevice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    outputDevice->setMinimumContentsLength(24);
    const auto refreshOutputs = [this, outputDevice] {
        const QByteArray selectedId = outputDevice->count()
            ? outputDevice->currentData().toByteArray() : audio_->outputDeviceId();
        outputDevice->clear();
        const QAudioDevice defaultDevice = QMediaDevices::defaultAudioOutput();
        const QString defaultName = defaultDevice.isNull()
            ? Localization::text(QStringLiteral("нет устройства")) : defaultDevice.description();
        outputDevice->addItem(Localization::text(QStringLiteral("Системное по умолчанию (%1)")).arg(defaultName), QByteArray());
        const auto outputs = QMediaDevices::audioOutputs();
        bool selectedPresent = selectedId.isEmpty();
        for (const QAudioDevice& device : outputs)
            selectedPresent = selectedPresent || device.id() == selectedId;
        if (!selectedPresent)
            outputDevice->addItem(Localization::text(QStringLiteral("Недоступно — используется системное")), selectedId);
        for (const QAudioDevice& device : outputs)
            outputDevice->addItem(device.description(), device.id());
        outputDevice->setCurrentIndex(outputDevice->findData(selectedId));
    };
    connect(audio_, &AudioOutput::outputDevicesChanged, &dialog, refreshOutputs);
    refreshOutputs();
    sound->addRow(Localization::text(QStringLiteral("Устройство вывода:")), outputDevice);
    auto* outputHelp = new QLabel(Localization::text(QStringLiteral(
        "Если выбранное устройство отключено, звук временно выводится через системное. "
        "После подключения выбор восстановится.")), &dialog);
    outputHelp->setWordWrap(true);
    sound->addRow(outputHelp);
    auto* latencyProfile = new QComboBox(&dialog);
    latencyProfile->setObjectName(QStringLiteral("audioLatencyProfile"));
    latencyProfile->addItem(Localization::text(QStringLiteral("Низкая задержка")), 1);
    latencyProfile->addItem(Localization::text(QStringLiteral("Обычный")), 0);
    latencyProfile->addItem(Localization::text(QStringLiteral("Повышенная устойчивость")), 2);
    latencyProfile->setCurrentIndex(latencyProfile->findData(int(audio_->latencyProfile())));
    sound->addRow(Localization::text(QStringLiteral("Задержка звука:")), latencyProfile);
    auto* latencyHelp = new QLabel(Localization::text(QStringLiteral(
        "Применяется сразу, без перезапуска игры. Если слышен треск, выберите повышенную устойчивость. "
        "Фактическая задержка также зависит от устройства вывода.")), &dialog);
    latencyHelp->setWordWrap(true);
    sound->addRow(latencyHelp);
    connect(latencyProfile, &QComboBox::currentIndexChanged, &dialog, [this, latencyProfile] {
        setAudioLatency(latencyProfile->currentData().toInt());
    });
    auto* lowPass = new QCheckBox(Localization::text(QStringLiteral("Фильтр низких частот (Low-pass)")), &dialog);
    lowPass->setObjectName(QStringLiteral("audioLowPass"));
    lowPass->setChecked(settings_.value(QStringLiteral("audio/lowPass"), false).toBool());
    lowPass->setToolTip(Localization::text(QStringLiteral(
        "Смягчает высокие частоты, приближая звучание к аналоговому выходу Mega Drive Model 1.")));
    sound->addRow(lowPass);
    connect(lowPass, &QCheckBox::toggled, &dialog, [this](bool enabled) {
        setAudioLowPass(enabled);
    });
    auto* ym2612Core = new QComboBox(&dialog);
    ym2612Core->setObjectName(QStringLiteral("ym2612Core"));
    ym2612Core->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    ym2612Core->setMinimumContentsLength(36);
    ym2612Core->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    ym2612Core->addItem(Localization::text(QStringLiteral("MAME — быстрее")), QStringLiteral("mame"));
    ym2612Core->addItem(Localization::text(QStringLiteral("Nuked — потактовая точность, выше нагрузка на ЦП")),
        QStringLiteral("nuked"));
    const QString selectedYm2612Core = settings_.value(QStringLiteral("audio/ym2612Core"),
        QStringLiteral("mame")).toString();
    ym2612Core->setCurrentIndex(selectedYm2612Core == QLatin1String("nuked") ? 1 : 0);
    sound->addRow(Localization::text(QStringLiteral("FM-синтезатор (Mega Drive):")), ym2612Core);
    ym2612Core->setToolTip(Localization::text(QStringLiteral(
        "Применяется при следующей загрузке игры или перезапуске питания.")));
    auto* smsFmBox = new QCheckBox(Localization::text(QStringLiteral("FM-синтезатор (Master System)")), &dialog);
    smsFmBox->setObjectName(QStringLiteral("smsFmEnabled"));
    smsFmBox->setChecked(smsFmEnabled_);
    sound->addRow(smsFmBox);
    auto* dmcPcmBox = new QCheckBox(Localization::text(QStringLiteral("Выровнять музыку DMC (Firecore)")), &dialog);
    dmcPcmBox->setObjectName(QStringLiteral("firecoreDmcPcm"));
    const bool selectedDmcPcm = settings_.value(QStringLiteral("audio/firecoreDmcPcm"), true).toBool();
    dmcPcmBox->setChecked(selectedDmcPcm);
    dmcPcmBox->setToolTip(ym2612Core->toolTip());
    sound->addRow(dmcPcmBox);
    auto* smsFmHelp = new QLabel(Localization::text(QStringLiteral(
        "Применяется при следующей загрузке игры или перезапуске питания.")), &dialog);
    smsFmHelp->setWordWrap(true);
    sound->addRow(smsFmHelp);

    auto* biosPlaceholder = new QWidget(pages);
    pages->addWidget(biosPlaceholder);
    bool biosCreated = false;
    const auto createBiosPage = [this, &dialog, pages, biosPlaceholder, addPage] {
        const auto importFolder=[&dialog](const QString& title) {
#ifdef Q_OS_ANDROID
            Q_UNUSED(dialog);
            Q_UNUSED(title);
            return AndroidPad::importDirectory();
#else
            return GamepadDialogs::getExistingDirectory(&dialog,title,QDir::homePath());
#endif
        };
        auto* bios = addPage(QStringLiteral("BIOS"),
            Localization::text(QStringLiteral("BIOS Sega CD и MegaLD, дополнительные BIOS Mega Drive и 32X.")));
        const auto reportBiosImport = [&dialog](const QString& title, const QStringList& imported,
                                               const QString& error, const QString& emptyMessage) {
            QString message;
            if (!imported.isEmpty())
                message = Localization::text(QStringLiteral("Импортированы: %1")).arg(imported.join(QStringLiteral(", ")));
            if (!error.isEmpty()) {
                if (!message.isEmpty()) message += QStringLiteral("\n\n");
                GamepadDialogs::warning(&dialog, title, message + error);
            } else {
                GamepadDialogs::information(&dialog, title, message.isEmpty() ? emptyMessage : message);
            }
        };

        auto* mdGroup = new QGroupBox(QStringLiteral("Mega Drive / Genesis"), &dialog);
        auto* mdLayout = new QVBoxLayout(mdGroup);
        auto* mdHint = new QLabel(Localization::text(QStringLiteral("Выберите «Нет», чтобы пропустить заставку SEGA. Выбор применяется при следующей загрузке игры или включении питания.")), mdGroup);
        mdHint->setProperty("gamepadHelp", true);
        mdHint->setWordWrap(true);
        mdLayout->addWidget(mdHint);
        auto* mdForm = new QFormLayout;
        auto* mdStatus = new QLabel(mdGroup);
        mdStatus->setObjectName(QStringLiteral("biosMdStatus"));
        mdStatus->setProperty("gamepadHelp", true);
        auto* mdChoice = new QComboBox(mdGroup);
        mdChoice->setObjectName(QStringLiteral("biosMdChoice"));
        mdChoice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        mdChoice->setMinimumContentsLength(25);
        auto* mdRow = new QHBoxLayout;
        mdRow->addWidget(mdChoice, 1);
        mdRow->addWidget(mdStatus);
        mdForm->addRow(QStringLiteral("TMSS:"), mdRow);
        mdLayout->addLayout(mdForm);
        const auto refreshMdBios = [this, mdStatus, mdChoice] {
            const auto directory = DataFolders::path(dataPath_, QStringLiteral("bios"));
            const auto selected = MegaDriveBios::selection(dataPath_);
            const QSignalBlocker blocker(mdChoice);
            mdChoice->clear();
            mdChoice->addItem(Localization::text(QStringLiteral("Нет")), MegaDriveBios::disabled);
            mdChoice->addItem(Localization::text(QStringLiteral("Автоматически")), QString());
            for (const auto& name : MegaDriveBios::images(directory)) {
                mdChoice->addItem(name, name);
                mdChoice->setItemData(mdChoice->count() - 1, QDir::toNativeSeparators(QDir(directory).filePath(name)), Qt::ToolTipRole);
            }
            int index = mdChoice->findData(selected);
            if (index < 0) {
                mdChoice->addItem(Localization::text(QStringLiteral("Недоступен: %1")).arg(selected), selected);
                index = mdChoice->count() - 1;
            }
            mdChoice->setCurrentIndex(index);
            const auto image = MegaDriveBios::find(directory, selected);
            mdStatus->setText(image.bytes.isEmpty() ? Localization::text(QStringLiteral("Без BIOS"))
                                                    : Localization::text(QStringLiteral("Оригинальный")));
            mdStatus->setToolTip(QDir::toNativeSeparators(image.path.isEmpty() ? directory : image.path));
        };
        connect(mdChoice, qOverload<int>(&QComboBox::activated), &dialog, [this, &dialog, mdChoice, refreshMdBios] {
            QString error;
            if (!MegaDriveBios::select(dataPath_, mdChoice->currentData().toString(), error))
                GamepadDialogs::warning(&dialog, QStringLiteral("BIOS Mega Drive"), error);
            refreshMdBios();
        });
        auto* mdActions = new QHBoxLayout;
        auto* checkMd = new QPushButton(Localization::text(QStringLiteral("Проверить")), mdGroup);
        checkMd->setObjectName(QStringLiteral("checkMdBios"));
        auto* importMd = new QPushButton(Localization::text(QStringLiteral("Импортировать из папки…")), mdGroup);
        importMd->setObjectName(QStringLiteral("importMdBios"));
        mdActions->addWidget(checkMd);
        mdActions->addWidget(importMd);
        mdActions->addStretch();
        mdLayout->addLayout(mdActions);
        bios->addRow(mdGroup);
        connect(checkMd, &QPushButton::clicked, &dialog, refreshMdBios);
        connect(importMd, &QPushButton::clicked, &dialog, [this, importFolder, refreshMdBios, reportBiosImport] {
            const auto source = importFolder(Localization::text(QStringLiteral("Папка с BIOS Mega Drive")));
            if (source.isEmpty()) return;
            QString error;
            const auto imported = MegaDriveBios::importDirectory(source, dataPath_, error);
            refreshMdBios();
            reportBiosImport(QStringLiteral("BIOS Mega Drive"), imported, error,
                             Localization::text(QStringLiteral("Новые BIOS не найдены или уже установлены.")));
        });
        refreshMdBios();

        auto* cdGroup = new QGroupBox(QStringLiteral("Sega CD"), &dialog);
        auto* cdLayout = new QVBoxLayout(cdGroup);
        auto* cdForm = new QFormLayout;
        cdLayout->addLayout(cdForm);
        std::array<QLabel*, 3> cdStatusLabels{};
        std::array<QComboBox*,3> cdChoices{};
        const QStringList cdRegions{Localization::text(QStringLiteral("Япония")), Localization::text(QStringLiteral("США")),
                                    Localization::text(QStringLiteral("Европа"))};
        for (int region = 1; region <= 3; ++region) {
            auto* status = new QLabel(cdGroup);
            status->setObjectName(QStringLiteral("biosCdStatus%1").arg(region - 1));
            status->setProperty("gamepadHelp",true);
            cdStatusLabels[region - 1] = status;
            auto* choices=cdChoices[region-1]=new QComboBox(cdGroup);
            choices->setObjectName(QStringLiteral("biosCdChoice%1").arg(region-1));
            choices->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);choices->setMinimumContentsLength(25);
            auto* row=new QHBoxLayout;row->addWidget(choices,1);row->addWidget(status);
            cdForm->addRow(cdRegions[region - 1] + QLatin1Char(':'), row);
        }
        const auto refreshCdBios = [this, cdStatusLabels, cdChoices] {
            const QString directory=DataFolders::path(dataPath_,QStringLiteral("bios"));
            const auto images=SegaCdBios::images(directory);
            for (int region = 1; region <= 3; ++region) {
                QString error;
                const QString path = SegaCdBios::resolve(dataPath_, region, error);
                const bool installed = !path.isEmpty();
                auto* choices=cdChoices[region-1];QSignalBlocker blocker(choices);choices->clear();
                choices->addItem(Localization::text(QStringLiteral("Автоматически")),QString());
                for(const auto& image:images)if(image.region==region){
                    choices->addItem(image.label,QDir(directory).relativeFilePath(image.path));
                    choices->setItemData(choices->count()-1,QDir::toNativeSeparators(image.path),Qt::ToolTipRole);
                }
                const QString selected=SegaCdBios::selection(dataPath_,region);int index=choices->findData(selected);
                if(index<0){choices->addItem(Localization::text(QStringLiteral("Недоступен: %1")).arg(selected),selected);index=choices->count()-1;}
                choices->setCurrentIndex(index);
                cdStatusLabels[region - 1]->setText(installed ? Localization::text(QStringLiteral("Установлен"))
                                                            : Localization::text(QStringLiteral("Не готов")));
                cdStatusLabels[region - 1]->setToolTip(installed ? QDir::toNativeSeparators(path) : error);
            }
        };
        for(int i=0;i<3;++i)connect(cdChoices[i],qOverload<int>(&QComboBox::activated),&dialog,[this,&dialog,choice=cdChoices[i],region=i+1,refreshCdBios]{
            QString error;if(!SegaCdBios::select(dataPath_,region,choice->currentData().toString(),error))GamepadDialogs::warning(&dialog,QStringLiteral("BIOS Sega CD"),error);
            refreshCdBios();
        });
        auto* cdHint=new QLabel(Localization::text(QStringLiteral("Выбор применяется при следующей загрузке игры или включении питания.")),cdGroup);cdHint->setWordWrap(true);cdLayout->addWidget(cdHint);
        auto* cdActions = new QHBoxLayout;
        auto* checkCd = new QPushButton(Localization::text(QStringLiteral("Проверить")), cdGroup);
        checkCd->setObjectName(QStringLiteral("checkCdBios"));
        cdActions->addWidget(checkCd);
        auto* importCd = new QPushButton(Localization::text(QStringLiteral("Импортировать из папки…")), cdGroup);
        importCd->setObjectName(QStringLiteral("importCdBios"));
        cdActions->addWidget(importCd);
        cdActions->addStretch();
        cdLayout->addLayout(cdActions);
        bios->addRow(cdGroup);
        connect(checkCd, &QPushButton::clicked, &dialog, refreshCdBios);
        connect(importCd, &QPushButton::clicked, &dialog,
                [this, importFolder, refreshCdBios, reportBiosImport] {
            const QString source = importFolder(Localization::text(QStringLiteral("Папка с BIOS Sega CD")));
            if (source.isEmpty()) return;
            QString error;
            const QStringList imported = SegaCdBios::importDirectory(source, dataPath_, error);
            refreshCdBios();
            reportBiosImport(QStringLiteral("BIOS Sega CD"), imported, error,
                             Localization::text(QStringLiteral("Новые BIOS не найдены.")));
        });
        auto* ldGroup = new QGroupBox(QStringLiteral("MegaLD"), &dialog);
        auto* ldLayout = new QVBoxLayout(ldGroup);
        auto* ldHint = new QLabel(Localization::text(QStringLiteral(
            "Для MegaLD нужен BIOS Sega LaserActive PAC-S своего региона: PAC-S1 Japan v1.02 или PAC-S10 USA v1.04. BIOS Sega CD и NEC PAC-N не подходят.")), ldGroup);
        ldHint->setProperty("gamepadHelp",true);ldHint->setWordWrap(true); ldLayout->addWidget(ldHint);
        auto* ldForm = new QFormLayout;
        std::array<QLabel*,2> ldStatusLabels{};
        const QStringList ldLabels{Localization::text(QStringLiteral("Япония")),Localization::text(QStringLiteral("США"))};
        for (int i=0; i<2; ++i) {
            auto* status = new QLabel(ldGroup); status->setObjectName(QStringLiteral("biosLdStatus%1").arg(i));
            ldStatusLabels[i]=status; ldForm->addRow(ldLabels[i]+QLatin1Char(':'),status);
        }
        ldLayout->addLayout(ldForm);
        const auto refreshLdBios = [this,ldStatusLabels] {
            for (int i=0; i<2; ++i) {
                QString error; const auto path=SegaLdBios::resolve(dataPath_,i+1,error);
                ldStatusLabels[i]->setText(path.isEmpty()?Localization::text(QStringLiteral("Не установлен"))
                                                       :Localization::text(QStringLiteral("Установлен")));
                ldStatusLabels[i]->setToolTip(path.isEmpty()?error:QDir::toNativeSeparators(path));
            }
        };
        auto* ldActions = new QHBoxLayout;
        auto* checkLd = new QPushButton(Localization::text(QStringLiteral("Проверить")),ldGroup);
        checkLd->setObjectName(QStringLiteral("checkLdBios")); ldActions->addWidget(checkLd);
        auto* importLd = new QPushButton(Localization::text(QStringLiteral("Импортировать из папки…")),ldGroup);
        importLd->setObjectName(QStringLiteral("importLdBios")); ldActions->addWidget(importLd); ldActions->addStretch();
        ldLayout->addLayout(ldActions); bios->addRow(ldGroup);
        connect(checkLd,&QPushButton::clicked,&dialog,refreshLdBios);
        connect(importLd,&QPushButton::clicked,&dialog,[this, importFolder,refreshLdBios,reportBiosImport] {
            const auto source=importFolder(Localization::text(QStringLiteral("Папка с BIOS MegaLD")));
            if (source.isEmpty()) return;
            QString error; const auto imported=SegaLdBios::importDirectory(source,dataPath_,error);
            refreshLdBios();
            reportBiosImport(QStringLiteral("BIOS MegaLD"),imported,error,
                             Localization::text(QStringLiteral("Новые BIOS не найдены или уже установлены.")));
        });
        auto* x32Group = new QGroupBox(QStringLiteral("32X"), &dialog);
        auto* x32Layout = new QVBoxLayout(x32Group);
        auto* x32Hint = new QLabel(Localization::text(QStringLiteral("32X использует оригинальный BIOS для каждой установленной части (68000, Master SH2, Slave SH2), "
            "а для отсутствующих частей — встроенный. Для CD32X также требуется BIOS Sega CD соответствующего региона.")), x32Group);
        x32Hint->setProperty("gamepadHelp",true);x32Hint->setWordWrap(true);
        x32Layout->addWidget(x32Hint);
        auto* x32Form = new QFormLayout;
        x32Layout->addLayout(x32Form);
        constexpr std::array<Sega32xBios::Piece, 3> pieces{{Sega32xBios::Piece::M68k,
            Sega32xBios::Piece::MasterSh2, Sega32xBios::Piece::SlaveSh2}};
        const QStringList labels{QStringLiteral("68000"), QStringLiteral("Master SH2"),
                                 QStringLiteral("Slave SH2")};
        std::array<QLabel*, 3> x32StatusLabels{};
        for (int i = 0; i < 3; ++i) {
            auto* status = new QLabel(x32Group);
            status->setObjectName(QStringLiteral("bios32xStatus%1").arg(i));
            x32StatusLabels[i] = status;
            x32Form->addRow(labels[i] + QLatin1Char(':'), status);
        }
        const auto refresh32xBios = [this, pieces, x32StatusLabels] {
            for (int i = 0; i < 3; ++i) {
                QString error;
                const QString path = Sega32xBios::resolve(dataPath_, pieces[i], error);
                const bool installed = !path.isEmpty();
                x32StatusLabels[i]->setText(installed ? Localization::text(QStringLiteral("Оригинальный"))
                                                   : Localization::text(QStringLiteral("Встроенный")));
                x32StatusLabels[i]->setToolTip(installed ? QDir::toNativeSeparators(path) : error);
            }
        };
        auto* x32Actions = new QHBoxLayout;
        auto* check32x = new QPushButton(Localization::text(QStringLiteral("Проверить")), x32Group);
        check32x->setObjectName(QStringLiteral("check32xBios"));
        x32Actions->addWidget(check32x);
        auto* import32x = new QPushButton(Localization::text(QStringLiteral("Импортировать из папки…")), x32Group);
        import32x->setObjectName(QStringLiteral("import32xBios"));
        x32Actions->addWidget(import32x);
        x32Actions->addStretch();
        x32Layout->addLayout(x32Actions);
        bios->addRow(x32Group);
        connect(check32x, &QPushButton::clicked, &dialog, refresh32xBios);
        connect(import32x, &QPushButton::clicked, &dialog,
                [this, importFolder, refresh32xBios, reportBiosImport] {
            const QString source = importFolder(Localization::text(QStringLiteral("Папка с BIOS 32X")));
            if (source.isEmpty()) return;
            QString error;
            const QStringList imported = Sega32xBios::importDirectory(source, dataPath_, error);
            refresh32xBios();
            reportBiosImport(QStringLiteral("BIOS 32X"), imported, error,
                             Localization::text(QStringLiteral("Новые BIOS не найдены или уже установлены.")));
        });
        auto* biosHelp = new QLabel(Localization::text(QStringLiteral(
            "Импорт начнётся сразу после выбора папки. Существующие BIOS не заменяются; "
            "«Отмена» не удалит импортированные файлы. Новые BIOS используются при следующем запуске игры.")),
            &dialog);
        biosHelp->setWordWrap(true);
        biosHelp->setProperty("gamepadHelp",true);
        bios->addRow(biosHelp);
        auto* biosPage = pages->widget(pages->count() - 1);
        pages->removeWidget(biosPage);
        pages->removeWidget(biosPlaceholder);
        delete biosPlaceholder;
        auto* biosViewport = new QScrollArea(pages);
        biosViewport->setWidgetResizable(true);
        biosViewport->setFrameShape(QFrame::NoFrame);
        biosViewport->setWidget(biosPage);
        pages->insertWidget(kBiosSettingsPage, biosViewport);

        refreshCdBios();
        refreshLdBios();
        refresh32xBios();
    };

    auto* controlsViewport = new QScrollArea(pages);
    controlsViewport->setObjectName(QStringLiteral("controlsPageViewport"));
    controlsViewport->setWidgetResizable(true);
    controlsViewport->setFrameShape(QFrame::NoFrame);
    pages->addWidget(controlsViewport);
    auto* netplaySettings = new NetplaySettingsPage(pages);
    netplaySettings->setNickname(netplay_->nickname());
    netplaySettings->setBannedPeers(netplay_->bannedPeers());
    connect(netplaySettings, &NetplaySettingsPage::unbanRequested, &dialog,
            [this, netplaySettings](const QString& fingerprint) {
        netplay_->unban(fingerprint);
        netplaySettings->setBannedPeers(netplay_->bannedPeers());
    });
    pages->addWidget(netplaySettings);

    auto* folders = addPage(Localization::text(QStringLiteral("Папки")),
        Localization::text(QStringLiteral(
            "Относительные пути отсчитываются от папки settings.ini. Полные пути сохраняются отдельно для Windows и Linux. "
            "При нажатии «ОК» недостающие папки будут созданы. Уже сохранённые файлы останутся на месте.")));
    folders->setHorizontalSpacing(12);
    folders->setVerticalSpacing(10);
    auto* foldersViewport = qobject_cast<QScrollArea*>(pages->widget(kFoldersSettingsPage));
    foldersViewport->setObjectName(QStringLiteral("foldersPageViewport"));
    const QMap<QString, QString> folderLabels{
        {QStringLiteral("bios"), QStringLiteral("BIOS")},
        {QStringLiteral("library-media"), Localization::text(QStringLiteral("Обложки и описания"))},
        {QStringLiteral("pico-pages"), Localization::text(QStringLiteral("Страницы Pico"))},
        {QStringLiteral("pico-zones"), Localization::text(QStringLiteral("Зоны Pico"))},
        {QStringLiteral("cheats"), Localization::text(QStringLiteral("Читы"))},
        {QStringLiteral("movies"), Localization::text(QStringLiteral("Записи ввода"))},
        {QStringLiteral("patches"), Localization::text(QStringLiteral("Патчи"))},
        {QStringLiteral("saves"), Localization::text(QStringLiteral("Память игр"))},
        {QStringLiteral("screenshots"), Localization::text(QStringLiteral("Скриншоты"))},
        {QStringLiteral("scripts"), Localization::text(QStringLiteral("Скрипты"))},
        {QStringLiteral("shaders"), Localization::text(QStringLiteral("Шейдеры"))},
        {QStringLiteral("states"), Localization::text(QStringLiteral("Быстрые сохранения"))},
        {QStringLiteral("videos"), Localization::text(QStringLiteral("Видео"))}};
    QMap<QString, QLineEdit*> folderEdits;
    QMap<QString, QLabel*> folderErrors;
    QMap<QString, QString> initialFolders;
    auto* folderSaveError = new QLabel(&dialog);
    folderSaveError->setObjectName(QStringLiteral("folderSaveError"));
    folderSaveError->setWordWrap(true);
    const QColor folderErrorColor = dialog.palette().color(QPalette::Window).lightness() < 128
        ? QColor("#f08c82") : QColor("#a43028");
    folderSaveError->setStyleSheet(QStringLiteral("color: %1;").arg(folderErrorColor.name()));
    folderSaveError->hide();
    for (const QString& category : DataFolders::categories()) {
        // These pickers apply immediately on the gamepad Packs page.
        if (gamepadMenuVisible_ && (category=="library-media" || category=="pico-pages" || category=="pico-zones")) continue;
        const QString configuredPath = DataFolders::configuredPath(dataPath_, category);
        const QString currentPath = DataFolders::path(dataPath_, category);
        const QString defaultPath = DataFolders::defaultPath(dataPath_, category);
        initialFolders.insert(category, QDir::cleanPath(QDir::fromNativeSeparators(configuredPath)));
        auto* field = new QWidget(&dialog);
        auto* fieldLayout = new QVBoxLayout(field);
        fieldLayout->setContentsMargins(0, 0, 0, 0);
        fieldLayout->setSpacing(4);
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        auto* edit = new QLineEdit(QDir::toNativeSeparators(configuredPath), field);
        edit->setObjectName(QStringLiteral("folderPath_%1").arg(category));
        edit->setAccessibleName(folderLabels.value(category));
        edit->setMinimumWidth(80);
        const QString defaultSetting = QDir::toNativeSeparators(DataFolders::defaultSetting(dataPath_, category));
        edit->setPlaceholderText(defaultSetting);
        edit->setToolTip(QDir::toNativeSeparators(currentPath));
        row->addWidget(edit, 1);
        auto* browse = new QPushButton(field);
        browse->setObjectName(QStringLiteral("browseFolder_%1").arg(category));
        browse->setIcon(dialog.style()->standardIcon(QStyle::SP_DirOpenIcon));
        browse->setFixedWidth(32);
        browse->setToolTip(Localization::text(QStringLiteral("Выбрать папку…")));
        browse->setAccessibleName(browse->toolTip());
        row->addWidget(browse);
        auto* reset = new QPushButton(field);
        reset->setObjectName(QStringLiteral("defaultFolder_%1").arg(category));
        reset->setIcon(dialog.style()->standardIcon(QStyle::SP_DialogResetButton));
        reset->setFixedWidth(32);
        reset->setToolTip(Localization::text(QStringLiteral("Папка по умолчанию: %1"))
                              .arg(QDir::toNativeSeparators(defaultPath)));
        reset->setAccessibleName(Localization::text(QStringLiteral("По умолчанию")));
        row->addWidget(reset);
        fieldLayout->addLayout(row);
        auto* error = new QLabel(field);
        error->setObjectName(QStringLiteral("folderError_%1").arg(category));
        error->setWordWrap(true);
        error->setStyleSheet(folderSaveError->styleSheet());
        error->hide();
        fieldLayout->addWidget(error);
        folderEdits.insert(category, edit);
        folderErrors.insert(category, error);
        folders->addRow(folderLabels.value(category) + QLatin1Char(':'), field);
        connect(edit, &QLineEdit::textChanged, &dialog, [edit, error, folderSaveError](const QString& text) {
            edit->setToolTip(text);
            error->clear();
            error->hide();
            folderSaveError->clear();
            folderSaveError->hide();
        });
        connect(reset, &QPushButton::clicked, &dialog, [edit, defaultSetting] {
            edit->setText(defaultSetting);
        });
        connect(browse, &QPushButton::clicked, &dialog,
                [this, &dialog, edit, defaultPath, label = folderLabels.value(category)] {
            const QString value = QDir::fromNativeSeparators(edit->text().trimmed());
            const QString path = GamepadDialogs::getExistingDirectory(&dialog,
                Localization::text(QStringLiteral("Папка: %1")).arg(label),
                value.isEmpty() ? defaultPath : QDir(dataPath_).absoluteFilePath(value));
            if (!path.isEmpty()) edit->setText(QDir::toNativeSeparators(path));
        });
    }
    folders->addRow(folderSaveError);
    auto* controlsError = new QLabel(&dialog);
    controlsError->setObjectName(QStringLiteral("settingsValidationError"));
    controlsError->setWordWrap(true);
    controlsError->setStyleSheet(QStringLiteral("color: #f08c82;"));
    controlsError->hide();
    ControlsPage* controls = nullptr;
    auto* packsPlaceholder=new QWidget(pages);
    pages->addWidget(packsPlaceholder);
    PacksSettingsPage* packsPage=nullptr;
    connect(navigation, &QListWidget::currentRowChanged, &dialog,
            [this, pages, controlsViewport, controlsError, &controls, &biosCreated, createBiosPage, packsPlaceholder, &packsPage](int row) {
        if (pages->currentIndex() == kControlsSettingsPage && row != kControlsSettingsPage && controls) {
            controls->cancelCapture();
            controlsError->clear();
        }
        if (row == kBiosSettingsPage && !biosCreated) {
            createBiosPage();
            biosCreated = true;
        }
        if(row==kPacksSettingsPage&&!packsPage){
            packsPage=new PacksSettingsPage(*gamepadMenu_->library()->catalog(),settings_,
                DataFolders::path(dataPath_,QStringLiteral("library-media")),DataFolders::path(dataPath_,QStringLiteral("pico-pages")),DataFolders::path(dataPath_,QStringLiteral("pico-zones")),pages);
            connect(packsPage,&PacksSettingsPage::picoPacksChanged,packsPage,[this]{if(picoWindows_)picoWindows_->reloadPacks();});
            connect(packsPage,&PacksSettingsPage::folderRequested,packsPage,[this,page=packsPage](const QString& category,const QString& path){
                QString error;
                if(!DataFolders::save(dataPath_,{{category,path}},error)){
                    GamepadDialogs::warning(page,Localization::text(QStringLiteral("Паки")),error);
                    return;
                }
                const auto folder=DataFolders::path(dataPath_,category);
                if(category=="library-media")gamepadMenu_->library()->setMediaRoot(folder);
                page->setFolder(category,folder);
            });
            pages->removeWidget(packsPlaceholder);delete packsPlaceholder;pages->insertWidget(kPacksSettingsPage,packsPage);
        }
        if (row == kControlsSettingsPage && !controls) {
            controls = new ControlsPage(*input_, controlsViewport);
            controls->setExternalFeedback(true);
            const auto profile = session_.hasGame() ? activeInputProfile_ : ConsoleProfile::MegaDrive;
            auto& state = controlsViewStates_[size_t(profile)];
            state.profile = int(profile);
            controls->setViewState(state);
            connect(controls, &ControlsPage::feedbackChanged, controlsError,
                    [controlsError, pages](const QString& message, bool error) {
                const bool dark = controlsError->palette().color(QPalette::Window).lightness() < 128;
                const QColor color = error ? (dark ? QColor("#f08c82") : QColor("#a43028"))
                                           : (dark ? QColor("#70d993") : QColor("#18783c"));
                controlsError->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(color.name()));
                controlsError->setText(message);
                controlsError->setVisible(pages->currentIndex() == kControlsSettingsPage && !message.isEmpty());
            });
            controls->setTopologyLocked(movieMode_ != 0 || moviePending_ || session_.networkClient() || session_.networkLinkCable());
            controlsViewport->setWidget(controls);
        }
        pages->setCurrentIndex(row);
        controlsError->setVisible(row == kControlsSettingsPage && !controlsError->text().isEmpty());
    });
    navigation->setCurrentRow(qBound(0, initialPage < 0 ? settingsPage_ : initialPage, pages->count()-1));
    layout->addWidget(controlsError);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->setObjectName(QStringLiteral("settingsButtons"));
    buttons->button(QDialogButtonBox::Ok)->setText(Localization::text(QStringLiteral("ОК")));
    buttons->button(QDialogButtonBox::Cancel)->setText(Localization::text(QStringLiteral("Отмена")));
    connect(buttons, &QDialogButtonBox::accepted, &dialog,
            [this, &dialog, navigation, &controls, folderEdits, folderErrors, initialFolders,
             foldersViewport, folderSaveError] {
        // Validate before creating folders or committing any settings drafts.
        if (controls && !controls->validate()) {
            navigation->setCurrentRow(kControlsSettingsPage);
            return;
        }
        QMap<QString, QString> changedFolders;
        for (auto it = folderEdits.cbegin(); it != folderEdits.cend(); ++it) {
            const QString value = QDir::fromNativeSeparators(it.value()->text().trimmed());
            const QString effective = QDir::cleanPath(value.isEmpty()
                ? DataFolders::defaultSetting(dataPath_, it.key()) : value);
            if (effective != initialFolders.value(it.key())) changedFolders.insert(it.key(), value);
            folderErrors.value(it.key())->clear();
            folderErrors.value(it.key())->hide();
        }
        folderSaveError->clear();
        folderSaveError->hide();
        if (!changedFolders.isEmpty()) {
            QString error, failedCategory;
            if (!DataFolders::save(dataPath_, changedFolders, error, &failedCategory)) {
                navigation->setCurrentRow(kFoldersSettingsPage);
                auto* label = folderErrors.value(failedCategory, folderSaveError);
                label->setText(error);
                label->show();
                if (auto* edit = folderEdits.value(failedCategory)) edit->setFocus();
                QTimer::singleShot(0, foldersViewport, [foldersViewport, label] {
                    foldersViewport->ensureWidgetVisible(label);
                });
                return;
            }
        }
        if(changedFolders.contains("library-media"))gamepadMenu_->library()->setMediaRoot(DataFolders::path(dataPath_,QStringLiteral("library-media")));
        if(picoWindows_ && (changedFolders.contains("pico-pages") || changedFolders.contains("pico-zones")))picoWindows_->reloadPacks();
        if (controls) controls->apply(); // The validated drafts cannot change within this callback.
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, [&dialog, &controls] {
        if (controls) controls->cancelCapture();
        dialog.reject();
    });
    layout->addWidget(buttons);

    const int result = gamepadMenuVisible_ ? GamepadForm::exec(*gamepadMenu_,dialog,navigation,pages,{kControlsSettingsPage}) : dialog.exec();
    settingsPage_ = navigation->currentRow();
    if (controls) {
        const auto state = controls->viewState();
        controlsViewStates_[size_t(state.profile)] = state;
    }
    if (result == QDialog::Accepted) {
        settings_.setValue(QStringLiteral("ui/startInGamepadMode"), startupGamepad->isChecked());
        setGamepadTheme(gamepadTheme->currentIndex());
#ifndef Q_OS_ANDROID
        if (startupUpdates->isChecked() != checkUpdatesOnStartup) {
            settings_.setValue(QStringLiteral("updates/checkOnStartup"), startupUpdates->isChecked());
            if (updateDialog_) updateDialog_->setCheckOnStartup(startupUpdates->isChecked());
        }
#endif
        const QString selectedNickname = netplaySettings->nickname();
        if (!selectedNickname.isEmpty() && selectedNickname != netplay_->nickname())
            netplay_->setNickname(selectedNickname);
        if ((screenshotFormat->currentIndex() == 1) != jpeg)
            settings_.setValue(QStringLiteral("screenshot/format"), screenshotFormat->currentData());
        osdAction_->setChecked(showOsd->isChecked());
#ifndef Q_OS_ANDROID
        if (hideCursor->isChecked() != hideIdleCursor)
            settings_.setValue(QStringLiteral("view/hideIdleCursor"), hideCursor->isChecked());
        if (cursorDelay->value() != cursorIdleSeconds)
            settings_.setValue(QStringLiteral("view/cursorIdleSeconds"), cursorDelay->value());
        view_->setCursorIdleTimeout(hideCursor->isChecked() ? cursorDelay->value() : 0);
#endif
        if (language->currentData().toString() != selectedLanguage)
            settings_.setValue(QStringLiteral("ui/language"), language->currentData());
        if (cdAttachment->isEnabled() && x32Attachment->isEnabled()) {
            const ExpansionMode selectedCd = expansionModeFromValue(cdAttachment->currentData().toString());
            const ExpansionMode selected32x = expansionModeFromValue(x32Attachment->currentData().toString());
            if (selectedCd != cdMode || selected32x != x32Mode) {
                settings_.setValue(QStringLiteral("emulation/cdMode"), expansionModeValue(selectedCd));
                settings_.setValue(QStringLiteral("emulation/x32Mode"), expansionModeValue(selected32x));
                session_.setExpansionDevices(selectedCd, selected32x);
            }
        }
        if (cd32xRamCart->isEnabled()) {
            const auto selectedCart = cd32xRamCartFromMiB(cd32xRamCart->currentData().toInt());
            if (selectedCart != ramCart) {
                settings_.setValue(QStringLiteral("emulation/cd32xRamCartMiB"), int(selectedCart));
                session_.setCd32xRamCart(selectedCart);
            }
        }
        const bool selectedAchievements = achievementEnabledBox->isChecked();
        const bool selectedHardcore = achievementMode->currentData().toBool();
        if (selectedAchievements != achievementEnabledApplied ||
            selectedHardcore != achievementHardcoreApplied) {
            settings_.setValue(QStringLiteral("achievements/enabled"), selectedAchievements);
            settings_.setValue(QStringLiteral("achievements/hardcore"), selectedHardcore);
            session_.configureAchievements(selectedAchievements, selectedHardcore);
        }
        if (achievementToasts->isChecked() != achievementNotifications_) {
            achievementNotifications_ = achievementToasts->isChecked();
            settings_.setValue(QStringLiteral("achievements/notifications"), achievementNotifications_);
            if (!achievementNotifications_) view_->clearAchievementNotices();
        }
        if (hideAvailability->isChecked() != hideAchievementAvailability_) {
            hideAchievementAvailability_ = hideAvailability->isChecked();
            settings_.setValue(QStringLiteral("achievements/hideAvailabilityNotices"), hideAchievementAvailability_);
        }
        if (achievementSound->isChecked() != achievementSound_) {
            achievementSound_ = achievementSound->isChecked();
            settings_.setValue(QStringLiteral("achievements/sound"), achievementSound_);
        }
        if (achievementPosition->position() != achievementPosition_) {
            achievementPosition_ = achievementPosition->position();
            settings_.setValue(QStringLiteral("achievements/position"), achievementPosition_);
            view_->setAchievementPosition(achievementPosition_);
        }
        const QString selectedCounterUnit = recordingCounterUnit->currentData().toString();
        if (selectedCounterUnit != counterUnit) {
            settings_.setValue(QStringLiteral("recording/counterUnit"), selectedCounterUnit);
            view_->setMovieCounterAsTime(selectedCounterUnit == QLatin1String("time"));
        }
        const int selectedSpeed = speed->currentData().toInt();
        if (selectedSpeed != fastForwardFactor_) {
            fastForwardFactor_ = selectedSpeed;
            settings_.setValue(QStringLiteral("emulation/fastForwardFactor"), selectedSpeed);
            session_.setFastForwardFactor(selectedSpeed);
            view_->setFastForwardFactor(selectedSpeed);
        }
        if (patches->isChecked() != applyPatches) {
            settings_.setValue(QStringLiteral("emulation/autoApplyPatches"), patches->isChecked());
            session_.setAutoApplyPatches(patches->isChecked());
        }
        if (checksum->isEnabled() && checksum->isChecked() != fixChecksum) {
            settings_.setValue(QStringLiteral("emulation/autoFixChecksum"), checksum->isChecked());
            session_.setAutoFixChecksum(checksum->isChecked());
        }
        const bool selectedFastCd = cdLoading->currentData().toBool();
        if (cdLoading->isEnabled() && selectedFastCd != fastCd) {
            settings_.setValue(QStringLiteral("emulation/fastCdLoading"), selectedFastCd);
            session_.setFastCdLoading(selectedFastCd);
        }
        if (cdBackup->isChecked() != perGameCdBackup) {
            settings_.setValue(QStringLiteral("emulation/perGameCdBackup"), cdBackup->isChecked());
            session_.setPerGameCdBackup(cdBackup->isChecked());
        }
        const bool selectedNoSpriteLimit = spriteLimit->currentData().toBool();
        if (spriteLimit->isEnabled() && selectedNoSpriteLimit != noSpriteLimit) {
            settings_.setValue(QStringLiteral("emulation/removeSpriteLimit"), selectedNoSpriteLimit);
            session_.setRemoveSpriteLimit(selectedNoSpriteLimit);
        }
        if (recordHistory->isChecked() != rewindEnabled_) {
            rewindEnabled_ = recordHistory->isChecked();
            settings_.setValue(QStringLiteral("emulation/rewindEnabled"), rewindEnabled_);
            session_.setRewindEnabled(rewindEnabled_);
            if (!rewindEnabled_) {
                rewindHeld_ = rewindPadHeld_ = false;
                rewindAction_->setChecked(false);
            }
            rewindAction_->setEnabled(session_.hasGame() && rewindEnabled_ && !achievementsHardcore_);
            updateRewind();
        }
        if (rewindAudio->isChecked() != settings_.value(QStringLiteral("emulation/rewindAudio"), true).toBool()) {
            settings_.setValue(QStringLiteral("emulation/rewindAudio"), rewindAudio->isChecked());
            session_.setRewindAudioEnabled(rewindAudio->isChecked());
        }
        if (rewindMemory->value() != memoryMiB) {
            settings_.setValue(QStringLiteral("emulation/rewindMemoryMiB"), rewindMemory->value());
#ifdef Q_OS_ANDROID
            session_.setRewindMemoryMiB(androidResources_.rewindMiB(rewindMemory->value()));
#else
            session_.setRewindMemoryMiB(rewindMemory->value());
#endif
        }
        const bool selectedRewindAccelerate = rewindSpeedMode->currentData().toBool();
        const int selectedRewindFixedFactor = rewindFixedSpeed->currentData().toInt();
        if (selectedRewindAccelerate != rewindAccelerate_ ||
            selectedRewindFixedFactor != rewindFixedFactor_) {
            rewindAccelerate_ = selectedRewindAccelerate;
            rewindFixedFactor_ = selectedRewindFixedFactor;
            settings_.setValue(QStringLiteral("emulation/rewindSpeedMode"),
                rewindAccelerate_ ? QStringLiteral("accelerating") : QStringLiteral("fixed"));
            settings_.setValue(QStringLiteral("emulation/rewindFixedFactor"), rewindFixedFactor_);
            session_.setRewindSpeed(rewindAccelerate_, rewindFixedFactor_);
        }
        if (dmcPcmBox->isChecked() != selectedDmcPcm) {
            settings_.setValue(QStringLiteral("audio/firecoreDmcPcm"), dmcPcmBox->isChecked());
            session_.setFirecoreDmcPcm(dmcPcmBox->isChecked());
        }
        setSmsFmEnabled(smsFmBox->isChecked());
        const QString ym2612Choice = ym2612Core->currentData().toString();
        if (ym2612Choice != selectedYm2612Core) {
            settings_.setValue(QStringLiteral("audio/ym2612Core"), ym2612Choice);
            session_.setNukedYm2612(ym2612Choice == QLatin1String("nuked"));
        }
        const QByteArray selectedOutputId = outputDevice->currentData().toByteArray();
        if (selectedOutputId != audio_->outputDeviceId()) {
            audio_->setOutputDeviceId(selectedOutputId);
            settings_.setValue(QStringLiteral("audio/outputDeviceId"), selectedOutputId);
        }
    }
    restoreInputFocus();
    updateMovieActions();
    updateInputEnabled();
}

void MainWindow::setSmsFmEnabled(bool enabled) {
    if (smsFmEnabled_ == enabled) return;
    smsFmEnabled_ = enabled;
    settings_.setValue(QStringLiteral("audio/smsFmEnabled"), enabled);
    const QSignalBlocker blocker(smsFmAction_);
    smsFmAction_->setChecked(enabled);
    session_.setSmsFmEnabled(enabled);
}

void MainWindow::showAchievements() {
    releaseInput();
    AchievementsDialog dialog(this);
    dialog.setState(achievementsState_);
    connect(&session_, &EmulationSession::achievementsChanged,
            &dialog, &AchievementsDialog::setState);
    connect(&dialog, &AchievementsDialog::badgeRequested,
            achievementNetwork_, &AchievementNetwork::requestBadge);
    connect(achievementNetwork_, &AchievementNetwork::badgeReady,
            &dialog, &AchievementsDialog::setBadge);
    connect(achievementNetwork_, &AchievementNetwork::badgeCacheCleared,
            &dialog, [&dialog](bool) { dialog.clearBadgeImages(); });
    session_.requestAchievements();
    if(gamepadMenuVisible_)GamepadForm::exec(*gamepadMenu_,dialog);else dialog.exec();
    restoreInputFocus();
    updateInputEnabled();
}

void MainWindow::editCheats() {
    if (!session_.hasGame() || loading_ || !cheatsSupported_ || achievementsHardcore_) return;
    releaseInput();
    CheatsDialog dialog(cheats_, cheatPlatform_, currentGameName_, this,
                        DataFolders::path(dataPath_, QStringLiteral("cheats")));
    dialog.openFile=[](QWidget* parent,const QString& title,const QString& directory,const QString& filter){return GamepadDialogs::getOpenFileName(parent,title,directory,filter);};
    dialog.saveFile=[](QWidget* parent,const QString& title,const QString& directory,const QString& filter){return GamepadDialogs::getSaveFileName(parent,title,directory,filter);};
    if ((gamepadMenuVisible_?GamepadForm::exec(*gamepadMenu_,dialog):dialog.exec()) == QDialog::Accepted && dialog.cheats() != cheats_)
        session_.setCheats(dialog.cheats());
    restoreInputFocus();
    updateInputEnabled();
}

void MainWindow::showCheatSearch() {
    if (!cheatSearchAction_->isEnabled()) return;
    releaseInput();
    if (!cheatSearchDialog_) {
        auto* dialog=new CheatSearchDialog(this);
        cheatSearchDialog_=dialog;
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        connect(dialog,&CheatSearchDialog::searchRequested,&session_,&EmulationSession::searchCheats);
        connect(dialog,&CheatSearchDialog::clearRequested,&session_,&EmulationSession::clearCheatSearch);
        connect(&session_,&EmulationSession::cheatSearchResults,dialog,&CheatSearchDialog::setResults);
        connect(dialog,&CheatSearchDialog::watchRequested,this,[this](const DebugWatchEntry& entry) {
            if (!debugWatchAction_->isEnabled() || !session_.hasGame()) return;
            ensureDebugWatch();
            debugWatchDialog_->addWatch(entry);
            showDebugWatch();
        });
        connect(&session_,&EmulationSession::cheatsChanged,dialog,
            [dialog](const CheatList& entries,int,bool,const QString&) { dialog->setCheats(entries); });
        connect(&session_,&EmulationSession::errorOccurred,dialog,&CheatSearchDialog::setSaveError);
        connect(dialog,&CheatSearchDialog::saveRequested,this,[this,dialog](const CheatEntry& entry) {
            if (!cheatsAction_->isEnabled()) return;
            auto entries=cheats_;
            auto existing=std::find_if(entries.begin(),entries.end(),[&](const CheatEntry& item) { return item.code==entry.code; });
            if (existing==entries.end()) entries.append(entry); else *existing=entry;
            CheatList normalized; QString error;
            if (!Cheats::normalize(entries,cheatPlatform_,normalized,error)) {
                dialog->setSaveError(error); return;
            }
            // Keep consecutive manual additions together until the worker confirms the list.
            cheats_=normalized;
            session_.setCheats(normalized);
        });
        connect(&session_,&EmulationSession::gameLoaded,dialog,[dialog] { dialog->resetSearch(); });
        connect(&session_,&EmulationSession::gameClosed,dialog,&QWidget::close);
    }
    cheatSearchDialog_->show(); cheatSearchDialog_->raise(); cheatSearchDialog_->activateWindow();
}

void MainWindow::deliverMouseMotion(unsigned player, double dx, double dy) {
    const bool picoMouse=player==0 && picoWindows_ && picoWindows_->hasMouse();
    if (player >= MaxGunPlayers || (!picoMouse && (!input_->isConnected(player) ||
        !isRelativeController(input_->controllerType(player)))) ||
        !std::isfinite(dx) || !std::isfinite(dy)) return;
    const QPointF total = mouseMotionRemainder_[player] + QPointF(dx, dy);
    const double boundedX = std::clamp(total.x(), -32767.999, 32767.999);
    const double boundedY = std::clamp(total.y(), -32767.999, 32767.999);
    const int wholeX = int(std::trunc(boundedX));
    const int wholeY = int(std::trunc(boundedY));
    mouseMotionRemainder_[player] = QPointF(boundedX - wholeX, boundedY - wholeY);
    if (wholeX || wholeY) session_.addMouseMotion(player, wholeX, wholeY);
}

void MainWindow::resetAnalogMotion() {
    view_->releaseMouseCapture();
    mouseMotionRemainder_.fill(QPointF());
    session_.clearMouseMotion();
    view_->resetAnalogPointer();
}

void MainWindow::updateGunAim(unsigned player, QPointF position, bool offscreen) {
    if (player >= MaxGunPlayers || !input_->isConnected(player) ||
        !isLightgun(input_->controllerType(player))) return;
    offscreen = offscreen || position.x() < 0 || position.x() > 1 || position.y() < 0 || position.y() > 1;
    position.setX(qBound(0.0,position.x(),1.0));
    position.setY(qBound(0.0,position.y(),1.0));
    gunAims_[player] = position;
    gunAimOffscreen_[player] = offscreen;
    const QRectF active = view_->inputViewport();
    offscreen = offscreen || !active.contains(position);
    // The cursor is in presentation coordinates. Record and send only aim
    // relative to the active raster so every peer uses the same coordinates.
    const double x = qBound(0.0,(position.x()-active.left())/active.width(),1.0);
    const double y = qBound(0.0,(position.y()-active.top())/active.height(),1.0);
    view_->setLightgunAim(player,position,offscreen);
    session_.setGunAim(player,int(std::lround(x*65534-32767)),
                       int(std::lround(y*65534-32767)),offscreen);
}

void MainWindow::updateGunConfiguration() {
    if (!applyingSessionControllers_) {
        for (unsigned player=0;player<MaxControllerPlayers;++player)
            session_.setControllerKind(player,input_->requestedControllerType(player));
    }
    updateGunPresentation();
}

void MainWindow::updateGunPresentation() {
    resetAnalogMotion();
    const bool online = netplay_ && netplay_->active();
    const int localRole = session_.networkRole();
    unsigned source = 0;
    bool gunRole = false;
    bool analogRole = false;
    if (online) {
        QJsonArray controllers;
        for (unsigned player = 0; player < MaxControllerPlayers; ++player)
            controllers.append(QJsonObject{{"connected", input_->isConnected(player)},
                                           {"kind", int(input_->controllerType(player))}});
        const QJsonObject hardware{{"adapter", int(input_->adapter())},
                                   {"jcart", input_->jcart()},
                                   {"jcartBase", int(input_->jcartPlayerBase())},
                                   {"controllers", controllers}};
        source = NetplayTimeline::localInputSource(localRole, hardware);
        if (localRole >= 1 && localRole <= int(MaxGunPlayers)) {
            const unsigned target = unsigned(localRole - 1);
            const ControllerType kind = input_->controllerType(target);
            gunRole = input_->isConnected(target) && isLightgun(kind);
            analogRole = input_->isConnected(target) && isAnalogController(kind);
        }
    }
    input_->setNetworkInputSourceEnabled(online && localRole > 0 && !gunRole && !analogRole);
    int mouseGunPlayer = -1;
    int analogMousePlayer = -1;
    ControllerType analogMouseType = ControllerType::Pad;
    for (unsigned player = 0; player < MaxGunPlayers; ++player) {
        const ControllerType kind = input_->controllerType(player);
        const bool connected = input_->isConnected(player);
        const bool gun = connected && isLightgun(kind) &&
                         (!online || (gunRole && player == source));
        const bool analog = connected && isAnalogController(kind) &&
                            (!online || (analogRole && player == source));
        view_->setCrosshairVisible(player, input_->mapping(input_->profile(), int(player)).showCrosshair);
        const unsigned gunNumber = online && gunRole
            ? unsigned(input_->profile() == ConsoleProfile::MegaDrive ? localRole - 1 : localRole)
            : (input_->profile() == ConsoleProfile::MegaDrive ? player : player + 1);
        view_->setLightgunEnabled(player, gun, gunNumber);
        if (gun && input_->aimWithMouse(player) && mouseGunPlayer < 0)
            mouseGunPlayer = int(player);
        if (analog && input_->aimWithMouse(player) && analogMousePlayer < 0) {
            analogMousePlayer = int(player);
            analogMouseType = kind;
        }
    }
    view_->setMouseGunPlayer(mouseGunPlayer);
    view_->setAnalogMousePlayer(picoWindows_ && picoWindows_->hasMouse()?0:analogMousePlayer,
        picoWindows_ && picoWindows_->hasMouse()?ControllerType::Mouse:analogMouseType);
    for (unsigned player = 0; player < MaxGunPlayers; ++player) {
        const ControllerType kind = input_->controllerType(player);
        const bool connected = input_->isConnected(player);
        gunAims_[player] = QPointF(.5, .5);
        if (connected && isLightgun(kind)) {
            updateGunAim(player, gunAims_[player], input_->aimWithMouse(player));
        } else if (connected && kind == ControllerType::Paddle) {
            if (presentedControllerKinds_[player] != ControllerType::Paddle ||
                !presentedControllerConnected_[player])
                session_.setPaddlePosition(player, 0);
        } else if (!connected || !isRelativeController(kind)) {
            session_.setGunAim(player, 0, 0, true);
        }
        presentedControllerKinds_[player] = kind;
        presentedControllerConnected_[player] = connected;
    }
}

void MainWindow::editControls() { editSettings(kControlsSettingsPage); }

QString MainWindow::chooseMovieSavePath(bool branch) {
    releaseInput();
    const QDir movies(DataFolders::path(dataPath_, QStringLiteral("movies")));
    if (!QDir().mkpath(movies.absolutePath())) {
        GamepadDialogs::warning(this, Localization::text(QStringLiteral("Запись")),
            Localization::text(QStringLiteral("Не удалось создать папку записей: %1")).arg(movies.absolutePath()));
        restoreInputFocus();
        return {};
    }
    QString stem = currentGameName_.left(80);
    for (qsizetype i = 0; i < stem.size(); ++i)
        if (stem.at(i).unicode() < 32 || QStringLiteral("\\/:*?\"<>|").contains(stem.at(i)))
            stem[i] = QLatin1Char('_');
    if (stem.trimmed().isEmpty()) stem = QStringLiteral("game");
    const QString proposal = movies.filePath(stem + QLatin1Char('_') +
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz")) +
        (branch ? QStringLiteral("-branch") : QString()) + QStringLiteral(".krm"));
    QString path = GamepadDialogs::getSaveFileName(this,
        branch ? Localization::text(QStringLiteral("Записывать с этого места в новый файл")) : Localization::text(QStringLiteral("Начать запись ввода")),
        proposal, Localization::text(QStringLiteral("Записи ввода (*.krm)")), nullptr,
        QFileDialog::DontConfirmOverwrite);
    restoreInputFocus();
    if (path.isEmpty()) return {};
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".krm");
    const QFileInfo file(path);
    path = file.absoluteFilePath();
    // A branch is always a new file; leave source movies and earlier recordings intact.
    if (file.exists()) {
        GamepadDialogs::warning(this, Localization::text(QStringLiteral("Запись")),
            Localization::text(QStringLiteral("Файл уже существует. Выберите новое имя: %1")).arg(path));
        return {};
    }
    if (branch && !moviePath_.isEmpty()) {
        const Qt::CaseSensitivity sensitivity =
#ifdef Q_OS_WIN
            Qt::CaseInsensitive;
#else
            Qt::CaseSensitive;
#endif
        if (QDir::cleanPath(path).compare(QDir::cleanPath(QFileInfo(moviePath_).absoluteFilePath()),
                                          sensitivity) == 0) {
            GamepadDialogs::warning(this, Localization::text(QStringLiteral("Запись")),
                Localization::text(QStringLiteral("Для продолжения записи выберите новый файл.")));
            return {};
        }
    }
    return path;
}

QString MainWindow::chooseVideoSavePath(bool exporting) {
    releaseInput();
    const QDir directory(DataFolders::path(dataPath_, QStringLiteral("videos")));
    if (!QDir().mkpath(directory.absolutePath())) {
        GamepadDialogs::warning(this, Localization::text(QStringLiteral("Видео")),
            Localization::text(QStringLiteral("Не удалось создать папку видео: %1"))
                .arg(QDir::toNativeSeparators(directory.absolutePath())));
        return {};
    }
    QString stem = currentGameName_.left(80);
    for (qsizetype i = 0; i < stem.size(); ++i)
        if (stem.at(i).unicode() < 32 || QStringLiteral("\\/:*?\"<>|").contains(stem.at(i)))
            stem[i] = QLatin1Char('_');
    if (stem.trimmed().isEmpty()) stem = QStringLiteral("game");
    const QString proposal = directory.filePath(stem + QLatin1Char('_') +
        QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd_HH-mm-ss-zzz")) +
        QStringLiteral(".mov"));
    QString path = GamepadDialogs::getSaveFileName(this,
        exporting ? Localization::text(QStringLiteral("Экспортировать запись ввода в видео"))
                  : Localization::text(QStringLiteral("Начать запись видео")),
        proposal, Localization::text(QStringLiteral("Видео MOV без потерь (*.mov)")), nullptr,
        QFileDialog::DontConfirmOverwrite);
    restoreInputFocus();
    if (path.isEmpty()) return {};
    if (QFileInfo(path).suffix().isEmpty()) path += QStringLiteral(".mov");
    const QFileInfo file(path);
    if (file.exists()) {
        GamepadDialogs::warning(this, Localization::text(QStringLiteral("Видео")),
            Localization::text(QStringLiteral("Файл уже существует. Выберите новое имя: %1"))
                .arg(QDir::toNativeSeparators(file.absoluteFilePath())));
        return {};
    }
    return file.absoluteFilePath();
}

void MainWindow::startVideoCapture() {
    if (!session_.hasGame() || loading_ || videoActive_ || videoPending_ || videoExporting_) return;
    const QString path = chooseVideoSavePath(false);
    if (path.isEmpty()) return;
    videoPending_ = true;
    videoStopping_ = false;
    updateVideoActions();
    showGamepadMenu(false);session_.startVideoRecording(path);
}

void MainWindow::exportInputVideo() {
    if (!session_.hasGame() || loading_ || videoActive_ || videoPending_ || videoExporting_ || movieMode_ != 0 ||
        moviePending_ || session_.hasUnsavedMovie() || session_.movieFileOperationPending() ||
        achievementsHardcore_ || session_.networkActive() || netplay_->active()) return;
    releaseInput();
    const QString source = GamepadDialogs::getOpenFileName(this,
        Localization::text(QStringLiteral("Экспортировать запись ввода в видео")),
        DataFolders::path(dataPath_, QStringLiteral("movies")),
        Localization::text(QStringLiteral("Записи ввода (*.krm);;Все файлы (*)")));
    restoreInputFocus();
    if (source.isEmpty()) return;
    const QString path = chooseVideoSavePath(true);
    if (path.isEmpty() || !session_.hasGame() || loading_ || movieMode_ != 0 ||
        moviePending_ || session_.hasUnsavedMovie() || session_.movieFileOperationPending() ||
        achievementsHardcore_ || session_.networkActive() || netplay_->active()) return;
    if(gamepadMenuVisible_){gamepadExportPage_=new QMenu(Localization::text(QStringLiteral("Экспорт видео")),this);gamepadExportPage_->addAction(videoStopAction_);}
    videoPending_ = true;
    videoExporting_ = true;
    videoStopping_ = false;
    releaseInput();
    updateMovieActions();
    updateDebugDialogs();
    updateInputEnabled();
    if(!gamepadExportPage_){
    videoProgress_ = new QProgressDialog(
        Localization::text(QStringLiteral("Подготовка экспорта…")),
        Localization::text(QStringLiteral("Отмена")), 0, 0, this);
    videoProgress_->setObjectName(QStringLiteral("videoExportProgress"));
    videoProgress_->setWindowTitle(Localization::text(QStringLiteral("Экспорт видео")));
    videoProgress_->setWindowModality(Qt::NonModal);
    videoProgress_->setMinimumDuration(0);
    videoProgress_->setAutoClose(false);
    videoProgress_->setAutoReset(false);
    connect(videoProgress_, &QProgressDialog::canceled, this, &MainWindow::stopVideoCapture);
    videoProgress_->show();
    }else {gamepadMenu_->resetSelection();gamepadMenu_->openPage(gamepadExportPage_);}
    session_.exportMovieVideo(source, path);
}

void MainWindow::stopVideoCapture() {
    if ((!videoActive_ && !videoPending_ && !videoExporting_) || videoStopping_) return;
    videoStopping_ = true;
    view_->setVideoRecordingStatus(false);
    if (videoProgress_)
        videoProgress_->setLabelText(Localization::text(QStringLiteral("Завершение видео…")));
    updateVideoActions();
    session_.stopVideoRecording();
}

void MainWindow::updateVideoActions() {
    if (!videoMenu_) return;
    const bool busy = videoActive_ || videoPending_ || videoExporting_;
    const bool game = session_.hasGame() && !loading_;
    const QString title = currentGameName_.isEmpty() ? QStringLiteral("Kega Refusion")
        : QStringLiteral("%1 — Kega Refusion").arg(currentGameName_);
    setWindowTitle(videoActive_ && !videoExporting_
        ? title + Localization::text(QStringLiteral(" — запись видео")) : title);
    videoMenu_->setEnabled(game || busy);
    videoStartAction_->setEnabled(game && !busy);
    videoStartAction_->setText(videoActive_ && !videoExporting_
        ? Localization::text(QStringLiteral("Идёт запись видео"))
        : Localization::text(QStringLiteral("Начать запись…")));
    videoStartAction_->setToolTip(Localization::text(QStringLiteral(
        "MOV: видео PNG без потерь в исходном разрешении, звук AAC 256 кбит/с; без OSD.")));
    videoExportAction_->setEnabled(game && !busy && movieMode_ == 0 && !moviePending_ &&
        !session_.hasUnsavedMovie() && !session_.movieFileOperationPending() &&
        !achievementsHardcore_ && !session_.networkActive() && !netplay_->active());
    videoStopAction_->setEnabled(busy && !videoStopping_);
    if (openGameAction_) openGameAction_->setEnabled(!loading_ && !videoExporting_);
    if (recentMenu_) recentMenu_->setEnabled(!recentPaths_.isEmpty() && !loading_ && !videoExporting_);
    for (QMenu* menu : exportBlockedMenus_) menu->setEnabled(!videoExporting_);
}

int MainWindow::effectiveGameSpeedPercent() const {
    if ((netplay_ && netplay_->active()) || session_.networkActive()) return 100;
    return achievementsHardcore_ ? qMax(100, gameSpeedPercent_) : gameSpeedPercent_;
}

void MainWindow::setGameSpeedPercent(int percent) {
    if (!session_.hasGame() || loading_ || videoExporting_ ||
        (netplay_ && netplay_->active()) || session_.networkActive()) return;
    percent = qBound(achievementsHardcore_ ? 100 : 5, percent, 200);
    if (percent == effectiveGameSpeedPercent()) return;
    gameSpeedPercent_ = percent;
    session_.setGameSpeedPercent(percent);
    updateGameSpeedActions();
    if (osdAction_ && osdAction_->isChecked())
        view_->showOsd(Localization::text(QStringLiteral("Скорость игры: %1%")).arg(percent),
                       1500, QStringLiteral("speed"));
}

void MainWindow::updateGameSpeedActions() {
    if (!gameSpeedMenu_) return;
    const bool available = session_.hasGame() && !loading_ && !videoExporting_ &&
        !(netplay_ && netplay_->active()) && !session_.networkActive();
    const int percent = effectiveGameSpeedPercent();
    gameSpeedMenu_->setTitle(Localization::text(QStringLiteral("Скорость игры: %1%")).arg(percent));
    gameSpeedMenu_->setEnabled(available);
    slowDownAction_->setEnabled(available && percent > (achievementsHardcore_ ? 100 : 5));
    speedUpAction_->setEnabled(available && percent < 200);
    normalSpeedAction_->setEnabled(available && percent != 100);
}

void MainWindow::updateMovieActions() {
    if (!movieMenu_) return;
    const bool game = session_.hasGame() && !loading_ && !videoExporting_;
    const bool protectedMovie = movieMode_ != 0;
    const bool unsaved = session_.hasUnsavedMovie();
    const bool filePending = session_.movieFileOperationPending();
    const bool ready = game && !moviePending_ && !filePending && !unsaved;
    movieMenu_->setEnabled(game || unsaved);
    if(tasAction_)tasAction_->setEnabled(game && !achievementsHardcore_ && !session_.networkActive() &&
        !netplay_->active() && !videoActive_ && !videoPending_ && !filePending && !unsaved && (movieMode_==0 || session_.tasActive()));
    movieRecordAction_->setEnabled(ready && movieMode_ == 0);
    movieResumeAction_->setEnabled(ready && movieMode_ == 0 && !achievementsHardcore_);
    moviePlayAction_->setEnabled(ready && movieMode_ == 0 && !achievementsHardcore_);
    movieTakeoverAction_->setEnabled(ready && !session_.tasActive() && (movieMode_ == 2 || movieMode_ == 3));
    movieRerecordAction_->setEnabled(ready && !session_.tasActive() && !achievementsHardcore_ &&
                                     (movieMode_ == 2 || movieMode_ == 3));
    movieStopAction_->setEnabled(!session_.tasActive() && !moviePending_ && !filePending &&
                                 ((game && protectedMovie) || unsaved));
    const QString stopLabel = movieMode_ == 1 || unsaved
        ? Localization::text(QStringLiteral("Сохранить и закончить запись"))
        : Localization::text(QStringLiteral("Остановить воспроизведение"));
    if (movieStopAction_->text() != stopLabel) movieStopAction_->setText(stopLabel);
    if (regionMenu_) regionMenu_->setEnabled(!protectedMovie && !moviePending_ &&
                                             !videoExporting_ && !achievementsHardcore_);
    if (resetAction_) resetAction_->setEnabled(game && !protectedMovie && !moviePending_);
    if (hardResetAction_) hardResetAction_->setEnabled(game && !protectedMovie && !moviePending_);
    if (cheatsAction_) cheatsAction_->setEnabled(game && cheatsSupported_ && !protectedMovie &&
                                                !moviePending_ && !achievementsHardcore_);
    if (saveAction_) saveAction_->setEnabled(game && !session_.tasActive() && !moviePending_);
    if (loadAction_) loadAction_->setEnabled(game && !session_.tasActive() && !moviePending_ && !achievementsHardcore_);
    const bool namedStateAvailable = game && !session_.tasActive() && !moviePending_ && !session_.networkClient();
    if (saveFileAction_) saveFileAction_->setEnabled(namedStateAvailable);
    if (loadFileAction_) loadFileAction_->setEnabled(namedStateAvailable && !achievementsHardcore_);
    if (rewindAction_) rewindAction_->setEnabled(game && !session_.tasActive() && rewindEnabled_ &&
                                                !moviePending_ && !achievementsHardcore_);
    if (changeDiscAction_) changeDiscAction_->setEnabled(!discSides_ && !discPaths_.isEmpty() && !protectedMovie && !moviePending_ && !videoExporting_);
    if (ejectDiscAction_) ejectDiscAction_->setEnabled(!discSides_ && !discPaths_.isEmpty() && !protectedMovie && !moviePending_ && !videoExporting_);
    if (discMenu_) discMenu_->setEnabled(discPaths_.size() > 1 && !protectedMovie && !moviePending_ && !videoExporting_);
    if (pauseAction_) pauseAction_->setEnabled(game);
    if (fastForwardAction_) fastForwardAction_->setEnabled(game);
    updateGameSpeedActions();
    updateFrameActions();
    updateVideoActions();
}

void MainWindow::updateFrameActions() {
    const bool ready = session_.hasGame() && pauseAction_ && pauseAction_->isChecked() &&
        !loading_ && !videoExporting_ && !achievementsHardcore_;
    if (frameAdvanceAction_) frameAdvanceAction_->setEnabled(ready);
    const bool backReady = ready && !moviePending_ && !session_.networkActive() &&
        (!netplay_ || !netplay_->active());
    if (frameBackAction_) frameBackAction_->setEnabled(backReady);
    if (!backReady && (frameBackHeld_ || frameBackPadHeld_)) {
        frameBackHeld_ = frameBackPadHeld_ = false;
        session_.setFrameBackHeld(false);
    }
}

void MainWindow::setFrameAdvanceSource(bool keyboard, bool pressed) {
    bool& source = keyboard ? frameAdvanceHeld_ : frameAdvancePadHeld_;
    if (pressed && (!frameAdvanceAction_ || !frameAdvanceAction_->isEnabled())) return;
    if (source == pressed) return;
    const bool wasHeld = frameAdvanceHeld_ || frameAdvancePadHeld_;
    source = pressed;
    const bool held = frameAdvanceHeld_ || frameAdvancePadHeld_;
    if (held == wasHeld) return;
    if (held) session_.advanceFrame();
    session_.setFrameAdvanceHeld(held);
}

void MainWindow::setFrameBackSource(bool keyboard, bool pressed) {
    bool& source = keyboard ? frameBackHeld_ : frameBackPadHeld_;
    if (pressed && (!frameBackAction_ || !frameBackAction_->isEnabled())) return;
    if (source == pressed) return;
    const bool wasHeld = frameBackHeld_ || frameBackPadHeld_;
    source = pressed;
    const bool held = frameBackHeld_ || frameBackPadHeld_;
    if (held == wasHeld) return;
    if (held) session_.backFrame();
    session_.setFrameBackHeld(held);
}

void MainWindow::releaseInput(bool preserveMenuModes) {
    if(scPanel_)scPanel_->releaseKeys();
    if(scWindow_)scWindow_->releaseKeys();
    heldCommandChords_.clear();
    view_->setLightgunInputEnabled(false);
    resetAnalogMotion();
    fastForwardHeld_ = false;
    fastForwardPadHeld_ = false;
    frameAdvanceHeld_ = frameAdvancePadHeld_ = false;
    session_.setFrameAdvanceHeld(false);
    frameBackHeld_ = frameBackPadHeld_ = false;
    session_.setFrameBackHeld(false);
    rewindHeld_ = rewindPadHeld_ = false;
    if (!preserveMenuModes && rewindAction_ && rewindAction_->isChecked()) rewindAction_->setChecked(false);
    updateRewind();
    input_->releaseKeyboard();
    input_->setBackgroundGamepadActive(false);
    input_->setEnabled(false);
    if (!preserveMenuModes && fastForwardAction_ && fastForwardAction_->isChecked())
        fastForwardAction_->setChecked(false);
    updateFastForward();
}

void MainWindow::updatePicoHints() {
    if(picoWindows_ && picoWindows_->workspaceVisible()) {
#ifdef Q_OS_ANDROID
        if(!gamepadMenu_->showControlHints()){
            picoWindows_->setWorkspaceHints({},{},{},{});
            return;
        }
#endif
        const auto mapping=input_->mapping(ConsoleProfile::Pico,0);
        const auto deviceKey=input_->assignedDeviceKey(0);
        auto label=[&](int target,int key){
            QStringList parts;
            if(key)parts<<QKeySequence(key).toString(QKeySequence::NativeText);
            if(target==MenuCommand)parts<<QStringLiteral("Esc");
            if(!deviceKey.isEmpty()&&deviceKey!=QStringLiteral("none"))for(int slot=0;slot<2;++slot){
                const auto binding=mapping.padBinding(target,slot);
                if(binding.kind!=PadBinding::None)parts<<input_->bindingName(ConsoleProfile::Pico,deviceKey,target,binding);
            }
            parts.removeDuplicates();return parts.isEmpty()?Localization::text(QStringLiteral("Не назначено")):parts.join(QStringLiteral(" / "));
        };
        picoWindows_->setWorkspaceHints(gamepadMenu_->confirmLabel(),gamepadMenu_->backLabel(),label(MenuCommand,input_->commandKey(MenuCommand)),label(8,mapping.keyboardBinding(8,0)));
    }
}

#ifdef Q_OS_ANDROID
void MainWindow::trimAndroidMemory(bool pressure) {
    const bool active=QGuiApplication::applicationState()==Qt::ApplicationActive;
    AndroidStorage::trimCache(androidSmall_);
    auto* library=gamepadMenu_->library();
    if (!active || !library->isVisible()) library->trimImages(false);
    if (!pressure) return;
    library->catalog()->setImageLimit(12);
    if (active) memoryRecovery_->start();
    if (androidResources_.pressure) return;
    const int requested=settings_.value("emulation/rewindMemoryMiB").toInt();
    androidResources_.pressure=true;
    const int limit=androidResources_.rewindMiB(requested);
    session_.setRewindMemoryMiB(limit);
    if (limit<requested && session_.hasGame() && rewindEnabled_ && !achievementsHardcore_) {
        if (active) view_->showOsd(Localization::text(QStringLiteral("Мало памяти. История перемотки сокращена.")));
        else androidTrimNotice_=true;
    }
}
#endif

void MainWindow::updateInputEnabled() {
#ifdef Q_OS_ANDROID
    if (inputTimer_) {
        const int interval=(gamepadMenuVisible_ || !session_.hasGame()) ? 16 : 8;
        if (inputTimer_->interval()!=interval) inputTimer_->setInterval(interval);
    }
    if (QApplication::applicationState()!=Qt::ApplicationActive || (androidPad_ && androidPad_->editing())) {
        input_->setEnabled(false);
        session_.setBackgroundPaused(true);
        return;
    }
#endif
    if (gamepadMenuVisible_) {
        // A disabled desktop menu (e.g. during video export) also gates the
        // alternative presentation, even when individual QActions stay enabled.
        gamepadMenu_->setEnabled(!loading_ && !moviePending_ && (!videoExporting_ || gamepadExportPage_));
    }
    if (closeGameAction_) closeGameAction_->setEnabled(session_.hasGame() && !loading_ && !videoExporting_);
    if (cheatsAction_) cheatsAction_->setEnabled(session_.hasGame() && cheatsSupported_ && !loading_ &&
                                                  movieMode_ == 0 && !videoExporting_ && !achievementsHardcore_);
    updateFrameActions();
    if (luaScriptsDialog_) luaScriptsDialog_->setExecutionAvailable(session_.hasGame() && !loading_ && !achievementsHardcore_ && !videoExporting_);
    if (screenshotAction_) screenshotAction_->setEnabled(session_.hasGame() && !loading_);
    const bool modalActive = QApplication::activeModalWidget();
    auto* popup=QApplication::activePopupWidget();
    const bool scriptPopup=popup && scriptPanels_ && scriptPanels_->ownsWindow(popup);
    const bool popupActive = menuPauseActive_ || (popup && !scriptPopup);
    bool debugWindowActive = false;
    for (QWidget* active = QApplication::activeWindow(); active; active = active->parentWidget()) {
        if (active == debugGraphicsDialog_ || active == debugAudioDialog_ ||
            active == debugMemoryDialog_ || active == cpuDebuggerDialog_ || active == traceDialog_ ||
            active == coverageDialog_ || active == debugWatchDialog_ || active == luaScriptsDialog_ || active == tasDialog_ ||
            (scriptPanels_ && scriptPanels_->ownsWindow(active)) ||
            active==scWindow_ || (picoWindows_ && picoWindows_->ownsWindow(active))) {
            debugWindowActive = true;
            break;
        }
    }
    session_.setBackgroundPaused(!videoExporting_ && !netplay_->active() &&
        (gamepadMenuVisible_ || modalActive || popupActive || (pauseOnFocusLoss_ &&
        ((!isActiveWindow() && !debugWindowActive) ||
         QApplication::applicationState() != Qt::ApplicationActive))));
    const bool picoWorkspace = picoWindows_ && picoWindows_->workspaceVisible();
    const bool panelNavigation = (picoWorkspace && picoWindows_->workspaceNavigating()) ||
                                 (scPanel_ && scPanel_->isVisible());
    const bool gameViewFocused = isActiveWindow() && !panelNavigation && (view_->hasFocus() || picoWorkspace);
    const bool picoFocused = picoWindows_ && picoWindows_->active() &&
        picoWindows_->ownsWindow(QApplication::activeWindow());
    const bool enabled = (gameViewFocused || picoFocused) && session_.hasGame() &&
                         !loading_ && !moviePending_ && !videoExporting_ && !modalActive && !popupActive && !gamepadMenuVisible_;
    view_->setLightgunInputEnabled(enabled && gameViewFocused);
    input_->setEnabled(enabled);
    input_->setBackgroundGamepadActive(input_->backgroundGamepadEnabled() &&
        session_.hasGame() && !loading_ && !moviePending_ && !videoExporting_ &&
        !modalActive && !popupActive && !gamepadMenuVisible_ && !panelNavigation && !enabled);
    const bool menuGamepadAllowed=(isActiveWindow() || input_->backgroundGamepadEnabled()) && !modalActive && !popupActive;
    input_->setSystemMenuAvailable(menuGamepadAllowed && !videoExporting_);
    input_->setPicoPenEnabled(enabled && picoWindows_ && picoWindows_->workspacePenActive());
    input_->setMenuNavigation(gamepadMenuVisible_ || panelNavigation, menuGamepadAllowed);
    input_->poll();
}

void MainWindow::cancelOppositeSpeedMode(int command) {
    const bool cancelRewind = command == FastForwardCommand;
    const int cancelledCommand = cancelRewind ? RewindCommand : FastForwardCommand;
    (cancelRewind ? rewindHeld_ : fastForwardHeld_) = false;
    (cancelRewind ? rewindPadHeld_ : fastForwardPadHeld_) = false;
    if (auto* action = cancelRewind ? rewindAction_ : fastForwardAction_) {
        const QSignalBlocker blocker(action);
        action->setChecked(false);
    }
    // A cancelled physical hold must not revive on release or block a fresh
    // press of the command's other binding. Auto-repeat is ignored separately.
    for (auto it = heldCommandChords_.begin(); it != heldCommandChords_.end();) {
        if (it.value() == cancelledCommand) it = heldCommandChords_.erase(it);
        else ++it;
    }
    if (cancelRewind) updateRewind();
    else updateFastForward();
}

void MainWindow::updateFastForward() {
    const bool enabled = !videoExporting_ && (fastForwardHeld_ || fastForwardPadHeld_ ||
                         (fastForwardAction_ && fastForwardAction_->isChecked()));
    view_->setFastForwardStatus(enabled);
    if (fastForwardActive_ == enabled) return;
    fastForwardActive_ = enabled;
    if (enabled) audio_->clear();
    session_.setFastForward(enabled);
}

void MainWindow::updateRewind() {
    const bool enabled = rewindEnabled_ && !videoExporting_ && !achievementsHardcore_ && (rewindHeld_ || rewindPadHeld_ ||
        (rewindAction_ && rewindAction_->isChecked()));
    session_.setRewind(enabled);
    updateFastForward();
}

void MainWindow::setPausedUi(bool paused) {
    if (!paused) {
        frameAdvanceHeld_ = frameAdvancePadHeld_ = false;
        session_.setFrameAdvanceHeld(false);
    }
    if (pauseAction_) {
        const QSignalBlocker blocker(pauseAction_);
        pauseAction_->setChecked(paused);
    }
    updateFrameActions();
}

void MainWindow::setFullscreenMode(bool enabled) {
    if (enabled == isFullScreen()) {
        if (fullscreenAction_) {
            const QSignalBlocker blocker(fullscreenAction_);
            fullscreenAction_->setChecked(enabled);
        }
        return;
    }
    if (enabled) {
        windowedGeometry_ = saveGeometry();
        wasMaximizedBeforeFullscreen_ = isMaximized();
#ifdef Q_OS_WIN
        windowsFullscreenRequested_ = true;
#endif
        showFullScreen();
    } else {
#ifdef Q_OS_WIN
        windowsFullscreenRequested_ = false;
#endif
        if (wasMaximizedBeforeFullscreen_) showMaximized();
        else showNormal();
    }
    if (fullscreenAction_) {
        const QSignalBlocker blocker(fullscreenAction_);
        fullscreenAction_->setChecked(isFullScreen());
    }
    restoreInputFocus();
}

bool MainWindow::isMainMenuVisible() const {
    return menuBar()->isVisible();
}

void MainWindow::pauseForMenu() {
    menuPauseActive_ = true;
    if (!netplay_->active() && !videoExporting_) session_.setBackgroundPaused(true);
    releaseInput(true);
}

#ifdef Q_OS_WIN
// Handle the configured Alt+Enter chord before Windows enters menu-key mode.
bool MainWindow::nativeEventFilter(const QByteArray&, void* message, qintptr*) {
    const auto& msg = *static_cast<const MSG*>(message);
    if (msg.message != WM_SYSKEYDOWN && msg.message != WM_SYSKEYUP &&
        msg.message != WM_KEYDOWN && msg.message != WM_KEYUP) return false;
    const bool down = msg.message == WM_SYSKEYDOWN || msg.message == WM_KEYDOWN;
    if (msg.wParam != VK_RETURN && msg.wParam != VK_MENU) return false;
    const auto window = reinterpret_cast<HWND>(internalWinId());
    if (!window || (msg.hwnd != window && !IsChild(window, msg.hwnd))) return false;
    if (msg.wParam == VK_MENU) {
        // A release after the shortcut must not activate the restored menu bar.
        if (down) {
            if (!(msg.lParam & (1u << 30))) fullscreenAltConsumed_ = false;
        } else if (std::exchange(fullscreenAltConsumed_, false)) {
            QKeyEvent release(QEvent::KeyRelease, Qt::Key_Alt, Qt::NoModifier);
            eventFilter(this, &release);
            return true;
        }
        return false;
    }
    if (!down || !isActiveWindow() || QApplication::activeModalWidget() ||
        QApplication::activePopupWidget() || menuPauseActive_) return false;
    auto modifiers = QGuiApplication::queryKeyboardModifiers();
    if (msg.lParam & (1u << 29)) modifiers |= Qt::AltModifier;
    if (!(modifiers & (Qt::AltModifier | Qt::GroupSwitchModifier))) return false;
    const bool keypad = (msg.lParam & (1u << 24)) != 0;
    QKeyEvent event(QEvent::KeyPress, keypad ? Qt::Key_Enter : Qt::Key_Return, modifiers);
    if (keyboardCommand(InputManager::keyboardChord(event), event.key(), modifiers) != FullscreenCommand || !fullscreenAction_->isEnabled()) return false;
    fullscreenAltConsumed_ = true;
    if (!(msg.lParam & (1u << 30))) handleInputCommand(FullscreenCommand, true, true);
    return true;
}

namespace {
void fitFullscreenMove(const MSG& msg) {
    // The shell can move a fullscreen window to another monitor using
    // its old size or the destination work area (excluding the taskbar).
    auto* pos = reinterpret_cast<WINDOWPOS*>(msg.lParam);
    const auto style = GetWindowLongPtrW(msg.hwnd, GWL_STYLE);
    if ((pos->flags & (SWP_NOMOVE | SWP_HIDEWINDOW)) || !(style & WS_POPUP) ||
        (style & (WS_DLGFRAME | WS_THICKFRAME | WS_MINIMIZE)))
        return;
    RECT proposed{};
    if (!GetWindowRect(msg.hwnd, &proposed)) return;
    const int width = pos->flags & SWP_NOSIZE ? proposed.right - proposed.left : pos->cx;
    const int height = pos->flags & SWP_NOSIZE ? proposed.bottom - proposed.top : pos->cy;
    if (width <= 0 || height <= 0) return;
    proposed = {pos->x, pos->y, pos->x + width, pos->y + height};
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    if (!GetMonitorInfoW(MonitorFromRect(&proposed, MONITOR_DEFAULTTONULL), &monitor)) return;
    pos->x = monitor.rcMonitor.left;
    pos->y = monitor.rcMonitor.top;
    pos->cx = monitor.rcMonitor.right - pos->x;
    pos->cy = monitor.rcMonitor.bottom - pos->y;
    if (pos->cx != width || pos->cy != height) pos->flags &= ~SWP_NOSIZE;
}
} // namespace

bool MainWindow::nativeEvent(const QByteArray& type, void* message, qintptr* result) {
    const auto& msg = *static_cast<MSG*>(message);
    if (windowsFullscreenRequested_ && msg.message == WM_WINDOWPOSCHANGING) fitFullscreenMove(msg);
    return QMainWindow::nativeEvent(type, message, result);
}

#endif

void MainWindow::toggleFullscreenMenu() {
    if (!isFullScreen()) return;
    menuBar()->setVisible(!isMainMenuVisible());
    restoreInputFocus();
}

void MainWindow::showOsdDemo() {
    view_->setPausedStatus(true);
    view_->setFastForwardStatus(true);
    view_->showStateSlots(3, (1u << 1) | (1u << 3) | (1u << 8), 4000);
}

QAction* MainWindow::commandAction(int command) const {
    switch (command) {
    case PauseCommand: return pauseAction_;
    case FastForwardCommand: return fastForwardAction_;
    case RewindCommand: return rewindAction_;
    case FrameAdvanceCommand: return frameAdvanceAction_;
    case FrameBackCommand: return frameBackAction_;
    case SaveCommand: return saveAction_;
    case LoadCommand: return loadAction_;
    case SaveFileCommand: return saveFileAction_;
    case LoadFileCommand: return loadFileAction_;
    case ScreenshotCommand: return screenshotAction_;
    case ResetCommand: return resetAction_;
    case HardResetCommand: return hardResetAction_;
    case FullscreenCommand: return fullscreenAction_;
    case MuteCommand: return muteAction_;
    case SpeedDecreaseCommand: return slowDownAction_;
    case SpeedIncreaseCommand: return speedUpAction_;
    case SpeedResetCommand: return normalSpeedAction_;
    default: return nullptr;
    }
}

void MainWindow::refreshCommandShortcuts() {
    keyboardCommands_.clear();
    for (int command = PauseCommand; command < InputCommandEnd; ++command) {
        const int primary = input_->commandKey(command);
        const int secondary = input_->commandKey(command, 1);
        if (primary) keyboardCommands_.insert(primary, command);
        if (secondary) keyboardCommands_.insert(secondary, command);
        if (auto* action = commandAction(command)) {
            // Show the shortcut in menus. Only the physical-key handler dispatches
            // it, so another layout cannot also trigger a logical QAction shortcut.
            QString label = action->text().section(QLatin1Char('\t'), 0, 0);
            if (primary) label += QLatin1Char('\t') + QKeySequence(primary).toString(QKeySequence::NativeText);
            action->setText(label);
        }
    }
}

int MainWindow::keyboardCommand(int chord, int key, Qt::KeyboardModifiers modifiers) const {
    int command = keyboardCommands_.value(chord, -1);
    // The top-row + shares a physical key with =. Explicit Shift chords win.
    if (command < 0 && (key == Qt::Key_Equal || key == Qt::Key_Plus) &&
        (modifiers == Qt::NoModifier || modifiers == Qt::ShiftModifier) &&
        keyboardCommands_.value(Qt::Key_Equal, -1) == VolumeUpCommand)
        command = VolumeUpCommand;
    // Preserve right Alt (AltGr) and keypad Enter for the traditional fullscreen
    // shortcut. An explicitly assigned chord always takes precedence.
    key &= ~int(Qt::KeypadModifier);
    if (command < 0 && keyboardCommands_.value(InputManager::defaultCommandKey(FullscreenCommand), -1) == FullscreenCommand &&
        (key == Qt::Key_Return || key == Qt::Key_Enter) &&
        (modifiers & (Qt::AltModifier | Qt::GroupSwitchModifier)) &&
        !(modifiers & (Qt::ShiftModifier | Qt::MetaModifier)))
        command = FullscreenCommand;
    return command;
}

void MainWindow::handleInputCommand(int command, bool pressed, bool keyboard) {
    if (!keyboard && videoExporting_ && pressed) return;
    if (command == RewindCommand) {
        if (pressed) cancelOppositeSpeedMode(command);
        (keyboard ? rewindHeld_ : rewindPadHeld_) = pressed;
        if (pressed && rewindAction_) {
            const QSignalBlocker blocker(rewindAction_);
            rewindAction_->setChecked(false); // The held input takes over the menu latch.
        }
        updateRewind();
        return;
    }
    if (command == FastForwardCommand) {
        if (pressed) cancelOppositeSpeedMode(command);
        (keyboard ? fastForwardHeld_ : fastForwardPadHeld_) = pressed;
        if (pressed && fastForwardAction_) {
            const QSignalBlocker blocker(fastForwardAction_);
            fastForwardAction_->setChecked(false);
        }
        updateFastForward();
        return;
    }
    if (command == FrameAdvanceCommand) { setFrameAdvanceSource(keyboard, pressed); return; }
    if (command == FrameBackCommand) { setFrameBackSource(keyboard, pressed); return; }
    if (!pressed) return;
    if (auto* action = commandAction(command)) {
        if (action->isEnabled()) action->trigger();
        return;
    }
    switch (command) {
    case VolumeDownCommand: setVolume(volume_ - 5); break;
    case VolumeUpCommand: setVolume(volume_ + 5); break;
    case NextSlotCommand: setSlot(stateSlot_ + 1); break;
    case PreviousSlotCommand: setSlot(stateSlot_ + 9); break;
    case MenuCommand:
        if (!gamepadMenuVisible_ && picoWindows_ && picoWindows_->returnToWorkspaceNavigation()) break;
        if (gamepadMode_) { showGamepadMenu(!gamepadMenuVisible_);if(gamepadMenuVisible_)gamepadMenu_->useNavigation();break; }
        if (isFullScreen()) toggleFullscreenMenu();
        else {
            menuBar()->setFocus();
            menuBar()->setActiveAction(menuBar()->actions().first());
        }
        break;
    default: break;
    }
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Polish || event->type() == QEvent::Show) {
        auto* window = qobject_cast<QWidget*>(watched);
        if (window && window != this && !qobject_cast<QFileDialog*>(window) &&
                (window->windowType() == Qt::Dialog ||
                window->windowType() == Qt::Window || window->windowType() == Qt::Tool ||
                window->windowType() == Qt::Sheet)) {
            if (event->type() == QEvent::Polish) {
                auto flags = window->windowFlags();
                flags &= ~(Qt::WindowMinMaxButtonsHint | Qt::WindowContextHelpButtonHint);
                flags |= Qt::CustomizeWindowHint | Qt::WindowTitleHint | Qt::WindowCloseButtonHint;
                if (flags != window->windowFlags()) window->setWindowFlags(flags);
            }
#ifdef Q_OS_WIN
            else if (const auto hwnd = reinterpret_cast<HWND>(window->internalWinId())) {
                // Qt 6.10.2 adds WS_MAXIMIZEBOX to resizable windows even without
                // WindowMaximizeButtonHint. Keep the sizing border and close button.
                const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
                if (style & (WS_MAXIMIZEBOX | WS_MINIMIZEBOX)) {
                    SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~(WS_MAXIMIZEBOX | WS_MINIMIZEBOX));
                    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE |
                                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                }
            }
#endif
        }
    }
    if (watched == this && event->type() == QEvent::WindowBlocked) {
        if (!netplay_->active() && !videoExporting_) session_.setBackgroundPaused(true);
        releaseInput();
    }
    if ((watched == this || watched == view_) &&
        (event->type() == QEvent::DragEnter || event->type() == QEvent::Drop)) {
        if (event->type() == QEvent::DragEnter)
            dragEnterEvent(static_cast<QDragEnterEvent*>(event));
        else
            dropEvent(static_cast<QDropEvent*>(event));
        return event->isAccepted();
    }
    if (event->type()==QEvent::ApplicationDeactivate && scCaptureAction_)
        scCaptureAction_->setChecked(false);
    if (event->type() == QEvent::ApplicationDeactivate ||
        (event->type() == QEvent::WindowDeactivate && picoWindows_ &&
         picoWindows_->ownsWindow(qobject_cast<QWidget*>(watched))) ||
        (watched == view_ && event->type() == QEvent::FocusOut)) {
        const bool menuFocus = event->type() == QEvent::FocusOut &&
            (gamepadMenuVisible_ || menuPauseActive_ || QApplication::activePopupWidget() ||
             static_cast<QFocusEvent*>(event)->reason() == Qt::PopupFocusReason ||
             static_cast<QFocusEvent*>(event)->reason() == Qt::MenuBarFocusReason);
        releaseInput(menuFocus);
        return QMainWindow::eventFilter(watched, event);
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::KeyRelease &&
        event->type() != QEvent::ShortcutOverride)
        return QMainWindow::eventFilter(watched, event);
#ifdef Q_OS_ANDROID
    if (watched==QApplication::focusWidget() && watched->property("kegaTouchEditor").toBool())
        return QMainWindow::eventFilter(watched,event);
#endif
    // Physical input remains available when the SK-1100 window is hidden.
    if (scCaptureAction_ && scCaptureAction_->isChecked() && !gamepadMenuVisible_ &&
        !loading_ && !videoExporting_ && !menuPauseActive_ && !QApplication::activeModalWidget() &&
        !QApplication::activePopupWidget() && ((isActiveWindow() && view_->hasFocus()) ||
        (scWindow_ && scWindow_->isActiveWindow()))) {
        auto* keyboard=gamepadMode_ ? scPanel_ : scWindow_;
        auto* key=static_cast<QKeyEvent*>(event);
        if(keyboard && keyboard->physical(key,InputManager::keyboardKey(*key)))return true;
    }
    // Let the Pico keyboard accessory consume keys before pad bindings and
    // emulator shortcuts, regardless of application event-filter order.
    if (picoWindows_ && picoWindows_->keyboardInput())
        return QMainWindow::eventFilter(watched, event);
    const bool picoFocused = picoWindows_ && picoWindows_->active() &&
        picoWindows_->ownsWindow(QApplication::activeWindow());
    if (QApplication::activeModalWidget() || QApplication::activePopupWidget() ||
        (!isActiveWindow() && !picoFocused))
        return QMainWindow::eventFilter(watched, event);
    const bool gameplayFocused = (isActiveWindow() && (view_->hasFocus() || (picoWindows_ && picoWindows_->workspaceVisible()))) || picoFocused;
    auto* keyEvent = static_cast<QKeyEvent*>(event);
    if (gamepadMenuVisible_ && isActiveWindow()) {
        if (gamepadMenu_->interceptKey(keyEvent)) return true;
        if (event->type() == QEvent::ShortcutOverride) { event->accept(); return true; }
        if (event->type() == QEvent::KeyPress && !keyEvent->isAutoRepeat()) {
            const int command = keyboardCommand(InputManager::keyboardChord(*keyEvent), InputManager::keyboardKey(*keyEvent), keyEvent->modifiers());
            if (gamepadMenu_->keyNavigation(*keyEvent)<0 && (command == MenuCommand || command == FullscreenCommand)) {
                handleInputCommand(command, true, true); return true;
            }
        }
        return gamepadMenu_->handleKey(keyEvent);
    }
    if(picoWindows_ && picoWindows_->workspacePenActive() && input_->menuKeyAction(*keyEvent)==int(MenuNavigation::Back)) {
        event->accept();gamepadMenu_->useKeyboard();updatePicoHints();
        if(event->type()==QEvent::KeyPress&&!keyEvent->isAutoRepeat())picoWindows_->returnToWorkspaceNavigation();
        return true;
    }
    if(picoWindows_ && picoWindows_->workspacePenActive() && input_->picoPenKeyEvent(*keyEvent)) {
        event->accept();gamepadMenu_->useKeyboard();updatePicoHints();return true;
    }
    if(picoWindows_ && picoWindows_->workspaceNavigating() && isActiveWindow()) {
        if(event->type()==QEvent::ShortcutOverride){event->accept();return true;}
        const bool down=event->type()==QEvent::KeyPress;
        const int command=keyboardCommand(InputManager::keyboardChord(*keyEvent),InputManager::keyboardKey(*keyEvent),keyEvent->modifiers());
        if(down&&!keyEvent->isAutoRepeat()&&(command==MenuCommand||command==FullscreenCommand)){handleInputCommand(command,true,true);return true;}
        const int nav=input_->menuKeyAction(*keyEvent);gamepadMenu_->useKeyboard();updatePicoHints();
        if(nav>=0){if(nav==int(MenuNavigation::Confirm)){if(!keyEvent->isAutoRepeat())picoWindows_->confirm(down);}
            else if(down)picoWindows_->navigate(MenuNavigation(nav));}
        return true;
    }
    const bool pressed = event->type() == QEvent::KeyPress;
    const bool shortcutOverride = event->type() == QEvent::ShortcutOverride;
    const Qt::KeyboardModifiers modifiers = keyEvent->modifiers() & ~Qt::KeypadModifier;
    const int key = InputManager::keyboardKey(*keyEvent);
    const bool keypad = (key & Qt::KeypadModifier) != 0;
    // Qt can match NumLock-off keypad navigation to a logical menu shortcut.
    // Keep keypad bindings in the input mapping instead of letting QAction consume them.
    if (shortcutOverride && keypad) {
        event->accept();
        return true;
    }
    const int chord = InputManager::keyboardChord(*keyEvent);
    if (!shortcutOverride && !pressed && !keyEvent->isAutoRepeat() && !heldCommandChords_.isEmpty()) {
        int releasedModifier = 0;
        switch (keyEvent->key()) {
        case Qt::Key_Shift: releasedModifier = Qt::ShiftModifier; break;
        case Qt::Key_Control: releasedModifier = Qt::ControlModifier; break;
        case Qt::Key_Alt: case Qt::Key_AltGr: releasedModifier = Qt::AltModifier; break;
        case Qt::Key_Meta: releasedModifier = Qt::MetaModifier; break;
        }
        constexpr int modifiersMask = Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
        for (auto it = heldCommandChords_.begin(); it != heldCommandChords_.end();) {
            const int heldChord = it.key();
            if ((heldChord & ~modifiersMask) == (chord & ~modifiersMask) || (heldChord & releasedModifier)) {
                const int command = it.value();
                it = heldCommandChords_.erase(it);
                if (!heldCommandChords_.key(command, 0)) handleInputCommand(command, false, true);
            } else ++it;
        }
    }
    const int command = keyboardCommand(chord, key, modifiers);
    if (command >= 0 && (shortcutOverride || pressed)) {
        auto* action = commandAction(command);
        const bool needsGameFocus = command == FastForwardCommand || command == RewindCommand;
        if ((!action || action->isEnabled()) && (!needsGameFocus || (!videoExporting_ && gameplayFocused))) {
            if (shortcutOverride) event->accept();
            else if (!keyEvent->isAutoRepeat() || command == VolumeDownCommand || command == VolumeUpCommand) {
                if (needsGameFocus || command == FrameAdvanceCommand || command == FrameBackCommand) {
                    const bool alreadyHeld = heldCommandChords_.key(command, 0) != 0;
                    heldCommandChords_.insert(chord, command);
                    if (alreadyHeld) return true;
                }
                handleInputCommand(command, true, true);
            }
            return true;
        }
    }
    if (key == Qt::Key_Escape && modifiers == Qt::NoModifier && view_->mouseCaptured()) {
        if (shortcutOverride) event->accept();
        else if (pressed && !keyEvent->isAutoRepeat()) view_->releaseMouseCapture();
        return true;
    }
    if (key == Qt::Key_Escape && modifiers == Qt::NoModifier && gamepadMode_) {
        if (shortcutOverride) event->accept();
        else if (pressed && !keyEvent->isAutoRepeat()) {
            if(!picoWindows_ || !picoWindows_->returnToWorkspaceNavigation()){showGamepadMenu(true);gamepadMenu_->useNavigation();}
        }
        return true;
    }
    if (key == Qt::Key_Escape && modifiers == Qt::NoModifier && isFullScreen()) {
        if (shortcutOverride) event->accept();
        else if (pressed && !keyEvent->isAutoRepeat()) toggleFullscreenMenu();
        return true;
    }
    if (!session_.hasGame() || loading_ || videoExporting_ || !gameplayFocused)
        return QMainWindow::eventFilter(watched, event);
    if (picoFocused) updateInputEnabled();
    if (key >= Qt::Key_0 && key <= Qt::Key_9 && modifiers == Qt::NoModifier) {
        if (shortcutOverride) event->accept();
        else if (pressed && !keyEvent->isAutoRepeat()) setSlot(key - Qt::Key_0);
        return true;
    }
    if (shortcutOverride) {
        if (picoFocused || (modifiers == Qt::NoModifier && input_->hasGameplayKey(key))) {
            event->accept();
            return true;
        }
        return QMainWindow::eventFilter(watched, event);
    }
    if (keyEvent->isAutoRepeat()) return true;
    if (!pressed) {
        if (input_->keyEvent(key, false)) return true;
        return picoFocused || QMainWindow::eventFilter(watched, event);
    }
    if (modifiers != Qt::NoModifier)
        return picoFocused || QMainWindow::eventFilter(watched, event);
    if (input_->keyEvent(key, true)) return true;
    // Pico tools are part of the controller surface: unused keys must not
    // navigate widgets or activate a focused button instead of the game.
    return picoFocused || QMainWindow::eventFilter(watched, event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (loading_ || videoExporting_) { event->ignore(); return; }
    if (event->mimeData()->hasUrls()) {
        for (const QUrl& url : event->mimeData()->urls()) {
            if (url.isLocalFile() && isSupportedDropFile(url.toLocalFile())) {
                event->acceptProposedAction();
                return;
            }
        }
    }
    event->ignore();
}

void MainWindow::dropEvent(QDropEvent* event) {
    if (loading_ || videoExporting_) { event->ignore(); return; }
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile() && isSupportedDropFile(url.toLocalFile())) {
            raise();
            activateWindow();
            openRom(url.toLocalFile());
            event->acceptProposedAction();
            return;
        }
    }
    event->ignore();
}

void MainWindow::changeEvent(QEvent* event) {
    if (event->type() == QEvent::ActivationChange && !isActiveWindow())
        releaseInput(gamepadMenuVisible_ || menuPauseActive_ || QApplication::activePopupWidget());
    if (event->type() == QEvent::WindowStateChange) {
        const auto* change = static_cast<QWindowStateChangeEvent*>(event);
#ifdef Q_OS_WIN
        // An intermediate monitor/DPI geometry can make Qt report a normal
        // window before the native fullscreen move has finished.
        if (windowsFullscreenRequested_ && !isFullScreen() && !isMinimized()) {
            overrideWindowState(windowState() | Qt::WindowFullScreen);
            return;
        }
#endif
        if (fullscreenAction_) {
            const QSignalBlocker blocker(fullscreenAction_);
            fullscreenAction_->setChecked(isFullScreen());
        }
        if (isFullScreen() && !(change->oldState() & Qt::WindowFullScreen)) {
            menuBar()->hide();
        } else if (!isFullScreen() && !isMinimized() && !gamepadMode_) {
            menuBar()->show();
        }
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if(tasDialog_ && !tasDialog_->confirmDiscard()){event->ignore();return;}
    releaseInput();
    if (videoActive_ || videoPending_ || videoExporting_) {
        event->ignore();
        closeAfterVideo_ = true;
        stopVideoCapture();
        return;
    }
    if (movieMode_ == 1 || (moviePending_ && moviePendingMode_ == 1) ||
        session_.hasActiveMovieRecording() || session_.hasUnsavedMovie() || session_.movieFileOperationPending()) {
        event->ignore();
        if (!closeAfterMovie_) {
            closeAfterMovie_ = true;
            moviePending_ = true;
            moviePendingMode_ = 0;
            updateMovieActions();
            // Detached file writes must finish (or report an error) before the
            // close handshake succeeds. The session remains responsive meanwhile.
            if (session_.hasUnsavedMovie() || session_.movieFileOperationPending())
                session_.stopMovie();
            else session_.closeGame(); // Save/unload with the battery guard retained.
        }
        return;
    }
    if (luaScriptsDialog_ && !luaScriptsDialog_->confirmDiscardEdits()) { event->ignore(); return; }
    if (volumeSaveTimer_ && volumeSaveTimer_->isActive()) flushVolumePreference();
    settings_.setValue(QStringLiteral("ui/picoPanelWidth"),picoWindows_->workspaceWidthPercent());
    settings_.setValue(QStringLiteral("window/fullscreen"), isFullScreen());
    settings_.setValue(QStringLiteral("window/geometry"),
                       isFullScreen() && !windowedGeometry_.isEmpty() ?
                           windowedGeometry_ : saveGeometry());
    settings_.sync();
    QMainWindow::closeEvent(event);
}
