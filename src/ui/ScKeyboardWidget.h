#pragma once
#include "input/MenuNavigation.h"
#include <QWidget>
#include <array>
#include <functional>
#include <bitset>

class QAction;
class QCheckBox;

class ScKeyboardWidget final : public QWidget {
public:
    ScKeyboardWidget(QWidget* owner, bool panel, QAction& capture);
    void configure(unsigned profile);
    void releaseKeys();
    bool physical(QKeyEvent*, int position = 0);
    void navigate(MenuNavigation);
    void confirm(bool);
    std::function<void(const QByteArray&)> changed;
    std::function<void()> dismiss;
protected:
    void paintEvent(QPaintEvent*) override;
    void closeEvent(QCloseEvent*) override;
    bool event(QEvent*) override;
    QSize sizeHint() const override;
private:
    QRect keyRect(int index) const;
    int hit(QPoint point) const;
    void press(int index, bool down);
    void send();
    QAction& capture_;
    QCheckBox* captureBox_ = nullptr;
    bool panel_, japanese_ = false;
    int selected_ = 1, pressed_ = -1;
    std::bitset<85> physical_, virtual_, last_;
};
