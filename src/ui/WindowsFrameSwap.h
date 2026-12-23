#pragma once

#include <QOpenGLExtraFunctions>
#include <QOpenGLWidget>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <QSemaphore>
#include <QTimer>
#include <QWindow>
#include <qt_windows.h>
#include <functional>
#include <system_error>
#include <thread>

// Only the completed back buffer crosses threads. Qt, input, painting and
// the OpenGL context stay on the GUI thread. Never queue a second swap.
class WindowsFrameSwap final : public QObject {
public:
    explicit WindowsFrameSwap(QOpenGLWidget* view) : view_(view) {
        poll_.setTimerType(Qt::PreciseTimer);
        poll_.setInterval(1);
        connect(&poll_, &QTimer::timeout, this, &WindowsFrameSwap::presentIfReady);
    }

    std::function<void(bool)> completed;

    ~WindowsFrameSwap() override {
        detach();
        if (worker_.joinable()) {
            ready_.release(); // A null DC ends the worker.
            worker_.join();
        }
    }

    // A regular desktop window is already synchronized by the compositor.
    // Avoid waiting for a second vertical blank in WGL. Limit this change to
    // the game swap: Qt and fullscreen may use the very same drawable.
    void initializeInterval(QOpenGLContext* ctx) {
        getInterval_ = reinterpret_cast<GetInterval>(ctx->getProcAddress("wglGetSwapIntervalEXT"));
        setInterval_ = reinterpret_cast<SetInterval>(ctx->getProcAddress("wglSwapIntervalEXT"));
    }

    bool beginWindowSwap() {
        if (!getInterval_ || !setInterval_) return false;
        const int interval = getInterval_();
        if (interval == 0) return true;
        if (interval < 0 || !setInterval_(0)) return false;
        restoreInterval_ = interval;
        return true;
    }

    void endWindowSwap() {
        if (restoreInterval_) {
            setInterval_(restoreInterval_);
            restoreInterval_ = 0;
        }
    }

    bool busy() const { return fence_ || !idle_.available(); }

    void drain() {
        // Qt will composite a fresh frame, so cancel an unfinished direct one.
        if (fence_) {
            poll_.stop();
            if (auto* gl = functions()) gl->glDeleteSync(fence_);
            fence_ = nullptr;
        }
        if (!idle_.available()) {
            idle_.acquire();
            idle_.release();
        }
    }

    bool attach(QWindow* window) {
        if (disabled_) return false;
        if (window_ == window && dc_) return true;
        detach();
        // An application-supplied OpenGL implementation owns its swap path.
        const auto* ctx = view_->context();
        if (qEnvironmentVariableIsSet("QT_OPENGL_DLL") || ctx->isOpenGLES() ||
            (ctx->format().version() < qMakePair(3, 2) && !ctx->hasExtension("GL_ARB_sync"))) {
            disabled_ = true;
            return false;
        }
        hwnd_ = reinterpret_cast<HWND>(window->winId());
        if (!hwnd_) return false;
        dc_ = GetDC(hwnd_);
        if (!dc_) return false;
        window_ = window;
        window->installEventFilter(this);
        if (!worker_.joinable()) {
            try {
                worker_ = std::thread([this] { run(); });
            } catch (const std::system_error&) {
                disabled_ = true;
                detach();
                return false;
            }
        }
        return true;
    }

    void submit() {
        auto* gl = view_->context()->extraFunctions();
        // glFlush alone permits a swap before the back buffer is complete.
        // glFinish can busy-wait for an entire refresh on some WGL drivers.
        fence_ = gl->glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        gl->glFlush();
        view_->makeCurrent();
        if (fence_) presentIfReady();
        else fail();
    }

    void detach() {
        drain();
        if (window_) window_->removeEventFilter(this);
        window_ = nullptr;
        if (dc_) ReleaseDC(hwnd_, dc_);
        dc_ = nullptr;
    }

protected:
    bool eventFilter(QObject* object, QEvent* event) override {
        if (object == window_ && event->type() == QEvent::PlatformSurface &&
            static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() ==
                QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed)
            detach();
        return false;
    }

private:
    QOpenGLExtraFunctions* functions() {
        auto* ctx = view_->context();
        if (!ctx || !ctx->isValid()) return nullptr;
        if (QOpenGLContext::currentContext() != ctx) view_->makeCurrent();
        return QOpenGLContext::currentContext() == ctx ? ctx->extraFunctions() : nullptr;
    }

    void fail() {
        disabled_ = true;
        completed(false);
    }

    void presentIfReady() {
        if (!fence_) return;
        auto* gl = functions();
        if (!gl) {
            poll_.stop();
            fence_ = nullptr;
            fail();
            return;
        }
        const GLenum status = gl->glClientWaitSync(fence_, 0, 0);
        if (status == GL_TIMEOUT_EXPIRED) {
            if (!poll_.isActive()) poll_.start();
            return;
        }
        poll_.stop();
        gl->glDeleteSync(fence_);
        fence_ = nullptr;
        if (status == GL_WAIT_FAILED) {
            fail();
            return;
        }
        idle_.acquire();
        ready_.release();
    }

    void run() {
        for (;;) {
            ready_.acquire();
            if (!dc_) return;
            const bool ok = SwapBuffers(dc_) != FALSE;
            idle_.release();
            QMetaObject::invokeMethod(this, [this, ok] {
                if (!ok) disabled_ = true;
                completed(ok);
            }, Qt::QueuedConnection);
        }
    }

    using GetInterval = int (WINAPI*)();
    using SetInterval = BOOL (WINAPI*)(int);
    GetInterval getInterval_ = nullptr;
    SetInterval setInterval_ = nullptr;
    int restoreInterval_ = 0;
    QOpenGLWidget* view_;
    GLsync fence_ = nullptr;
    QTimer poll_;
    QPointer<QWindow> window_;
    HWND hwnd_ = nullptr;
    HDC dc_ = nullptr;
    bool disabled_ = false;
    QSemaphore ready_, idle_{1};
    std::thread worker_;
};
