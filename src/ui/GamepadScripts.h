#pragma once
#include <QObject>
#include <memory>
class GamepadMenu;
class LuaScriptsDialog;
class ScriptPanelManager;
// Presentation only: source preparation, script state and acknowledged panel
// events remain owned by the existing desktop/session services.
class GamepadScripts final : public QObject {
public:
    GamepadScripts(GamepadMenu&, LuaScriptsDialog&, ScriptPanelManager&);
    ~GamepadScripts() override;
    void open();
private:
    struct Impl;
    std::unique_ptr<Impl> d;
};
