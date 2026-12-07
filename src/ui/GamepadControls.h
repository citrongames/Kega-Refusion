#pragma once
#include "input/InputManager.h"
#include <QObject>
#include <QPointer>
class GamepadMenu;
class QMenu;
class QAction;
// Small controller for the existing cascading menu, not another input poller.
class GamepadControls final : public QObject {
    Q_OBJECT
public:
    GamepadControls(InputManager& input,GamepadMenu& menu);
private:
    InputManager& input_;
    GamepadMenu& menu_;
    QMenu *root_,*playerMenu_,*devices_,*buttons_,*commands_,*options_,*capture_;
    QAction *device_,*deadzone_,*background_,*mouseCapture_,*waiting_,*accept_,*retry_;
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
};
