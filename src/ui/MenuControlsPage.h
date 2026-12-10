#pragma once
#include "input/InputManager.h"
#include <QWidget>
#include <QMap>
#include <functional>
class QComboBox;
class QTableWidget;
class QTimer;
// Navigation drafts are local; the opening command reuses ControlsPage drafts.
class MenuControlsPage final : public QWidget {
    Q_OBJECT
public:
    explicit MenuControlsPage(InputManager& input,QWidget* parent=nullptr);
    ~MenuControlsPage() override;
    void apply();
    void assignSelected();
    void startSequence();
    void skipCapture();
    void clearSelected(int column);
    void resetDefaults();
    bool hasSelection() const;
    bool canSkip() const { return captureRow_>=0&&!sequence_.isEmpty(); }
    void cancelCapture();
    bool capturing() const { return captureRow_>=0 || !sequence_.isEmpty(); }
    std::function<PlayerMapping(const QString&)> openingMapping;
    std::function<bool(const QString&)> openingPadAvailable;
    std::function<bool(int,bool)> assignOpeningKey;
    std::function<void(const QString&,const PadBinding&,bool)> assignOpeningPad;
    void refreshBindings() { refresh(); }
signals:
    void feedbackChanged(const QString& message,bool warning=false);
    void stateChanged();
protected:
    bool eventFilter(QObject* watched,QEvent* event) override;
    void hideEvent(QHideEvent* event) override;
private:
    static QVector<int> targets();
    void assignKey(int target,int key,bool replace);
    void assignPad(int target,const PadBinding& binding,bool replace);
    InputManager& input_;
    QComboBox* devices_;
    QTableWidget* table_;
    QTimer* timer_;
    QMap<QString,PlayerMapping> drafts_;
    PlayerMapping keys_;
    QVector<int> sequence_;
    int captureRow_=-1,captureColumn_=0;
    QString captureDevice_;
    QString automaticDevice_;
    QString deviceKey()const;
    PlayerMapping& draft();
    void refreshDevices();
    void refresh();
    void begin(int row,int column);
    void stop();
    void advance();
    void clear(int row,int column);
};
