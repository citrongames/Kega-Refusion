#pragma once
#include "input/InputManager.h"
#include <QDialog>
#include <QMap>
class QComboBox;
class QTableWidget;
class QLabel;
class QTimer;
// Edits UI-only bindings; game/command profiles are never part of these drafts.
class MenuControlsDialog final : public QDialog {
public:
    explicit MenuControlsDialog(InputManager& input,QWidget* parent=nullptr);
    ~MenuControlsDialog() override;
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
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
    void apply();
};
