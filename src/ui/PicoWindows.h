#pragma once
#include <QObject>
#include <QByteArray>
#include <memory>
#include "input/MenuNavigation.h"
class QWidget;class EmulationSession;
class PicoWindows final:public QObject {
    Q_OBJECT
public:
    PicoWindows(EmulationSession&,QString dataRoot,QWidget* owner);
    ~PicoWindows() override;
    void setGame(const QByteArray& hash,unsigned profile);
    void reloadPacks();void showBook();void showTablet();void showDevices();
    void toggleWindow(int index); // Desktop View menu; couch mode opens the corresponding tab.
    // A presentation of the same controls/input, embedded in GameView.
    void setGamepadMode(bool enabled, QWidget* host);
    void setWorkspaceSuspended(bool suspended);
    void setWorkspaceTheme(bool dark);
    bool workspaceVisible() const;
    bool workspaceOpen() const;
    void setWorkspaceOpen(bool open);
    int workspaceWidthPercent() const;
    void setWorkspaceWidthPercent(int percent);
    bool workspaceNavigating() const;
    bool workspacePenActive() const;
    bool workspaceMouseActive() const;
    int workspaceWidth() const;
    void navigate(MenuNavigation);
    bool returnToWorkspaceNavigation();
    void confirm(bool pressed);
    void cancelWorkspaceInput();
    void movePen(double dx, double dy);
    void setPenPressed(bool pressed);
    void setWorkspaceHints(const QString& confirm, const QString& back, const QString& menu, const QString& pen);
    bool ownsWindow(QWidget*) const;
    bool active() const;
    bool hasMouse() const;
    bool keyboardInput() const;
signals:
    void keyboardCaptureChanged();
    void workspaceChanged();
    void mouseMotion(double dx,double dy);
    void mouseButtonsChanged(unsigned buttons);
protected:
    bool eventFilter(QObject*,QEvent*) override;
private:
    struct Impl;std::unique_ptr<Impl> d;
};
