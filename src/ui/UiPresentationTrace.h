#pragma once
#include <QObject>
#include <QApplication>
#include <vector>
#include <QAbstractNativeEventFilter>
#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <array>
#include <atomic>
#include <memory>
class QWidget;
class QOpenGLWidget;
class QOpenGLContext;
class QThread;
class GamepadMenu;

// Temporary, bounded diagnostics for the intermittent Windows menu flash.
// Never changes HWNDs/focus. Temporary front-buffer probes restore GL state.
class UiPresentationTrace final : public QObject, public QAbstractNativeEventFilter {
public:
    UiPresentationTrace(QWidget& window, GamepadMenu& menu, QWidget& video, const QString& dataPath);
    ~UiPresentationTrace() override;
    QString outputPath() const { return outputPath_; }
    static constexpr int Capacity = 16384;
    static constexpr qint64 MaxLogBytes = 8*1024*1024;
protected:
    bool eventFilter(QObject*, QEvent*) override;
    bool nativeEventFilter(const QByteArray&, void*, qintptr*) override;
private:
    friend class PresentationTraceApplication;
    static thread_local UiPresentationTrace* current_;
    int dispatchDepth_=0;
    quint64 dispatchSerial_=0;
    std::vector<unsigned char> probeRow_;
    void probePresentedFrame();
    struct Event {
        qint64 us=0;
        quintptr object=0;
        const char* kind=nullptr;
        int target=0;
        qint64 a=0,b=0,c=0,d=0,e=0;
        char detail[48]{};
    };
    QWidget& window_;
    GamepadMenu& menu_;
    QWidget& video_;
    QPointer<QOpenGLWidget> gpu_;
    QPointer<QOpenGLContext> context_;
    QString outputPath_, started_;
    QElapsedTimer clock_;
    QTimer heartbeat_, flushTimer_;
    std::array<Event,Capacity> ring_{};
    quint64 total_=0, written_=0, queued_=0;
    std::shared_ptr<std::atomic_bool> writeOk_;
    int next_=0,count_=0;
    std::unique_ptr<QThread> writer_;
    int target(QObject*) const;
    void add(const char*,QObject* = nullptr,qint64=0,qint64=0,qint64=0,qint64=0,qint64=0,const char* = nullptr);
    void attachGpu(QObject*);
    void flush();
};

// Measures complete deliveries, including timer slots and queued callbacks.
class PresentationTraceApplication final : public QApplication {
public:
    using QApplication::QApplication;
    bool notify(QObject*, QEvent*) override;
};
