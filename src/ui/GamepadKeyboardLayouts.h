#pragma once
#include <QObject>
#include <QVector>
#include <QString>
#include <QTimer>
#include <memory>
class QThread;
// A snapshot of OS-enabled layouts. No keyboard hooks, input injection, or
// activation of another system layout. The couch keyboard owns only its text.
class GamepadKeyboardLayouts final : public QObject {
    Q_OBJECT
public:
    struct Layout {QString name;QVector<QString> normal,shift,altGr,shiftAltGr;};
    explicit GamepadKeyboardLayouts(QObject* parent=nullptr);
    ~GamepadKeyboardLayouts() override;
    void refresh();
    const QVector<Layout>& layouts() const {return layouts_;}
    static Layout fallback();
signals:
    void changed();
private:
    struct Job;
    std::shared_ptr<Job> job_;
    QThread* worker_=nullptr;
    QTimer poll_;
    QVector<Layout> layouts_;
};
