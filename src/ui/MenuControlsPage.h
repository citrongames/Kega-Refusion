#pragma once
#include "input/InputManager.h"
#include <QWidget>
#include <QMap>
class QComboBox;
class QTableWidget;
class QLabel;
class QTimer;
// Edits UI-only bindings; game/command profiles are never part of these drafts.
class MenuControlsPage final : public QWidget {
    Q_OBJECT
public:
    explicit MenuControlsPage(InputManager& input,QWidget* parent=nullptr);
    ~MenuControlsPage() override;
    void apply();
    void cancelCapture();
    bool capturing() const { return captureRow_>=0 || !sequence_.isEmpty(); }
signals:
    void menuCommandRequested();
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
private:
    InputManager& input_;
    QComboBox* devices_;
    QTableWidget* table_;
    QLabel* status_;
    QTimer* timer_;
    QMap<QString,PlayerMapping> drafts_;
    PlayerMapping keys_;
    QVector<int> sequence_;
    int captureRow_=-1,captureColumn_=0;
    QString captureDevice_;
    QString deviceKey()const;
    PlayerMapping& draft();
    void refreshDevices();
    void refresh();
    void begin(int row,int column);
    void stop();
    void advance();
    void clear(int row,int column);
};
