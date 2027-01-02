#include "ui/GameView.h"
#include "android/CounterAtlas.h"
#include "android/PadHighlights.h"
#include "ui/OsdPalette.h"
#include "core/VideoFrameGeometry.h"

#include <QApplication>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QElapsedTimer>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QImageReader>
#include <QImageWriter>
#include <QMouseEvent>
#include <QOpenGLWidget>
#include <QOpenGLFunctions>
#include <QVector>
#include <QTemporaryDir>
#include <QTimer>
#include <QWindow>

#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool okay, const char* message) {
    if (!okay) throw std::runtime_error(message);
}

void prepare(GameView& view, const QSize& size = QSize(920, 620)) {
    view.resize(size);
    QImage frame(8, 8, QImage::Format_RGB32);
    frame.fill(QColor(37, 58, 81));
    view.setFrame(frame, 4.0 / 3.0);
    view.setAspectMode(GameView::AspectMode::Stretch);
}

QImage render(GameView& view) {
    QImage image(view.size(), QImage::Format_RGB32);
    image.fill(Qt::magenta);
    view.render(&image);
    return image;
}

QRect changedBounds(const QImage& baseline, const QImage& actual) {
    require(baseline.size() == actual.size(), "comparison image sizes differ");
    QRect bounds;
    for (int y = 0; y < actual.height(); ++y) {
        const auto* before = reinterpret_cast<const QRgb*>(baseline.constScanLine(y));
        const auto* after = reinterpret_cast<const QRgb*>(actual.constScanLine(y));
        for (int x = 0; x < actual.width(); ++x)
            if (before[x] != after[x]) bounds |= QRect(x, y, 1, 1);
    }
    return bounds;
}

QRect colorBounds(const QImage& image, const QColor& color) {
    QRect bounds;
    for (int y = 0; y < image.height(); ++y)
        for (int x = 0; x < image.width(); ++x)
            if (image.pixelColor(x, y) == color) bounds |= QRect(x, y, 1, 1);
    return bounds;
}

void requireClosedBorder(const QImage& image, const QColor& color, int thickness) {
    QRect box = colorBounds(image, color);
    require(box.width() > 2 * thickness && box.height() > 2 * thickness,
            "OSD border collapsed at fractional scale");
    for (int i = 0; i < thickness; ++i) {
        for (int x = box.left(); x <= box.right(); ++x)
            require(image.pixel(x, box.top()) == color.rgb() && image.pixel(x, box.bottom()) == color.rgb(),
                    "OSD border missing horizontal pixels");
        for (int y = box.top(); y <= box.bottom(); ++y)
            require(image.pixel(box.left(), y) == color.rgb() && image.pixel(box.right(), y) == color.rgb(),
                    "OSD border missing vertical pixels");
        box.adjust(1, 1, -1, -1);
    }
}

void waitMs(int duration) {
    QEventLoop loop;
    QTimer::singleShot(duration, &loop, &QEventLoop::quit);
    loop.exec();
}

void testReadinessWaiting() {
    GameView view,disconnected;
    prepare(view);prepare(disconnected);
    const auto baseline=render(view),clean=view.captureGameImage();
    view.setReadinessWaiting(true);
    const auto waiting=render(view);
    require(waiting!=baseline,"player readiness waiting OSD missing");
    require(view.captureGameImage()==clean,"readiness waiting leaked into clean screenshot");
    view.setReadinessWaiting(true);
    require(render(view)==waiting,"unchanged readiness waiting changed OSD");
    view.setOsdEnabled(false);
    require(render(view)==baseline,"readiness waiting ignored disabled OSD");
    view.setOsdEnabled(true);
    require(render(view)==waiting,"persistent readiness waiting missing after enabling OSD");
    view.setConnectionWaiting(true);disconnected.setConnectionWaiting(true);
    require(render(view)==render(disconnected),"readiness waiting obscured actual connection loss");
    require(render(view)!=waiting,"readiness waiting falsely labelled connection loss");
    view.setConnectionWaiting(false);
    require(render(view)==waiting,"readiness waiting not restored after connection recovery");
    view.setReadinessWaiting(false);
    require(render(view)==baseline,"readiness waiting OSD persisted after becoming ready");
}

void testAndroidPadHighlights() {
    AndroidVideo::PadHighlights cache;
    for (auto device : {InputDisplayDevice::MegaDrive3, InputDisplayDevice::MegaDrive6,
                        InputDisplayDevice::MasterSystem, InputDisplayDevice::SG1000,
                        InputDisplayDevice::GameGear}) {
        for (qreal scale : {2., 4.5}) {
            InputDisplayState state;
            state.players[0].device = device;
            const QSize size(qCeil(58 * scale), qCeil(30 * scale));
            require(cache.render(state, size, scale).isNull(), "reused stale controller artwork");
            require(QThreadPool::globalInstance()->waitForDone(5000), "controller artwork timed out");
            for (unsigned mask : {0u, 1u, 0x100u, 0x402u, 0x81u, 0x141u, 0x888u}) {
                state.players[0].buttons = mask;
                auto actual = cache.render(state, size, scale);
                // Adjacent B and C on the 3-button pad can share antialiased edge pixels.
                if (device == InputDisplayDevice::MegaDrive3 && mask == 0x141 && actual.isNull()) continue;
                require(!actual.isNull(), "no cached controller artwork");
                QImage expected(size, QImage::Format_ARGB32_Premultiplied);
                expected.fill(Qt::transparent);
                QPainter painter(&expected);
                InputDisplayPainter::paintRow(painter, state, scale);
                painter.end();
                require(actual == expected, "cached combination changed controller pixels");
            }
            state.players[1].device = device;
            require(cache.render(state, size, scale).isNull(), "used single pad for multiplayer");
        }
    }
}

void testAndroidCounters() {
    AndroidVideo::CounterAtlas atlas;
    QFont font(QStringLiteral("Press Start 2P"));
    font.setPixelSize(16);
    font.setStyleStrategy(QFont::NoAntialias);
    for (qreal scale : {1., 1.25, 2.75, 1.5}) {
        auto renderText = [&](const QString& text) {
            QImage image(840, 144, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter p(&image);
            p.scale(scale, scale);
            p.setFont(font);
            const QRect panel(5, 5, 265, 36);
            require(!atlas.draw(p, panel, {12, 27}, QStringLiteral("—")), "initial FPS must fall back");
            require(atlas.draw(p, panel, {12, 27}, text), "numeric OSD not drawn");
            p.end();
            const auto corner = QPointF(5 * scale, 5 * scale).toPoint();
            const int right = qRound(270 * scale) - 1;
            const int bottom = qRound(41 * scale) - 1;
            for (int x : {corner.x(), right})
                for (int y : {corner.y(), bottom})
                    require(image.pixelColor(x, y) == OsdPalette::accent(), "counter corner lost");
            require(image.pixelColor(right + 1, bottom).alpha() == 0, "counter border overflow");
            require(image.pixelColor(right - 12, bottom - 10).alpha() == 218, "counter background lost");
            return image;
        };
        const auto first = renderText(QStringLiteral("0:12:34.567"));
        require(first != renderText(QStringLiteral("0:12:34.568")), "stale timer digit");
        require(first == renderText(QStringLiteral("0:12:34.567")), "counter cache changed output");
    }
}

void testEmulationFpsOverlay() {
    testAndroidCounters();
    testAndroidPadHighlights();
    GameView view;
    prepare(view);
    const auto baseline = render(view);
    const auto clean = view.captureGameImage();
    view.setOsdEnabled(false);
    view.setEmulationFpsEnabled(true);
    view.setEmulationFps(59.9);
    require(render(view) == baseline, "FPS counter ignored the global OSD switch");
    view.setOsdEnabled(true);
    const auto counter = render(view);
    const auto bounds = changedBounds(baseline, counter);
    require(!bounds.isEmpty() && bounds.left() > view.width()/2 && bounds.bottom() < view.height()/2,
            "FPS counter should occupy the upper-right corner");
    require(view.captureGameImage() == clean, "FPS leaked into clean screenshot");
    view.setOsdEnabled(false);
    require(render(view) == baseline, "disabling OSD did not hide the active FPS counter");
    view.setOsdEnabled(true);
    require(render(view) == counter, "global OSD toggle lost the selected FPS counter or its value");
    view.setEmulationFpsEnabled(false);
    require(render(view) == baseline, "FPS did not disappear after disabling its counter");
    view.setRunTimerMode(GameView::RunTimerMode::Time);
    view.setRunTimer(60,1000000);
    const auto timer = changedBounds(baseline, render(view));
    require(timer.top() == bounds.top() && timer.right() == bounds.right() && timer.left() > view.width()/2,
            "Game time should occupy the upper-right corner");
    view.setEmulationFpsEnabled(true);
    const auto stacked = changedBounds(baseline, render(view));
    require(stacked.bottom() >= bounds.bottom() + timer.height() && stacked.right() == timer.right(),
            "Game time should stack below the FPS counter");
    view.setOsdEnabled(false);
    view.setOsdEnabled(true);
    view.setRunTimer(60,1000000); // The session refreshes time when OSD returns.
    require(changedBounds(baseline, render(view)) == stacked,
            "global OSD toggle lost the selected game timer mode");
}

// Exercise the real GL widget. A grab() alone forces a repaint and hides
// the redundant queued update that used to follow a direct video swap.
void testOverlayPacing(int menuHeight) {
    QWidget window;
    GameView view(&window);
    prepare(view);
    view.setRunTimerMode(GameView::RunTimerMode::Time);
    view.setEmulationFpsEnabled(true);
    view.move(0, menuHeight);
    window.resize(view.width(), view.height() + menuHeight);
    window.show();
    window.activateWindow();
    waitMs(250);
    require(window.windowHandle() && window.windowHandle()->isExposed(),
            "overlay pacing test requires a visible, exposed window");
    auto* gl = view.findChild<QOpenGLWidget*>("gpuVideo");
    require(gl && gl->isValid(), "overlay pacing test needs a working GL display");
    require(window.windowHandle()->requestedFormat().swapInterval() == QSurfaceFormat::defaultFormat().swapInterval()
            && gl->format().swapInterval() == QSurfaceFormat::defaultFormat().swapInterval(),
            "Window and game video must inherit the same default swap interval");
    int swaps = 0;
    QObject::connect(gl, &QOpenGLWidget::frameSwapped, &view, [&] { ++swaps; });
    auto flush = [] {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::UpdateRequest);
    };
    flush();
    swaps = 0;
    QImage frame(8, 8, QImage::Format_RGB32);
    frame.fill(Qt::darkBlue);
    int expected = 0;
    auto expectSwap = [&](const char* message) {
        ++expected;
        QElapsedTimer timer;
        timer.start();
        while (swaps < expected && timer.elapsed() < 500) waitMs(1);
        flush();
        require(swaps == expected, message);
    };
    auto present = [&] {
        flush();
        require(swaps == expected, "OSD presented a stale frame before the video");
        frame.fill(QColor(30 + expected, 58, 81));
        view.setFrame(frame, 4.0 / 3.0);
        expectSwap("expected one presentation per video frame with overlays");
    };
    for (int n = 1; n <= 6; ++n) {
        view.setRunTimer(n, n * 16667);
        view.setEmulationFps(59.0 + n / 10.0);
        view.setMovieStatus(2, n, 600, 60.0);
        present();
    }
    view.setRunTimerMode(GameView::RunTimerMode::Frames);
    view.setMovieCounterAsTime(true);
    view.setMovieStatus(1, 7, 0, 60.0);
    view.setVideoRecordingStatus(true);
    view.setMutedStatus(true);
    present();
    InputDisplayState input;
    input.players[0].device = InputDisplayDevice::MegaDrive6;
    view.setInputDisplayEnabled(true);
    for (int i = 0; i < 4; ++i) {
        input.players[0].buttons = 1u << i;
        view.setInputDisplay(input);
        view.setLightgunEnabled(0, true);
        view.setLightgunAim(0, QPointF(0.1 * i, 0.5));
        view.setCrosshairVisible(0, i % 2);
        present();
    }
    view.setFastForwardStatus(true);
    view.setFastForwardFactor(4);
    present();
    view.setFastForwardStatus(false);
    view.setRewindStatus(true);
    view.setRewindProgress(200, 500);
    present();
    view.setRewindStatus(false);
    view.showOsd("Quick save");
    view.showStateSlots(1, 2);
    present();
    view.showAchievementNotice("Unlocked", "Test", "Description", "badge");
    view.setAchievementBadge("badge", frame);
    view.setAchievementPosition(4);
    present();
    view.clearAchievementNotices();
    view.setConnectionWaiting(true);
    present();
    view.setConnectionWaiting(false);
    view.setReadinessWaiting(true);
    present();
    view.setReadinessWaiting(false);
    view.setOsdEnabled(false);
    present();
    // Repaint only the native parent after a direct swap. A widget grab
    // forces paintGL and would hide a stale texture in the compositor.
    frame.fill(QColor(192, 74, 36));
    view.setFrame(frame, 4.0 / 3.0);
    expectSwap("direct test frame did not arrive");
    view.update();
    expectSwap("parent repaint did not composite the game");
    gl->makeCurrent();
    auto* functions = gl->context()->functions();
    functions->glBindFramebuffer(GL_FRAMEBUFFER, gl->defaultFramebufferObject());
    unsigned char pixel[4]{};
    const QSize size = gl->size() * gl->devicePixelRatioF();
    functions->glReadPixels(size.width()/2, size.height()/2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    gl->doneCurrent();
    require(pixel[0] > 170 && pixel[1] < 100 && pixel[2] < 60,
            "native parent repaint restored an old game frame");
    view.setOsdEnabled(true);
    present();
    view.setRunTimer(60, 1000000);
    waitMs(100);
    ++expected;
    require(swaps == expected, "OSD must update once when video stalls");
    view.setPausedStatus(true);
    expectSwap("pause must update without waiting for another frame");

    // Read back only after the swap-count checks. The loading scrim
    // separates this border from all other active indicators.
    view.setLoading(true, "Test");
    requireClosedBorder(gl->grabFramebuffer(), OsdPalette::accent(), 1);
}

void testGameBorders() {
    GameView view;
    view.resize(920, 620);
    QImage frame(320, 224, QImage::Format_RGB32);
    const QColor gameColor(37, 58, 81);
    frame.fill(gameColor);
    view.setFrame(frame, 4.0 / 3.0);
    QImage image = render(view);
    require(image.pixelColor(0, 310) == Qt::black &&
            image.pixelColor(919, 310) == Qt::black,
            "pillarbox fields around loaded game are not black");
    require(image.pixelColor(460, 310) == gameColor, "game frame was overwritten");
    view.resize(640, 720);
    image = render(view);
    require(image.pixelColor(320, 0) == Qt::black &&
            image.pixelColor(320, 719) == Qt::black,
            "letterbox fields around loaded game are not black");
}

void testScriptOverlay() {
    GameView view;
    view.resize(800, 480);
    QImage frame(640, 240, QImage::Format_RGB32);
    frame.fill(QColor(37, 58, 81));
    VideoFrameGeometry::setNativeSize(frame, QSize(320, 240));
    const QRectF active(0.125, 0.125, 0.75, 0.75);
    view.setFrame(frame, 4.0 / 3.0, {}, active);
    const QImage baseline = render(view);
    const QImage clean = view.captureGameImage();
    const QImage windowCapture = view.captureImage();

    QImage sample(2, 2, QImage::Format_ARGB32_Premultiplied);
    sample.fill(Qt::yellow);
    auto overlay = std::make_shared<ScriptOverlay>();
    overlay->commands = {
        {ScriptPrimitive::Rectangle, ScriptSpace::Game, QRectF(-15, -12, 42, 30),
         Qt::transparent, Qt::red},
        {ScriptPrimitive::Rectangle, ScriptSpace::Hud, QRectF(178, 76, 8, 8),
         Qt::transparent, Qt::green},
        {ScriptPrimitive::Image, ScriptSpace::Game, QRectF(10, 9, 2, 2),
         Qt::transparent, Qt::transparent, {}, sample},
        {ScriptPrimitive::Circle, ScriptSpace::Hud, QRectF(30, 50, 20, 20),
         Qt::transparent, QColor(0, 0, 255, 128)},
        {ScriptPrimitive::Line, ScriptSpace::Hud, QRectF(32, 100.5, -20, 0), Qt::cyan},
        {ScriptPrimitive::Text, ScriptSpace::Hud, QRectF(20, 120, 0, 0),
         Qt::white, Qt::transparent, QStringLiteral("Lua HUD")}
    };
    view.setFrame(frame, 4.0 / 3.0, {}, active, overlay);
    const QImage displayed = render(view);
    require(displayed.pixelColor(161, 65) == Qt::red &&
            displayed.pixelColor(159, 65) == baseline.pixelColor(159, 65) &&
            displayed.pixelColor(161, 59) == baseline.pixelColor(161, 59),
            "script game coordinates did not follow the clipped active raster");
    require(displayed.pixelColor(179, 78) == Qt::green &&
            displayed.pixelColor(181, 79) == Qt::yellow,
            "script images used filtered sample coordinates or broke command ordering");
    require(displayed.pixelColor(40, 60) == QColor(0, 0, 128),
            "transparent script HUD shape did not blend over the border");
    require(displayed.pixelColor(20, 100) == Qt::cyan,
            "script line lost a reversed endpoint");
    const QRect textArea(20, 120, 60, 14);
    require(displayed.copy(textArea) != baseline.copy(textArea),
            "script HUD text did not render from a top-left anchor");
    require(view.captureGameImage() == clean && view.captureImage() == windowCapture,
            "script overlay leaked into a screenshot");

    QImage highDpi(view.size() * 2, QImage::Format_RGB32);
    highDpi.setDevicePixelRatio(2);
    view.render(&highDpi);
    require(highDpi.pixelColor(362, 158) == Qt::yellow &&
            highDpi.pixelColor(80, 120) == QColor(0, 0, 128),
            "script overlay used device pixels as logical coordinates");

    view.setOsdEnabled(false);
    require(render(view) == displayed, "global OSD setting hid independent script output");
    view.setLightgunEnabled(0, true);
    view.setLightgunAim(0, QPointF(0.5, 0.5));
    require(render(view) != displayed, "global OSD setting also hid the lightgun crosshair");
    view.setLightgunEnabled(0, false);
    view.setOsdEnabled(true);
    require(render(view) == displayed, "script overlay was lost after unhiding OSD");

    view.resize(840, 530);
    view.setIntegerScaling(true);
    require(render(view).pixelColor(181, 90) == Qt::red &&
            render(view).pixelColor(40, 60) == QColor(0, 0, 128),
            "script game/HUD coordinate systems disagreed after integer scaling");
    view.setFrame(frame, 4.0 / 3.0, {}, active);
    require(render(view).pixelColor(181, 90) == frame.pixelColor(0, 0),
            "a new frame without script commands kept the old overlay");
}

void testAnalogPointerEvents() {
    GameView view;
    view.resize(640, 480);
    QImage frame(640, 480, QImage::Format_RGB32);
    frame.fill(Qt::black);
    VideoFrameGeometry::setNativeSize(frame, QSize(320, 240));
    view.setFrame(frame, 4.0 / 3.0);
    view.setAspectMode(GameView::AspectMode::Stretch);
    require(!render(view).isNull(), "analog pointer fixture did not render");
    view.setLightgunInputEnabled(true);

    struct Motion { unsigned player; double x, y; };
    QVector<Motion> motions;
    QVector<int> buttons;
    QVector<int> paddle;
    bool correctPlayer = true;
    int gunAims = 0;
    QObject::connect(&view, &GameView::analogMouseMotion, &view,
                     [&](unsigned player, double x, double y) { motions.append({player, x, y}); });
    QObject::connect(&view, &GameView::analogPaddleMoved, &view,
                     [&](unsigned player, int position) {
                         correctPlayer &= player == 0;
                         paddle.append(position);
                     });
    QObject::connect(&view, &GameView::gunButtonsChanged, &view,
                     [&](unsigned player, unsigned mask) {
                         correctPlayer &= player == 0;
                         buttons.append(int(mask));
                     });
    QObject::connect(&view, &GameView::gunAimChanged, &view,
                     [&](unsigned, double, double, bool) { ++gunAims; });
    const auto mouse = [&view](QEvent::Type type, QPointF position,
                               Qt::MouseButton button = Qt::NoButton,
                               Qt::MouseButtons held = Qt::NoButton) {
        QMouseEvent event(type, position, position, button, held, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };

    view.setMouseCaptureEnabled(false);
    view.setAnalogMousePlayer(0, ControllerType::Mouse);
    mouse(QEvent::MouseMove, QPointF(100, 100));
    require(motions.isEmpty(), "first MD Mouse move jumped instead of setting a baseline");
    mouse(QEvent::MouseMove, QPointF(104, 106));
    require(motions.size() == 1 && motions[0].player == 0 &&
            motions[0].x == 2.0 && motions[0].y == 3.0,
            "MD Mouse movement did not scale to native game pixels");
    mouse(QEvent::MouseButtonPress, QPointF(104, 106), Qt::LeftButton, Qt::LeftButton);
    require(buttons.size() == 1 && buttons[0] == int(Qt::LeftButton),
            "MD Mouse left button was not forwarded");
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&view, &leave);
    require(buttons.size() == 2 && buttons.last() == 0,
            "leaving the game did not release the MD Mouse button");
    mouse(QEvent::MouseMove, QPointF(200, 200));
    require(motions.size() == 1, "returning to the game reused a stale mouse baseline");
    mouse(QEvent::MouseMove, QPointF(202, 198));
    require(motions.size() == 2 && motions.last().x == 1.0 &&
            motions.last().y == -1.0, "MD Mouse motion after re-entry is incorrect");

    view.setAnalogMousePlayer(0, ControllerType::Paddle);
    mouse(QEvent::MouseMove, QPointF(0, 120));
    mouse(QEvent::MouseMove, QPointF(639, 120));
    require(paddle.size() == 2 && paddle[0] == -32768 &&
            paddle[1] >= 32600 && paddle[1] <= 32767,
            "Paddle did not follow the displayed rectangle to both horizontal extremes");
    require(correctPlayer, "analog pointer events used the wrong player");
    require(gunAims == 0, "analog pointer movement entered the lightgun aim path");
}


void testCapturedPointerEvents() {
    GameView view;
    view.resize(640, 480);
    QImage frame(640, 480, QImage::Format_RGB32);
    frame.fill(Qt::black);
    VideoFrameGeometry::setNativeSize(frame, QSize(320, 240));
    view.setFrame(frame, 4.0 / 3.0);
    view.setAspectMode(GameView::AspectMode::Stretch);
    view.setLightgunInputEnabled(true);
    view.show();
    QApplication::processEvents();

    struct Motion { unsigned player; double x, y; };
    struct Aim { unsigned player; double x, y; bool offscreen; };
    QVector<Motion> motions;
    QVector<Aim> aims;
    QVector<int> buttons;
    QVector<int> paddle;
    bool correctPlayer = true;
    QObject::connect(&view, &GameView::analogMouseMotion, &view,
                     [&](unsigned player, double x, double y) { motions.append({player, x, y}); });
    QObject::connect(&view, &GameView::gunAimChanged, &view,
                     [&](unsigned player, double x, double y, bool offscreen) {
                         aims.append({player, x, y, offscreen});
                     });
    QObject::connect(&view, &GameView::gunButtonsChanged, &view,
                     [&](unsigned player, unsigned mask) {
                         correctPlayer &= player == 0;
                         buttons.append(int(mask));
                     });
    QObject::connect(&view, &GameView::analogPaddleMoved, &view,
                     [&](unsigned player, int position) {
                         correctPlayer &= player == 0;
                         paddle.append(position);
                     });
    const auto click = [&view](QEvent::Type type, Qt::MouseButton button,
                               Qt::MouseButtons held) {
        const QPointF local(320, 240);
        QMouseEvent event(type, local, QPointF(view.mapToGlobal(local.toPoint())),
                          button, held, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };
    const auto moveBy = [&view](int dx, int dy) {
        const QPoint global = view.mapToGlobal(QPoint(320, 240)) + QPoint(dx, dy);
        QMouseEvent event(QEvent::MouseMove, QPointF(view.mapFromGlobal(global)),
                          QPointF(global), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view, &event);
    };
    const auto near = [](double a, double b) { return std::abs(a-b) < 0.0001; };

    view.setAnalogMousePlayer(0, ControllerType::Mouse);
    click(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
    require(view.mouseCaptured() && buttons.isEmpty(),
            "first click did not capture or reached the MD Mouse");
    click(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
    moveBy(12, -8);
    require(motions.size() == 1 && motions.last().player == 0 &&
            motions.last().x == 6.0 && motions.last().y == -4.0,
            "captured MD Mouse delta did not scale to native game pixels");
    click(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
    require(buttons.size() == 1 && buttons.last() == int(Qt::LeftButton),
            "second captured click did not reach the MD Mouse");
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(&view, &leave);
    require(view.mouseCaptured() && buttons.last() == int(Qt::LeftButton),
            "leaving the window released captured MD Mouse input");
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QApplication::sendEvent(&view, &escape);
    require(!view.mouseCaptured() && buttons.last() == 0,
            "Escape did not release capture and emulated buttons");
    click(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
    require(view.mouseCaptured() && buttons.last() == 0,
            "MD Mouse could not recapture after Escape");
    click(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
    click(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
    QFocusEvent focusOut(QEvent::FocusOut);
    QApplication::sendEvent(&view, &focusOut);
    require(!view.mouseCaptured() && buttons.last() == 0,
            "focus loss did not release capture and emulated buttons");

    view.setAnalogMousePlayer(0, ControllerType::Paddle);
    click(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
    require(view.mouseCaptured(), "Paddle did not capture mouse");
    click(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
    moveBy(-400, 0);
    require(!paddle.isEmpty() && paddle.last() == -32768,
            "captured Paddle did not reach left endpoint");
    moveBy(800, 0);
    require(paddle.last() == 32767,
            "captured Paddle did not reach right endpoint");
    require(view.releaseMouseCapture() && !view.mouseCaptured(),
            "explicit Paddle capture release failed");

    view.setAnalogMousePlayer(-1, ControllerType::Pad);
    view.setLightgunEnabled(0, true);
    view.setMouseGunPlayer(0);
    click(QEvent::MouseButtonPress, Qt::LeftButton, Qt::LeftButton);
    require(view.mouseCaptured(), "lightgun did not capture mouse");
    click(QEvent::MouseButtonRelease, Qt::LeftButton, Qt::NoButton);
    moveBy(100, 0);
    require(!aims.isEmpty() && aims.last().player == 0 && !aims.last().offscreen &&
            near(aims.last().x, 0.5 + 100.0/640.0) && near(aims.last().y, 0.5),
            "captured lightgun did not use virtual relative aim");
    moveBy(-500, 0);
    require(aims.last().offscreen && near(aims.last().x, 0.0),
            "captured lightgun lost its offscreen margin");
    require(view.releaseMouseCapture(), "lightgun capture release failed");
    require(correctPlayer, "captured pointer signals used the wrong player");
}

void testFourThree() {
    GameView view;
    view.resize(1920, 1080);
    view.setAspectMode(GameView::AspectMode::FourThree);
    for (const QSize size : {QSize(320,224), QSize(256,224), QSize(256,192), QSize(160,144)}) {
        QImage frame(size, QImage::Format_RGB32);
        frame.fill(Qt::white);
        view.setFrame(frame, 1.5);
        view.setIntegerScaling(false);
        require(view.gameRect() == QRectF(240,0,1440,1080), "4:3 did not fill 1080p");
        view.setIntegerScaling(true);
        const qreal dpr = view.devicePixelRatioF();
        const int h = int(1080 * dpr / size.height()) * size.height();
        const int w = qRound(h * 4.0 / 3.0);
        const QRectF target = view.gameRect();
        require(qRound(target.width() * dpr) == w && qRound(target.height() * dpr) == h &&
                qAbs(target.center().x() - 960) * dpr <= 0.51 &&
                qAbs(target.center().y() - 540) * dpr <= 0.51,
                "4:3 integer viewport did not use physical scanlines");
    }
    view.setIntegerScaling(false);
    view.setPicoPanelWidth(720);
    require(view.gameRect() == QRectF(0,90,1200,900), "4:3 overlaps the Pico panel");
    view.setPicoPanelWidth(0);
    view.setIntegerScaling(true);
    view.setMinimumSize(0,0);
    view.resize(96,96);
    require(view.gameRect() == QRectF(0,12,96,72), "small 4:3 viewport did not fit");
}

void testCleanScreenshot() {
    GameView view;
    view.resize(920, 620);
    require(view.captureGameImage().isNull(), "screenshot captured the empty-game placeholder");
    const QColor colour(37, 58, 81);
    QImage frame(320, 224, QImage::Format_RGB32);
    frame.fill(colour);
    view.setFrame(frame, 4.0 / 3.0);
    for (const auto mode : {GameView::AspectMode::Console, GameView::AspectMode::SquarePixels,
                            GameView::AspectMode::FourThree, GameView::AspectMode::Stretch}) {
        view.setAspectMode(mode);
        const QImage clean = view.captureGameImage();
        require(!clean.isNull() && colorBounds(clean, colour) == clean.rect(),
                "clean screenshot contains display borders or missing game pixels");
        require(clean == frame, "screenshot differs from the original console raster");
        view.setPausedStatus(true);
        view.setMutedStatus(true);
        view.setFastForwardStatus(true);
        view.setRewindStatus(true);
        view.showStateSlots(3, 1U << 3);
        const QImage overlays = view.captureImage();
        require(view.captureGameImage() == clean, "screenshot contains status or slot OSD");
        require(view.captureImage() == overlays, "screenshot changed the visible OSD state");
        view.showOsd(QStringLiteral("Screenshot saved"));
        const QImage notice = view.captureImage();
        require(view.captureGameImage() == clean, "screenshot contains a transient notice");
        require(view.captureImage() == notice, "screenshot discarded a transient notice");
        view.setPausedStatus(false);
        view.setMutedStatus(false);
        view.setFastForwardStatus(false);
        view.setRewindStatus(false);
        view.setOsdEnabled(false);
        view.setOsdEnabled(true);
    }
    QImage filtered = frame.scaled(640, 224);
    VideoFrameGeometry::setNativeSize(filtered, frame.size());
    view.setFrame(filtered, 4.0 / 3.0);
    require(view.captureGameImage().size() == frame.size(), "core filter changed screenshot dimensions");
    QTemporaryDir directory;
    require(directory.isValid(), "screenshot codec scratch unavailable");
    const QImage clean = view.captureGameImage();
    for (const QByteArray format : {QByteArray("png"), QByteArray("jpeg")}) {
        require(QImageWriter::supportedImageFormats().contains(format), "screenshot encoder unavailable");
        require(QImageReader::supportedImageFormats().contains(format), "screenshot decoder unavailable");
        const QString path = directory.filePath(QString::fromLatin1(format) + QStringLiteral("-capture.") +
                                                 (format == "jpeg" ? QStringLiteral("jpg") : QStringLiteral("png")));
        QFile file(path);
        require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly), "cannot create screenshot fixture");
        QImageWriter writer(&file, format);
        if (format == "jpeg") writer.setQuality(95);
        require(writer.write(clean) && file.flush(), "screenshot encoding failed");
        file.close();
        QImageReader reader(path);
        const QImage decoded = reader.read();
        require(!decoded.isNull() && decoded.size() == clean.size(), "screenshot decoding or dimensions failed");
        const QColor pixel = decoded.pixelColor(decoded.width()/2, decoded.height()/2);
        require(qAbs(pixel.red()-colour.red()) <= 2 && qAbs(pixel.green()-colour.green()) <= 2 &&
                    qAbs(pixel.blue()-colour.blue()) <= 2, "screenshot codec changed game colours");
        require(!file.open(QIODevice::WriteOnly | QIODevice::NewOnly), "screenshot collision overwrote existing file");
    }
}

void testFilteredSquarePixels() {
    const std::array<std::pair<QSize,QSize>,6> sizes{{
        {{256,224},{602,224}}, {{320,224},{640,224}},
        {{248,192},{582,192}}, {{240,192},{562,192}},
        {{320,448},{640,448}}, {{160,144},{378,144}}
    }};
    const QColor colour(37,58,81);
    for (const auto& [native,samples] : sizes) {
        GameView view; view.resize(1100,900); view.setOsdEnabled(false);
        QImage raw(native,QImage::Format_RGB32); raw.fill(colour);
        QImage filtered(samples,QImage::Format_RGB32); filtered.fill(colour);
        VideoFrameGeometry::setNativeSize(filtered,native);
        for (bool integer : {false,true}) {
            view.setIntegerScaling(integer);
            for (const auto mode : {GameView::AspectMode::SquarePixels,GameView::AspectMode::Console,
                                    GameView::AspectMode::FourThree, GameView::AspectMode::Stretch}) {
                view.setAspectMode(mode);
                view.setFrame(raw,4.0/3.0); const QRect expected = colorBounds(render(view),colour);
                view.setFrame(filtered,4.0/3.0); const QRect actual = colorBounds(render(view),colour);
                require(actual == expected, "filtered sample width changed native display rectangle");
            }
        }
        filtered.setText(VideoFrameGeometry::nativeWidthKey,QStringLiteral("999999999999999999999"));
        require(VideoFrameGeometry::nativeSize(filtered) == samples,"invalid geometry metadata was not bounded");
    }
    GameView maximum,regular; prepare(maximum); prepare(regular);
    maximum.setFastForwardFactor(0); regular.setFastForwardFactor(1);
    maximum.setFastForwardStatus(true); regular.setFastForwardStatus(true);
    require(render(maximum) != render(regular),"maximum speed still displayed a numeric factor");
}

void testUpperLeftBounds() {
    // Include heights above 1080 without depending on platform glyph metrics.
    for (const QSize& size : std::array<QSize, 4>{{{400, 280}, {920, 620},
                                                 {1920, 1080}, {2560, 1440}}}) {
        GameView view;
        prepare(view, size);
        const QImage baseline = render(view);
        view.setPausedStatus(true);
        view.setFastForwardStatus(true);
        view.showOsd(QStringLiteral("Saved: slot 3"));
        const QImage actual = render(view);
        const QRect bounds = changedBounds(baseline, actual);
        require(!bounds.isEmpty(), "active OSD did not render");
        require(bounds.left() > 0 && bounds.left() == bounds.top() &&
                    bounds.left() < size.height() / 20,
                "OSD does not begin at the upper-left margin");
        require(bounds.right() < size.width() / 2 && bounds.bottom() < size.height() / 2,
                "short status/action OSD escaped the upper-left area");
        require(actual.copy(0, size.height() / 2, size.width(), size.height() / 2) ==
                    baseline.copy(0, size.height() / 2, size.width(), size.height() / 2),
                "OSD changed the bottom of the game image");
        require(actual.copy(size.width() / 2, 0, size.width() / 2, size.height()) ==
                    baseline.copy(size.width() / 2, 0, size.width() / 2, size.height()),
                "OSD changed the right of the game image");
    }
}

void testOnlyLatestAction() {
    GameView actual, expected;
    prepare(actual);
    prepare(expected);
    actual.showOsd(QStringLiteral("Earlier action"), 2600, QStringLiteral("first"));
    actual.showOsd(QStringLiteral("Saved: slot 2"), 2600, QStringLiteral("second"));
    expected.showOsd(QStringLiteral("Saved: slot 2"), 2600, QStringLiteral("second"));
    require(render(actual) == render(expected), "previous action remains visible");
    actual.showStateSlots(3, 1U << 2);
    expected.showStateSlots(3, 1U << 2);
    require(render(actual) == render(expected), "slot selection did not replace prior notice");
    GameView slotOnly;
    prepare(slotOnly);
    slotOnly.showStateSlots(3, 1U << 2);
    require(render(actual) == render(slotOnly), "slot selection left a prior action visible");
    actual.showOsd(QStringLiteral("Saved: slot 3"));
    GameView noticeOnly;
    prepare(noticeOnly);
    noticeOnly.showOsd(QStringLiteral("Saved: slot 3"));
    require(render(actual) == render(noticeOnly), "notice did not replace the slot row");
}

void testStatusRelease() {
    GameView view;
    prepare(view);
    const QImage baseline = render(view);
    view.setPausedStatus(true);
    const QImage paused = render(view);
    require(paused != baseline, "pause status did not render");
    view.setPausedStatus(false);
    require(render(view) == baseline, "pause release left an OSD message");
    view.setFastForwardStatus(true);
    require(render(view) != baseline, "fast-forward status did not render");
    view.setFastForwardStatus(false);
    require(render(view) == baseline, "fast-forward release left an OSD message");
    view.setPausedStatus(true);
    view.setFastForwardStatus(true);
    view.setFastForwardStatus(false);
    require(render(view) == paused, "fast-forward release disturbed active pause status");
    view.setPausedStatus(false);
    require(render(view) == baseline, "combined status release left an OSD message");
}

void testRewindAndSpeedStatus() {
    GameView view, expected;
    prepare(view);
    prepare(expected);
    const QImage baseline = render(view);
    view.setFastForwardFactor(8);
    require(render(view) == baseline, "inactive speed change displayed an OSD");
    view.setFastForwardStatus(true);
    const QImage speed8 = render(view);
    require(speed8 != baseline, "configured fast-forward status did not render");
    expected.setFastForwardStatus(true);
    require(speed8 != render(expected), "configured speed still displays the default factor");
    expected.setFastForwardFactor(8);
    require(speed8 == render(expected), "active speed factor change did not repaint");
    view.setFastForwardStatus(false);
    require(render(view) == baseline, "configured fast-forward release left an OSD");
    view.setRewindStatus(true);
    const QImage rewind = render(view);
    require(rewind != baseline, "rewind status did not render");
    view.showStateSlots(9, 1U << 9);
    require(render(view).copy(0, 0, view.width(), changedBounds(baseline, rewind).bottom() + 1)
                == rewind.copy(0, 0, view.width(), changedBounds(baseline, rewind).bottom() + 1),
            "slot row displaced the persistent rewind status");
    view.showOsd(QStringLiteral("Latest action"));
    expected.setFastForwardStatus(false);
    expected.showOsd(QStringLiteral("Latest action"));
    view.setRewindStatus(false);
    require(render(view) == render(expected), "rewind release left text or removed the action");
    view.setOsdEnabled(false);
    view.setOsdEnabled(true);
    view.setRewindStatus(true);
    view.setRewindStatus(false);
    require(render(view) == baseline, "rewind release displayed a transient notice");
}

void testStateSlots() {
    // Include a narrow, tall window: slot font must fit independently of game height.
    for (const QSize& size : std::array<QSize, 4>{{{400, 280}, {400, 1080},
                                                 {920, 620}, {1920, 1080}}}) {
        GameView view;
        prepare(view, size);
        const QImage baseline = render(view);
        view.showStateSlots(0, 0);
        const QImage empty = render(view);
        const QRect panel = changedBounds(baseline, empty);
        require(panel.left() > 0 && panel.top() == panel.left() &&
                    panel.left() < size.height() / 20,
                "slot OSD did not begin at upper-left margin");
        require(panel.right() < size.width() - panel.left() && panel.bottom() < size.height() / 2,
                "slot OSD did not fit the compact upper-left area");
        require(empty.copy(0, size.height() / 2, size.width(), size.height() / 2) ==
                    baseline.copy(0, size.height() / 2, size.width(), size.height() / 2),
                "slot OSD changed the bottom of the game image");

        QRect previousSelection;
        QRect previousOccupied;
        for (int slot = 0; slot < 10; ++slot) {
            view.showStateSlots(slot, 0);
            const QImage selected = render(view);
            const QRect highlight = colorBounds(selected, QColor(126, 224, 233));
            require(highlight.width() >= 6 && highlight.height() >= 6,
                    "selected slot has no visible cell outline");
            require(panel.contains(highlight), "selected cell escaped the slot panel");
            if (slot) {
                require(highlight.left() > previousSelection.right() &&
                            highlight.top() == previousSelection.top() &&
                            qAbs(highlight.width() - previousSelection.width()) <= 1 &&
                            qAbs(highlight.height() - previousSelection.height()) <= 1,
                        "slot selection did not advance through ten distinct cells");
            }
            previousSelection = highlight;

            // Select another slot so changing this bit cannot change the selected label.
            view.showStateSlots((slot + 1) % 10, 0);
            const QImage unoccupied = render(view);
            view.showStateSlots((slot + 1) % 10, 1U << slot);
            const QImage occupied = render(view);
            const QRect changed = changedBounds(unoccupied, occupied);
            require(changed.width() >= 5 && changed.height() >= 5 &&
                        highlight.adjusted(-1, -1, 1, 1).contains(changed),
                    "occupied and empty slots do not have distinct cell fills");
            require(!colorBounds(occupied, QColor(72, 84, 96)).isEmpty(),
                    "occupied slot fill was not rendered");
            if (slot)
                require(changed.left() > previousOccupied.right(),
                        "occupied bitmask did not address separate numbered cells");
            previousOccupied = changed;
        }
        view.showStateSlots(0, 1);
        const QImage selectedOccupied = render(view);
        const QRect highlight = colorBounds(selectedOccupied, QColor(126, 224, 233));
        require(selectedOccupied.copy(0, 0, size.width(), highlight.top()) !=
                    empty.copy(0, 0, size.width(), highlight.top()),
                "selected occupied/empty label did not change");
        view.showStateSlots(9, 0x3ffU);
        const QImage allOccupied = render(view);
        view.showStateSlots(9, 0xffffffffU);
        require(render(view) == allOccupied, "bits outside ten slots changed the row");
    }
}

void testMuteStatus() {
    GameView view;
    prepare(view);
    const QImage baseline = render(view);
    view.setMutedStatus(true);
    const QImage muted = render(view);
    require(muted != baseline, "mute status did not render");
    const QRect bounds = changedBounds(baseline, muted);
    require(bounds.left() < 30 && bounds.top() < 30 && bounds.bottom() < 100,
            "mute status is not at the upper left");
    view.setOsdEnabled(false);
    require(render(view) == baseline, "disabled OSD still shows mute");
    view.setOsdEnabled(true);
    require(render(view) == muted, "active mute was not restored");
    view.setMutedStatus(false);
    require(render(view) == baseline, "unmuting left a notification");
}

void testGlobalToggle() {
    GameView view;
    prepare(view);
    const QImage baseline = render(view);
    view.setPausedStatus(true);
    view.setFastForwardStatus(true);
    view.setRewindStatus(true);
    const QImage activeStatuses = render(view);
    view.showOsd(QStringLiteral("Saved before disable"));
    require(render(view) != activeStatuses, "transient action did not render");
    view.setOsdEnabled(false);
    require(render(view) == baseline, "disabling OSD did not immediately hide all overlays");
    view.showOsd(QStringLiteral("Action while disabled"));
    view.showStateSlots(8, 0x3ffU);
    view.setOsdEnabled(true);
    require(render(view) == activeStatuses,
            "re-enabling did not restore active statuses alone");
    view.setOsdEnabled(false);
    view.setPausedStatus(false);
    view.setFastForwardStatus(false);
    view.setRewindStatus(false);
    view.showOsd(QStringLiteral("Another disabled action"));
    view.setOsdEnabled(true);
    require(render(view) == baseline,
            "disabled status changes or actions left a stale overlay");
    view.showStateSlots(4, 1U << 4);
    require(render(view) != baseline, "slot selection did not render before disable");
    view.setOsdEnabled(false);
    view.setOsdEnabled(true);
    require(render(view) == baseline, "re-enabling restored a stale slot row");
    view.setOsdEnabled(false);
    view.setPausedStatus(true);
    require(render(view) == baseline, "status activated while disabled became visible");
    view.setOsdEnabled(true);
    require(render(view) != baseline, "status activated while disabled was not restored");
    view.setPausedStatus(false);
    view.setLightgunEnabled(0, true, 1);
    view.setLightgunEnabled(1, true, 2);
    view.setLightgunAim(0, QPointF(0.3, 0.5));
    view.setLightgunAim(1, QPointF(0.7, 0.5));
    const QImage crosshairs = render(view);
    view.setOsdEnabled(false);
    require(render(view) == crosshairs && crosshairs != baseline,
            "global OSD switch changed independent crosshairs");
    view.setCrosshairVisible(0, false);
    require(render(view) != baseline && render(view) != crosshairs,
            "first crosshair switch affected both players");
    view.setCrosshairVisible(1, false);
    require(render(view) == baseline, "second crosshair switch left a visible reticle");
}

void testNoticeExpiry() {
    GameView view;
    prepare(view);
    view.setPausedStatus(true);
    const QImage paused = render(view);
    view.showOsd(QStringLiteral("Temporary action"), 500);
    require(render(view) != paused, "timed notice did not render");
    QEventLoop loop;
    QTimer::singleShot(800, &loop, &QEventLoop::quit);
    loop.exec();
    require(render(view) == paused, "expired notice remained or removed active status");
    view.setPausedStatus(false);
    GameView clean;
    prepare(clean);
    require(render(view) == render(clean), "notice expiry left pixels after status release");
}
void testStateSlotExpiry() {
    GameView view;
    prepare(view);
    view.setRewindStatus(true);
    const QImage rewind = render(view);
    view.showOsd(QStringLiteral("Earlier short notice"), 500);
    waitMs(350);
    view.showStateSlots(2, 1U << 2);
    const QImage slotRow = render(view);
    require(slotRow != rewind, "timed slot row did not render");
    waitMs(1500);
    require(render(view) == slotRow, "slot row expired before its two-second duration");
    waitMs(750);
    require(render(view) == rewind, "slot row remained after expiry or removed rewind");
    view.setRewindStatus(false);
    GameView clean;
    prepare(clean);
    require(render(view) == render(clean), "slot/status expiry left pixels behind");
}

// Validate that the OSD counter uses the stored frame rate and keeps warning lines.
void testRecordingOsd() {
    GameView view;
    prepare(view);
    const QImage clean = render(view);
    view.setMovieStatus(1, 2996, 0, 59.922743);
    const QImage ntscTime = render(view);
    require(ntscTime != clean, "recording time counter did not render");
    view.setMovieStatus(1, 2996, 0, 49.701459);
    const QImage palTime = render(view);
    require(palTime != ntscTime, "recording time ignored the stored frame rate");
    view.setMovieCounterAsTime(false);
    require(render(view) != palTime, "frame-count preference did not change the counter");

    view.setMovieStatus(0, 0, 0, 60.0);
    view.showOsd(QStringLiteral("Запись: 0.10.0 / ядро 123456789abc\n"
                                "Сейчас: 0.10.1 / ядро 123456789abc\n"
                                "Возможна рассинхронизация"),
                 10000, QStringLiteral("recordingCompatibility"));
    const QRect notice = changedBounds(clean, render(view));
    require(notice.height() > 60, "compatibility warning lost its explicit lines");
}
void testVideoRecordingOsd() {
    GameView view;
    prepare(view);
    const QImage baseline = render(view);
    const QImage clean = view.captureGameImage();
    view.setVideoRecordingStatus(true);
    const QImage recording = render(view);
    require(recording != baseline, "live MOV recording indicator did not render");
    require(!colorBounds(recording, QColor(232, 56, 62)).isEmpty(),
            "live MOV recording indicator has no red dot");
    require(view.captureGameImage() == clean,
            "live MOV recording indicator leaked into clean screenshot");
    view.setOsdEnabled(false);
    require(render(view) == baseline, "disabled OSD still shows live MOV recording");
    view.setOsdEnabled(true);
    require(render(view) == recording, "live MOV recording was not restored with OSD");
    view.showOsd(QStringLiteral("Temporary action"), 500);
    waitMs(800);
    const QImage afterNotice=render(view);
    // The dot intentionally blinks every 650 ms. Everything outside its small
    // bounds (caption, border and cleared temporary notice) must stay identical.
    const QRect blink=colorBounds(recording,QColor(232,56,62)).adjusted(-1,-1,1,1);
    require(!colorBounds(afterNotice,QColor(232,56,62)).isEmpty() ||
            !colorBounds(afterNotice,QColor(149,43,48)).isEmpty(),"MOV recording dot disappeared");
    for(int y=0;y<recording.height();++y)for(int x=0;x<recording.width();++x)
        if(!blink.contains(x,y))require(afterNotice.pixel(x,y)==recording.pixel(x,y),
                                      "live MOV recording expired with a timed notice");
    view.setMovieStatus(1, 60, 0, 60.0);
    const QImage inputAndVideo = render(view);
    view.setVideoRecordingStatus(false);
    require(render(view) != inputAndVideo, "MOV indicator remained after stopping");
    require(render(view) != baseline, "stopping MOV removed the input recording counter");
    view.setMovieStatus(0, 0, 0, 60.0);
    require(render(view) == baseline, "recording indicators remained after stopping both modes");
    view.setVideoRecordingStatus(true);
    view.clearGame();
    prepare(view);
    require(render(view) == baseline, "clearing the game left a MOV indicator");
}

struct ExpiryTiming {
    qint64 maxRenderBeforeNs = 0;
    qint64 maxRenderNearNs = 0;
    qint64 maxTimerGapNs = 0;
    int frames = 0;
};

ExpiryTiming sampleExpiry(GameView& view, int durationMs, int nearStartMs) {
    ExpiryTiming result;
    QElapsedTimer clock;
    clock.start();
    qint64 previousTick = 0;
    QTimer timer;
    timer.setInterval(16);
    QObject::connect(&timer, &QTimer::timeout, &view, [&] {
        const qint64 tick = clock.nsecsElapsed();
        if (previousTick) result.maxTimerGapNs = qMax(result.maxTimerGapNs, tick - previousTick);
        previousTick = tick;
        QElapsedTimer renderClock;
        renderClock.start();
        const QImage image = render(view);
        require(!image.isNull(), "sampled OSD render is empty");
        const qint64 elapsed = renderClock.nsecsElapsed();
        if (tick / 1000000 >= nearStartMs)
            result.maxRenderNearNs = qMax(result.maxRenderNearNs, elapsed);
        else
            result.maxRenderBeforeNs = qMax(result.maxRenderBeforeNs, elapsed);
        ++result.frames;
    });
    timer.start();
    waitMs(durationMs);
    timer.stop();
    return result;
}

void testAchievementPopup(bool positionsOnly = false) {
    GameView view;
    prepare(view);
    const QImage clean = render(view);
    int starts = 0, sounds = 0, requests = 0;
    QObject::connect(&view, &GameView::achievementPopupStarted, &view, [&](bool sound) {
        ++starts;
        if (sound) ++sounds;
    });
    QObject::connect(&view, &GameView::achievementBadgeRequested, &view,
                     [&](const QString& url) {
        if (url == QStringLiteral("badge://first")) ++requests;
    });
    view.showAchievementNotice(QStringLiteral("ДОСТИЖЕНИЕ ПОЛУЧЕНО"),
                               QStringLiteral("Первый уровень"),
                               QStringLiteral("Пройти первый этап игры"), QStringLiteral("badge://first"));
    require(starts == 1 && sounds == 0 && requests == 1,
            "first achievement was not started or badge was not requested");
    const QImage first = render(view);
    const QRect card = changedBounds(clean, first);
    require(card.left() > 0 && card.top() == card.left() &&
                card.width() >= 300 && card.height() >= 70 &&
                card.right() < view.width() * 2 / 3,
            "achievement card is not a readable upper-left rectangle");
    const int margin = card.left();
    for (int position = 0; position < 6; ++position) {
        view.setAchievementPosition(position);
        const QRect placed = changedBounds(clean, render(view));
        const int expectedX = position % 3 == 0 ? margin
            : position % 3 == 1 ? (view.width() - card.width()) / 2
                                : view.width() - margin - card.width();
        const int expectedY = position < 3 ? margin
            : view.height() - margin - card.height();
        // Logical coordinates can land between raster pixels at fractional scale.
        require(qAbs(placed.x() - expectedX) <= 2 && qAbs(placed.y() - expectedY) <= 2 &&
                    qAbs(placed.width() - card.width()) <= 1 &&
                    qAbs(placed.height() - card.height()) <= 1,
                "achievement card missed its selected edge or corner");
    }
    view.setAchievementPosition(-1);
    require(render(view) == first, "invalid achievement position did not return to top-left");
    view.setPausedStatus(true);
    const QImage paused = render(view);
    const QRect pauseDifference = changedBounds(first, paused);
    require(!pauseDifference.isEmpty() && card.contains(pauseDifference),
            "ordinary OSD was displaced outside the achievement card");
    const QColor foreground = paused.pixelColor(margin + 5, margin + 5);
    const QColor expectedForeground = first.pixelColor(margin + 5, margin + 5);
    require(qAbs(foreground.red() - expectedForeground.red()) < 8 &&
                qAbs(foreground.green() - expectedForeground.green()) < 8 &&
                qAbs(foreground.blue() - expectedForeground.blue()) < 8,
            "ordinary OSD was painted over the achievement card");
    view.setPausedStatus(false);
    if (positionsOnly) return;
    const QImage screenshot = view.captureGameImage();
    require(!screenshot.isNull() &&
                colorBounds(screenshot, QColor(37, 58, 81)) == screenshot.rect(),
            "clean screenshot contains the achievement card");

    // A delayed badge must not move the original four-second deadline.
    waitMs(650);
    QImage badge(32, 32, QImage::Format_RGB32);
    badge.fill(QColor(245, 60, 43));
    view.setAchievementBadge(QStringLiteral("badge://first"), badge);
    require(render(view) != first, "async achievement badge did not update the card");
    view.showAchievementNotice(QStringLiteral("ДОСТИЖЕНИЕ ПОЛУЧЕНО"),
                               QStringLiteral("Второй уровень"),
                               QStringLiteral("Очередь показывает карточки по порядку"), {}, true);
    require(starts == 1 && sounds == 0, "queued popup started before the visible one expired");
    const ExpiryTiming popup = sampleExpiry(view, 3700, 3200);
    require(starts == 2 && sounds == 1 && render(view) != first,
            "queued achievement did not begin after the four-second lifetime");
    view.clearAchievementNotices();
    require(render(view) == clean, "clearing achievement cards left overlay pixels");
    view.setOsdEnabled(false);
    view.showAchievementNotice(QStringLiteral("Скрыто"), QStringLiteral("Скрыто"), {}, {}, true);
    require(starts == 2 && render(view) == clean, "disabled OSD started an achievement or sound");
    view.setOsdEnabled(true);
    view.showAchievementNotice(QStringLiteral("Сброс"), QStringLiteral("Сброс"), {}, {});
    view.setLoading(true, QStringLiteral("fixture"));
    const QImage loading = render(view);
    require(loading != clean, "loading feedback did not render");
    view.setOsdEnabled(false);
    require(render(view) == clean, "loading feedback ignored the global OSD switch");
    view.setOsdEnabled(true);
    require(render(view) == loading, "active loading feedback was not restored with OSD");
    view.setLoading(false);
    require(render(view) == clean, "loading a new game retained an achievement card");

    GameView old;
    prepare(old);
    const QImage oldClean = render(old);
    old.showOsd(QStringLiteral("Existing timed notice"), 500);
    const ExpiryTiming notice = sampleExpiry(old, 800, 450);
    require(render(old) == oldClean, "existing notice remained after expiry");
    std::printf("expiry raster 60Hz: achievement %d frames, max render before/near %.3f/%.3f ms, max tick gap %.3f ms; old notice %d frames, max render before/near %.3f/%.3f ms, max tick gap %.3f ms\n",
                popup.frames, popup.maxRenderBeforeNs / 1e6, popup.maxRenderNearNs / 1e6,
                popup.maxTimerGapNs / 1e6, notice.frames,
                notice.maxRenderBeforeNs / 1e6, notice.maxRenderNearNs / 1e6,
                notice.maxTimerGapNs / 1e6);
}

void testInputDisplayOverlay() {
    GameView view;
    prepare(view);
    const QImage baseline = render(view);
    const QImage clean = view.captureGameImage();
    InputDisplayState state;
    state.players[0].device = InputDisplayDevice::MegaDrive6;
    state.players[0].buttons = quint16((1u << 4) | (1u << 10));
    state.players[1].device = InputDisplayDevice::LightPhaser;
    state.players[1].buttons = quint16(1u << 1);
    view.setInputDisplay(state);
    require(render(view) == baseline, "disabled input display changed the frame");
    view.setInputDisplayEnabled(true);
    const QImage shown = render(view);
    const QRect bounds = changedBounds(baseline, shown);
    require(!bounds.isEmpty() && bounds.left() < view.width() / 4 &&
                bounds.top() > view.height() / 2 && bounds.right() < view.width() / 2 &&
                bounds.width() >= 100 && bounds.width() <= view.width() / 2 &&
                bounds.height() >= 20 && bounds.height() <= view.height() / 6,
            "connected controller row is not compact at bottom-left");
    require(render(view) == shown, "cached input display changed without input");
    view.setOsdEnabled(false);
    require(render(view) == baseline, "input display ignored the global OSD switch");
    view.setOsdEnabled(true);
    require(render(view) == shown, "global OSD toggle lost the selected input display");
    require(view.captureGameImage() == clean, "input display leaked into clean capture");
    state.players[1].x = 1234; // Aim movement does not redraw the control schematic.
    view.setInputDisplay(state);
    require(render(view) == shown, "aim motion changed the button schematic");
    state.players[1].buttons = quint16(1u << 2);
    view.setInputDisplay(state);
    require(render(view) != shown, "gun reload did not change the displayed controls");
    state.players[1].device = InputDisplayDevice::Mouse;
    state.players[1].buttons = 0;
    state.players[1].x = state.players[1].y = 0;
    view.setInputDisplay(state);
    const QImage stillMouse = render(view);
    state.players[1].x = 1;
    state.players[1].y = -1;
    view.setInputDisplay(state);
    require(render(view) != stillMouse, "mouse direction arrow did not respond to motion");
    state.players[1].device=InputDisplayDevice::SportsPad;
    state.players[1].x=state.players[1].y=0;
    view.setInputDisplay(state);const auto stillSports=render(view);
    state.players[1].x=1;state.players[1].buttons=1u;
    view.setInputDisplay(state);const auto activeSports=render(view);
    require(activeSports!=stillSports,"Sports Pad direction/button indicator did not respond");
    require(render(view)==activeSports,"Sports Pad indicator changed without input");

    auto& trainer = state.players[0];
    trainer.device = InputDisplayDevice::HeartBeat;
    trainer.buttons = 0;
    trainer.x = 60;
    view.setInputDisplay(state);
    const auto idleTrainer = render(view);
    trainer.x = 128;
    view.setInputDisplay(state);
    const auto fasterPulse = render(view);
    require(idleTrainer != fasterPulse, "HeartBeat pulse was cached across readings");
    trainer.y = 107;
    view.setInputDisplay(state);
    const auto pedalling = render(view);
    require(fasterPulse != pedalling, "HeartBeat cadence did not change");
    trainer.buttons = (1u << 7) | (1u << 9) | (1u << 8) | (1u << 1);
    view.setInputDisplay(state);
    const auto activeTrainer = render(view);
    require(activeTrainer != pedalling && activeTrainer == render(view), "HeartBeat controls or cache");
    require(view.captureGameImage() == clean, "HeartBeat overlay leaked into clean capture");

    view.setInputDisplayEnabled(false);
    require(render(view) == baseline, "disabled input display left overlay pixels");
}

void testOsdBorders() {
    for (const int height : {360, 363, 480, 620, 720, 900, 1080}) {
        GameView view;
        prepare(view, QSize(820, height));
        const int px = qMax(1, qRound(height / 720.0));
        view.setPausedStatus(true);
        view.showOsd(QStringLiteral("Quick save"));
        const QImage panels = render(view);
        requireClosedBorder(panels, OsdPalette::accent(), px);
        requireClosedBorder(panels, OsdPalette::border(), px);

        view.setPausedStatus(false);
        view.setVideoRecordingStatus(true);
        requireClosedBorder(render(view), OsdPalette::accent(), px);
        view.setVideoRecordingStatus(false);
        view.setOsdEnabled(false);
        view.setOsdEnabled(true);
        view.showStateSlots(3, 5);
        const QImage slotsPanel = render(view);
        requireClosedBorder(slotsPanel, OsdPalette::border(), px);
        requireClosedBorder(slotsPanel, OsdPalette::accent(), px);

        view.setOsdEnabled(false);
        view.setOsdEnabled(true);
        view.showAchievementNotice("Unlocked", "Test", {}, {});
        requireClosedBorder(render(view), OsdPalette::accent(), qMax(2, qRound(height / 360.0)));
        view.clearAchievementNotices();
        view.setLoading(true, "Test");
        requireClosedBorder(render(view), OsdPalette::accent(), px);
    }
}

void testOverlayScaling() {
    const auto verify = [](auto show) {
        QWidget window;
        window.resize(1280, 720);
        GameView view(&window);
        prepare(view, window.size());
        show(view);
        const auto bounds = [&view] {
            GameView clean;
            prepare(clean, view.size());
            return changedBounds(render(clean), render(view));
        };
        const QRect reference = bounds();
        require(!reference.isEmpty(), "scaled overlay did not render");
        // Opening the menu changes only the viewport, keeping the window height.
        view.resize(window.width(), window.height() - 28);
        require(bounds().size() == reference.size(),
                "menu-height viewport change resized an overlay");
        window.resize(2560, 1440);
        view.resize(window.size());
        const QRect enlarged = bounds();
        require(qAbs(enlarged.width() - 2 * reference.width()) <= 3 &&
                    qAbs(enlarged.height() - 2 * reference.height()) <= 3,
                "overlay size did not double between 720p and 1440p");
    };
    verify([](GameView& view) { view.setPausedStatus(true); });
    verify([](GameView& view) {
        InputDisplayState input;
        input.players[0].device = InputDisplayDevice::MegaDrive6;
        input.players[1].device = InputDisplayDevice::LightPhaser;
        view.setInputDisplay(input);
        view.setInputDisplayEnabled(true);
    });
    verify([](GameView& view) {
        view.showAchievementNotice(QStringLiteral("Achievement unlocked"),
                                   QStringLiteral("First stage"), {}, {});
    });
}

} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        if (app.arguments().contains(QStringLiteral("--overlay-pacing"))) {
            testOverlayPacing(0);
            testOverlayPacing(24); // Desktop window with a menu bar above the video.
            std::puts("OSD pacing, stalled video and pause passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--pointer-only"))) {
            testAnalogPointerEvents();
            testCapturedPointerEvents();
            std::puts("MD Mouse, Paddle and lightgun free/captured pointer events passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--readiness-only"))) {
            testReadinessWaiting();
            std::puts("player readiness waiting OSD, release, connection priority and disabled OSD passed");return 0;
        }
        if (app.arguments().contains(QStringLiteral("--fps-only"))) {
            testEmulationFpsOverlay();
            std::puts("FPS global visibility, retained selection and clean capture passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--input-display-only"))) {
            testInputDisplayOverlay();
            std::puts("input display row, caching and clean capture passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--achievement-positions-only"))) {
            testAchievementPopup(true);
            std::puts("achievement positions passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--achievement-preview"))) {
            GameView view;
            prepare(view, QSize(960, 720));
            view.showAchievementNotice(QStringLiteral("ДОСТИЖЕНИЕ ПОЛУЧЕНО"),
                                       QStringLiteral("Мастер первого уровня"),
                                       QStringLiteral("Пройдите первый этап без потери жизни"), {});
            require(QDir().mkpath(QStringLiteral("build/verification")),
                    "cannot create achievement preview directory");
            require(render(view).save(QStringLiteral("build/verification/achievement-popup-0.11.1.png")),
                    "cannot save achievement preview image");
            std::puts("achievement preview saved"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--achievement-only"))) {
            testAchievementPopup();
            std::puts("achievement popup passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--screenshot-only"))) {
            testCleanScreenshot();
            std::puts("clean screenshots passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--mute-only"))) {
            testMuteStatus();
            std::puts("mute OSD passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--recording-only"))) {
            testRecordingOsd();
            std::puts("recording OSD passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--video-osd-only"))) {
            testVideoRecordingOsd();
            std::puts("live MOV recording OSD passed"); return 0;
        }
        if (app.arguments().contains(QStringLiteral("--script-overlay-only"))) {
            testScriptOverlay();
            std::puts("Lua script overlay passed"); return 0;
        }
        testFourThree();
        testMuteStatus();
        if (app.arguments().contains(QStringLiteral("--aspect-only"))) {
            testFilteredSquarePixels();
            std::puts("filtered square-pixel geometry passed"); return 0;
        }
        testEmulationFpsOverlay();
        testInputDisplayOverlay();
        testOsdBorders();
        testOverlayScaling();
        testReadinessWaiting();
        testGameBorders();
        testScriptOverlay();
        testAnalogPointerEvents();
        testCleanScreenshot();
        testFilteredSquarePixels();
        testUpperLeftBounds();
        testOnlyLatestAction();
        testStatusRelease();
        testRewindAndSpeedStatus();
        testStateSlots();
        testGlobalToggle();
        testVideoRecordingOsd();
        testNoticeExpiry();
        testAchievementPopup();
        testStateSlotExpiry();
        std::puts("OSD tests passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "OSD test failed: %s\n", e.what());
        return 1;
    }
}
