#pragma once
#include "ControllerType.h"
#include "MenuNavigation.h"
#include "ControllerTopology.h"
#include <QByteArray>
#include <QObject>
#include <QMap>
#include <QSet>
#include <QString>
#include <QVector>
#include <memory>

class QKeyEvent;

// Targets 0..15 are libretro joypad IDs. Commands are separate from game inputs.
// Qt uses Windows Set-1 codes or XKB keycodes (evdev + 8) on Linux.
enum class KeyboardScanCodes { Native, Windows, Xkb, Unavailable };
enum InputCommand { PauseCommand=16, FastForwardCommand, SaveCommand, LoadCommand,
                    ResetCommand, FullscreenCommand, MuteCommand, NextSlotCommand,
                    PreviousSlotCommand, MenuCommand, RewindCommand, HardResetCommand, FrameAdvanceCommand,
                    FrameBackCommand, SpeedDecreaseCommand, SpeedIncreaseCommand, SpeedResetCommand,
                    SaveFileCommand, LoadFileCommand, ScreenshotCommand,
                    VolumeDownCommand, VolumeUpCommand, InputCommandEnd };
struct PadBinding {
    enum Kind { None, Button, Axis, Hat, Automatic };
    Kind kind = None;
    int index = 0;
    int direction = 0; // axis: -1/+1, hat: SDL hat direction bit.
    bool operator==(const PadBinding& b) const { return kind==b.kind && index==b.index && direction==b.direction; }
};
Q_DECLARE_METATYPE(PadBinding)
struct InputDevice { int instanceId=-1; QString key; QString name; };
struct PlayerMapping {
    bool connected = true; // Virtual port or chained Justifier; defaults disable ports after A.
    bool sixButton = true; // Mega Drive pad type; bindings survive device changes.
    ControllerType controllerType = ControllerType::Pad;
    AimSource aimSource = AimSource::Mouse; // The chained second Justifier defaults to a stick.
    bool showCrosshair = true;
    QString deviceKey = QStringLiteral("auto"); // auto, none, or persistent device key
    QMap<int,PadBinding> pad;
    QMap<int,PadBinding> padSecondary; // Optional second alternative, independent of slot 0.
    QMap<int,int> keyboard; // target -> physical Qt key; KeypadModifier preserves keypad position
    QMap<int,int> keyboardSecondary;
    QMap<int,QMap<int,int>> mouse; // controller type -> target -> Qt::MouseButton (0 = unbound)
    QMap<int,QMap<int,int>> mouseSecondary;
    int keyboardBinding(int target, int slot) const { return (slot == 1 ? keyboardSecondary : keyboard).value(target, 0); }
    void setKeyboardBinding(int target, int slot, int key) { (slot == 1 ? keyboardSecondary : keyboard)[target] = key; }
    PadBinding padBinding(int target, int slot) const { return (slot == 1 ? padSecondary : pad).value(target); }
    void setPadBinding(int target, int slot, const PadBinding& binding) { (slot == 1 ? padSecondary : pad)[target] = binding; }
    int mouseBinding(ControllerType type, int target, int slot) const { return (slot == 1 ? mouseSecondary : mouse).value(int(type)).value(target, 0); }
    void setMouseBinding(ControllerType type, int target, int slot, int button) { (slot == 1 ? mouseSecondary : mouse)[int(type)][target] = button; }
    int deadzonePercent = 25;
    int mouseSensitivity = 100; // Relative mouse speed, percent (25..400), per profile/player.
    int analogSensitivity = 100; // Relative-device stick speed, percent (25..400).
};
class InputManager final : public QObject {
    Q_OBJECT
public:
    explicit InputManager(const QString& settingsPath, QObject* parent=nullptr);
    ~InputManager() override;
    QVector<InputDevice> devices() const;
    QString assignedDeviceKey(unsigned player) const;
    PlayerMapping mapping(ConsoleProfile profile, int player) const;
    PlayerMapping ordinaryMapping(ConsoleProfile profile, int player) const;
    void setMapping(ConsoleProfile profile, int player, const PlayerMapping& mapping);
    static PlayerMapping defaultMapping(ConsoleProfile profile, int player);
    static QString bindingName(const PadBinding& binding);
    QString bindingName(ConsoleProfile profile, const QString& deviceKey, int target,
                        const PadBinding& binding) const;
    // Compare at capture time, including the selected device's automatic mapping.
    bool capturedBindingConflicts(ConsoleProfile profile, const QString& deviceKey, int target,
                                  const PadBinding& configured, const PadBinding& captured) const;
    static QString profileName(ConsoleProfile profile);
    static QVector<int> gameTargets(ConsoleProfile profile, bool sixButton = true,
                                    ControllerType type = ControllerType::Pad);
    static QString targetName(ConsoleProfile profile, int target,
                              ControllerType type = ControllerType::Pad);
    bool jcart() const;
    unsigned jcartPlayerBase() const;
    void setHeartBeat(bool enabled);
    void setJCart(bool enabled); // transient cartridge hardware, never persisted
    ControllerAdapter adapter() const;
    ControllerAdapter adapter(ConsoleProfile profile) const;
    bool adapterConnection(ConsoleProfile profile, unsigned player) const;
    void setAdapter(ConsoleProfile profile, ControllerAdapter adapter);
    void setProfile(ConsoleProfile profile);
    void setMovieControllers(const QByteArray& controllersJson);
    ConsoleProfile profile() const;
    bool isConnected(unsigned player) const;
    bool sixButton(unsigned player) const;
    ControllerType controllerType(unsigned player) const;
    ControllerType requestedControllerType(unsigned player) const;
    bool aimWithMouse(unsigned player) const;
    int mouseSensitivity(unsigned player) const;
    unsigned mouseButtonMask(unsigned player, unsigned qtButtons) const;
    void setNetworkInputSourceEnabled(bool enabled); // transient local P1 pad source for online pad roles
    void setPicoPenEnabled(bool enabled); // Menu directions + right stick; existing Pico target 8 contact.
    bool picoPenKeyEvent(const QKeyEvent& event); // Consumes assigned menu directions/Confirm only in live pen mode.
    void setEnabled(bool enabled); // foreground keyboard, pad commands, and mouse input
    bool backgroundGamepadEnabled() const;
    void setBackgroundGamepadEnabled(bool enabled); // persistent preference
    bool mouseCaptureEnabled() const;
    void setMouseCaptureEnabled(bool enabled); // persistent preference
    void setBackgroundGamepadActive(bool active); // MainWindow's game/modal focus gate
    static int keyboardKey(const QKeyEvent& event);
    static int keyboardKey(int logicalKey, quint32 nativeScanCode = 0,
                           KeyboardScanCodes codes = KeyboardScanCodes::Native,
                           Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    static int keyboardChord(const QKeyEvent& event); // Physical key with Ctrl/Shift/Alt/Meta modifiers.
    int commandKey(int command, int slot = 0) const; // 0 means unbound; slots 0 and 1 are alternatives.
    void setCommandKeyBindings(const QMap<int,QVector<int>>& keys); // Complete map; omitted commands use defaults.
    void setCommandKeys(const QMap<int,int>& keys); // Complete map; omitted commands use defaults.
    static int defaultCommandKey(int command, int slot = 0);
    static bool reservedKeyboardKey(int key);
    bool hasGameplayKey(int key) const;
    bool keyEvent(int key, bool pressed);
    void releaseKeyboard();
    void beginCapture(const QString& deviceKey, int player); // arm each input independently; ignore a previously held input
    void cancelCapture();
    bool capturing() const;
    void setSystemMenuAvailable(bool available);
    static QVector<int> menuTargets();
    static QString menuTargetName(int target);
    static PlayerMapping defaultMenuMapping();
    PlayerMapping menuMapping(const QString& deviceKey = {}) const;
    void setMenuMapping(const QString& deviceKey, const PlayerMapping& mapping);
    void assignMenuKey(PlayerMapping& mapping, int target, int key, bool replace = false) const;
    void assignMenuPad(PlayerMapping& mapping, const QString& deviceKey, int target,
                       const PadBinding& binding, bool replace = false);
    static int defaultMenuKeyAction(const QKeyEvent& event);
    int menuKeyAction(const QKeyEvent& event) const;
    QString menuKeyLabel(int target) const;
    void setMenuNavigation(bool active, bool focused = true);
    bool menuNavigationActive() const;
    int menuNavigationOwner() const;
#ifdef Q_OS_ANDROID
    void updateMobileGamepad();
    void setMobileButtons(unsigned buttons, int player=0);
    int touchTarget(ConsoleProfile profile,int player,ControllerType type) const;
    void setTouchTarget(ConsoleProfile profile,int player,ControllerType type,int target);
#endif
    void poll(); // timer calls it; explicit for deterministic virtual joystick tests
signals:
    void systemMenuRequested(); // SDL Guide: Xbox / PS / Home, independent of console mappings.
    void menuNavigated(MenuNavigation navigation);
    void menuConfirmChanged(bool pressed);
    void menuNavigationCancelled();
    void menuBindingsChanged();
    void menuDeviceChanged(const QString& name, const QString& confirm, const QString& back, const QString& sections = {});
    void devicesChanged();
    void adapterChanged(int adapter);
    void jcartChanged(bool enabled);
    void maskChanged(unsigned player, unsigned mask);
    void connectionChanged(unsigned player, bool connected);
    void controllerTypeChanged(unsigned player, bool sixButton);
    void deviceTypeChanged(unsigned player, int type);
    void configurationChanged();
    void backgroundGamepadChanged(bool enabled);
    void mouseCaptureChanged(bool enabled);
    void mouseMotion(unsigned player, double dx, double dy); // relative core pixels from a stick
    void paddleMoved(unsigned player, int position); // signed absolute X, -32768..32767
    void picoPenMoved(double dx, double dy); // normalized tablet/page fractions
    void aimMoved(unsigned player, double dx, double dy); // screen fractions, includes elapsed time
    void commandChanged(int command, bool pressed);
    void commandKeysChanged();
    void captureReady(); // ready for a fresh input; other held controls do not block it
    void bindingCaptured(const PadBinding& binding);
    void captureCancelled();
    void notification(const QString& message);
    void previewChanged(unsigned player, unsigned mask);
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
