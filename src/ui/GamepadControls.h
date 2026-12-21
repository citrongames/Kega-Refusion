#pragma once
#include "input/InputManager.h"
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <functional>
class GamepadMenu;
class QMenu;
class QAction;
// Small controller for the existing cascading menu, not another input poller.
class GamepadControls final : public QObject {
    Q_OBJECT
public:
    GamepadControls(InputManager& input,GamepadMenu& menu, std::function<bool()> hardwareLocked = {});
    ~GamepadControls() override;
protected:
    bool eventFilter(QObject*, QEvent*) override;
private:
    std::function<bool()> hardwareLocked_;
    bool locked() const;
    bool chained() const;
    bool jcartPlayer() const;
    bool applyHardware(PlayerMapping mapping);
    void populateAdapters();
    void populateTypes();
    void populateSources();
    void populateMouseButtons();
    bool captureKey(QKeyEvent* event);
    void applyKey(int key);
    void updateCaptureReady();
    void adjust(QAction* action, int direction);
    InputManager& input_;
    GamepadMenu& menu_;
    QMenu *root_,*playerMenu_,*devices_,*buttons_,*commands_,*options_,*capture_;
    QAction *device_,*deadzone_,*background_,*mouseCapture_,*waiting_,*accept_,*retry_;
    QMenu *adapters_,*types_,*sources_,*mouseButtons_;
    QAction *adapter_,*type_,*sixButton_,*secondGun_,*aim_,*crosshair_,*sensitivity_,*source_;
    enum class Source { Pad, Keyboard, Mouse };
    Source sourceKind_=Source::Pad;
    int pendingKey_=0;
    QSet<int> heldKeys_;
    QTimer captureTimer_;
    QVector<QAction*> players_;
    ConsoleProfile profile_=ConsoleProfile::MegaDrive;
    int player_=0,target_=0;
    QVector<int> sequence_;
    PadBinding pending_;
    QString captureDevice_;
    bool waitingForInput_=false;
    void refreshRoot();
    void refreshPlayer();
    void populateDevices();
    void populateBindings(QMenu* page,bool commands);
    QString bindingName(int target) const;
    QString targetName(int target) const;
    void refreshOptions();
    void startCapture();
    void stopCapture();
    void captured(const PadBinding& binding);
    void applyCaptured();
    void clearBinding();
    void setDevice(const QString& key);
    PlayerMapping editableMapping(int player) const;
    bool navigationEditing_=false;
    QString navigationDevice_;
    QMenu* navigationPage_;
#ifdef Q_OS_ANDROID
    QMenu* touchButtons_;
#endif
    PlayerMapping pendingNavigation_;
    QString selectedDevice() const;
    void refreshNavigation();
};
