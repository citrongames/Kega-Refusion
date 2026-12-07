#pragma once
#include "input/MenuNavigation.h"
#include <QWidget>
#include <QImage>
#include <QPointer>
#include <QVector>
class QAction;
// A sibling of GameView: UI never enters the game framebuffer or recordings.
class GamepadMenu final : public QWidget {
    Q_OBJECT
public:
    explicit GamepadMenu(QWidget* parent = nullptr);
    void addEntry(QAction* action, int section = 0, bool adjustable = false);
    void setBackground(const QImage& image, double aspect, bool stretch);
    void clearBackground();
    void setGameTitle(const QString& title);
    void setDeviceHints(const QString& name, const QString& confirm, const QString& back);
    void navigate(MenuNavigation navigation);
    bool handleKey(QKeyEvent* event);
    void resetSelection();
    QAction* selectedAction() const;
signals:
    void activated(QAction* action);
    void adjusted(QAction* action, int direction);
    void backRequested();
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
private:
    struct Entry { QPointer<QAction> action; int section; bool adjustable; };
    QVector<Entry> entries_;
    QImage background_;
    double backgroundAspect_ = 4.0/3.0;
    bool backgroundStretch_ = false;
    QString title_, device_, confirm_, back_;
    int section_ = 0, selected_ = 0, first_ = 0;
    qreal scale() const;
    QRect panelRect() const;
    QRect rowsRect() const;
    int rowHeight() const;
    QVector<int> visibleEntries() const;
    void ensureSelection();
    void selectSection(int section);
};
