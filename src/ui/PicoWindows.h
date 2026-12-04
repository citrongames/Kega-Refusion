#pragma once
#include <QObject>
#include <QByteArray>
#include <memory>
class QWidget;class EmulationSession;
class PicoWindows final:public QObject {
    Q_OBJECT
public:
    PicoWindows(EmulationSession&,QString dataRoot,QWidget* owner);
    ~PicoWindows() override;
    void setGame(const QByteArray& hash,unsigned profile);
    void reloadPacks();void showBook();void showTablet();void showDevices();
    bool ownsWindow(QWidget*) const;
    bool active() const;
    bool hasMouse() const;
    bool keyboardInput() const;
signals:
    void keyboardCaptureChanged();
protected:
    bool eventFilter(QObject*,QEvent*) override;
private:
    struct Impl;std::unique_ptr<Impl> d;
};
