#pragma once

#include "FramePresentation.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <QByteArray>
#include <time.h>

namespace AndroidVideo {
class Presentation {
public:
    void afterSwap() {
        // Only here is Qt's compositor context current on the window surface.
        // paintGL renders into the widget's offscreen framebuffer.
        const EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
        const EGLDisplay display = eglGetCurrentDisplay();
        if (surface == EGL_NO_SURFACE || display == EGL_NO_DISPLAY) return;
        if (surface != surface_ || display != display_) {
            surface_ = surface;
            display_ = display;
            clock_ = {};
            available_ = supported();
        }
        if (!available_) return;
        constexpr EGLint names[] = { EGL_COMPOSITE_DEADLINE_ANDROID, EGL_COMPOSITE_INTERVAL_ANDROID,
                                     EGL_COMPOSITE_TO_PRESENT_LATENCY_ANDROID };
        EGLnsecsANDROID timing[3]{};
        timespec ts{};
        if (!getTiming_(display, surface, 3, names, timing) || clock_gettime(CLOCK_MONOTONIC, &ts)) {
            available_ = false;
            return;
        }
        const auto target = clock_.next(ts.tv_sec * 1000000000LL + ts.tv_nsec,
                                        timing[0], timing[1], timing[2]);
        if (target && !present_(display, surface, target)) available_ = false;
    }
private:
    bool supported() {
        const auto extensions = QByteArray(eglQueryString(display_, EGL_EXTENSIONS)).split(' ');
        if (!extensions.contains("EGL_ANDROID_get_frame_timestamps") ||
            !extensions.contains("EGL_ANDROID_presentation_time")) return false;
        getTiming_ = reinterpret_cast<PFNEGLGETCOMPOSITORTIMINGANDROIDPROC>(
            eglGetProcAddress("eglGetCompositorTimingANDROID"));
        present_ = reinterpret_cast<PFNEGLPRESENTATIONTIMEANDROIDPROC>(
            eglGetProcAddress("eglPresentationTimeANDROID"));
        // Some drivers report no compositor deadlines until the window
        // opts in. EGL owns the timestamps for the lifetime of this surface.
        return getTiming_ && present_ &&
               eglSurfaceAttrib(display_, surface_, EGL_TIMESTAMPS_ANDROID, EGL_TRUE);
    }
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    PFNEGLGETCOMPOSITORTIMINGANDROIDPROC getTiming_ = nullptr;
    PFNEGLPRESENTATIONTIMEANDROIDPROC present_ = nullptr;
    PresentationClock clock_;
    bool available_ = false;
};
} // namespace AndroidVideo
