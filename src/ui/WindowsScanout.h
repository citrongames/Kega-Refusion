#pragma once

#include <QPointer>
#include <QScreen>
#include <QWindow>
#include <qt_windows.h>
#include <chrono>
#include <cmath>
#include <vector>

// The Win32 display path is resolved only on a screen/mode change. No
// assumptions about the primary monitor, desktop scaling or total scan lines.
class WindowsScanout {
public:
    ~WindowsScanout() { close(); }
    WindowsScanout() = default;
    WindowsScanout(const WindowsScanout&) = delete;
    WindowsScanout& operator=(const WindowsScanout&) = delete;

    void close() {
        if (line_.adapter) closeAdapter_(&line_.adapter);
        line_ = {};
        screen_ = nullptr;
        period_ = 0;
    }

    qint64 period() const { return period_; }

    qint64 sample(QWindow* window) {
        auto* screen = window->screen();
        if (!screen) return 0;
        if (screen != screen_ || screen->refreshRate() != hz_ || screen->geometry() != geometry_) {
            close();
            screen_ = screen;
            hz_ = screen->refreshRate();
            geometry_ = screen->geometry();
            open(reinterpret_cast<HWND>(window->winId()));
        }
        if (!period_) return 0;
        if (getLine_(&line_) != 0) {
            period_ = 0;
            return 0;
        }
        if (line_.blank || line_.row >= active_) return 0;
        using namespace std::chrono;
        const auto now = duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count();
        return now + period_ * (active_ - line_.row) / total_;
    }

private:
    // The MinGW SDK does not ship d3dkmthk.h. These are the ABI fields of
    // D3DKMT_OPENADAPTERFROMHDC, D3DKMT_GETSCANLINE and D3DKMT_CLOSEADAPTER.
    struct Adapter { HDC dc; UINT handle; LUID id; UINT source; };
    struct Line { UINT adapter, source; BOOLEAN blank; UINT row; };
    template<class T> using Function = LONG (WINAPI*)(T*);
    template<class T> static Function<T> resolve(const char* name) {
        return reinterpret_cast<Function<T>>(reinterpret_cast<void*>(
            GetProcAddress(GetModuleHandleW(L"gdi32.dll"), name)));
    }

    void open(HWND window) {
        const auto acquire = resolve<Adapter>("D3DKMTOpenAdapterFromHdc");
        if (!acquire || !getLine_ || !closeAdapter_) return;
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        if (!GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONULL), &info)) return;
        Adapter adapter{};
        adapter.dc = CreateDCW(info.szDevice, info.szDevice, nullptr, nullptr);
        if (!adapter.dc) return;
        const auto result = acquire(&adapter);
        DeleteDC(adapter.dc);
        if (result != 0) return;
        line_.adapter = adapter.handle;
        line_.source = adapter.source;
        UINT paths = 0, modes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) != ERROR_SUCCESS) return;
        std::vector<DISPLAYCONFIG_PATH_INFO> path(paths);
        std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, path.data(), &modes, mode.data(), nullptr)
            != ERROR_SUCCESS) return;
        const DISPLAYCONFIG_VIDEO_SIGNAL_INFO* signal = nullptr;
        for (UINT i = 0; i < paths; ++i) {
            const auto& src = path[i].sourceInfo;
            if (src.id != adapter.source || src.adapterId.LowPart != adapter.id.LowPart ||
                src.adapterId.HighPart != adapter.id.HighPart) continue;
            const auto index = path[i].targetInfo.modeInfoIdx;
            // A cloned desktop may have multiple different scanout clocks.
            if (signal || index >= modes || mode[index].infoType != DISPLAYCONFIG_MODE_INFO_TYPE_TARGET)
                return;
            signal = &mode[index].targetMode.targetVideoSignalInfo;
        }
        if (!signal || signal->scanLineOrdering != DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE ||
            !signal->vSyncFreq.Denominator || !signal->activeSize.cy ||
            signal->totalSize.cy < signal->activeSize.cy) return;
        const auto rate = double(signal->vSyncFreq.Numerator) / signal->vSyncFreq.Denominator;
        if (rate < 1 || std::abs(rate - hz_) > 1) return;
        active_ = signal->activeSize.cy;
        total_ = signal->totalSize.cy;
        period_ = qRound64(1.e9 / rate);
    }

    LONG (WINAPI* getLine_)(Line*) = resolve<Line>("D3DKMTGetScanLine");
    LONG (WINAPI* closeAdapter_)(UINT*) = resolve<UINT>("D3DKMTCloseAdapter");
    QPointer<QScreen> screen_;
    QRect geometry_;
    qreal hz_ = 0;
    UINT active_ = 0, total_ = 0;
    qint64 period_ = 0;
    Line line_{};
};
