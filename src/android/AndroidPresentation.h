#pragma once

#include "FramePresentation.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <QByteArray>
#include <array>
#include <time.h>

namespace AndroidVideo {
class Presentation {
public:
    // Qt's widget only exposes the window EGL surface after composition.
    // Direct rendering can schedule the current frame before its swap.
    void afterSwap() {
        if (bindWindow()) schedule(false);
    }
    bool available() const { return available_; }
    bool bindWindow() {
        const EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
        const EGLDisplay display = eglGetCurrentDisplay();
        if (surface == EGL_NO_SURFACE || display == EGL_NO_DISPLAY) return false;
        if (surface != surface_ || display != display_) {
            display_ = display;
            surface_ = surface;
            supported_ = supported();
            available_ = supported_;
            widget_ = {};
            direct_ = {};
            pending_ = {};
        }
        return supported_;
    }
    struct ClockSample { EGLnsecsANDROID deadline = 0, period = 0; };
    ClockSample beforeSwap() { return schedule(true); }

private:
    struct Submission {
        EGLuint64KHR id = 0;
        EGLnsecsANDROID submitted = 0;
    };
    void sample(EGLnsecsANDROID now) {
        EGLuint64KHR id;
        if (!nextId_ || !timestamps_ || !nextId_(display_, surface_, &id)) return;
        // A few swaps behind the producer the fence is normally signalled.
        // Missing or pending timestamps don't stall playback.
        auto& frame = pending_[id % pending_.size()];
        if (frame.submitted && id - frame.id == pending_.size()) {
            constexpr EGLint name = EGL_RENDERING_COMPLETE_TIME_ANDROID;
            EGLnsecsANDROID done = 0;
            if (timestamps_(display_, surface_, frame.id, 1, &name, &done) && done > frame.submitted)
                direct_.completed(done - frame.submitted);
        }
        frame = {id, now};
    }
    ClockSample schedule(bool direct) {
        constexpr EGLint names[] = { EGL_COMPOSITE_DEADLINE_ANDROID, EGL_COMPOSITE_INTERVAL_ANDROID,
                                     EGL_COMPOSITE_TO_PRESENT_LATENCY_ANDROID };
        EGLnsecsANDROID timing[3]{};
        timespec ts{};
        if (!getTiming_(display_, surface_, 3, names, timing) || clock_gettime(CLOCK_MONOTONIC, &ts)) {
            available_ = false;
            return {};
        }
        const auto now = ts.tv_sec * 1000000000LL + ts.tv_nsec;
        if (direct) sample(now);
        const auto target = direct ? direct_.current(now, timing[0], timing[1], timing[2])
                                   : widget_.next(now, timing[0], timing[1], timing[2]);
        // A newly exposed surface may not have compositor timings yet.
        // Qt swaps keep probing that surface until a valid submission succeeds.
        if (target) available_ = present_(display_, surface_, target);
        return target && available_ ? ClockSample{timing[0], timing[1]} : ClockSample{};
    }
    bool supported() {
        const auto extensions = QByteArray(eglQueryString(display_, EGL_EXTENSIONS)).split(' ');
        if (!extensions.contains("EGL_ANDROID_get_frame_timestamps") ||
            !extensions.contains("EGL_ANDROID_presentation_time")) return false;
        getTiming_ = reinterpret_cast<PFNEGLGETCOMPOSITORTIMINGANDROIDPROC>(
            eglGetProcAddress("eglGetCompositorTimingANDROID"));
        present_ = reinterpret_cast<PFNEGLPRESENTATIONTIMEANDROIDPROC>(
            eglGetProcAddress("eglPresentationTimeANDROID"));
        nextId_ = reinterpret_cast<PFNEGLGETNEXTFRAMEIDANDROIDPROC>(
            eglGetProcAddress("eglGetNextFrameIdANDROID"));
        timestamps_ = reinterpret_cast<PFNEGLGETFRAMETIMESTAMPSANDROIDPROC>(
            eglGetProcAddress("eglGetFrameTimestampsANDROID"));
        // Some drivers report no compositor deadlines until the window
        // opts in. EGL owns the timestamps for the lifetime of this surface.
        return getTiming_ && present_ &&
               eglSurfaceAttrib(display_, surface_, EGL_TIMESTAMPS_ANDROID, EGL_TRUE);
    }
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    PFNEGLGETCOMPOSITORTIMINGANDROIDPROC getTiming_ = nullptr;
    PFNEGLPRESENTATIONTIMEANDROIDPROC present_ = nullptr;
    PFNEGLGETNEXTFRAMEIDANDROIDPROC nextId_ = nullptr;
    PFNEGLGETFRAMETIMESTAMPSANDROIDPROC timestamps_ = nullptr;
    std::array<Submission,4> pending_{};
    PresentationClock widget_;
    PresentationClock direct_;
    bool supported_ = false;
    bool available_ = false;
};
} // namespace AndroidVideo
