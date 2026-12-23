#pragma once

#include "ui/InputDisplayPainter.h"
#include <QThreadPool>
#include <atomic>
#include <memory>

namespace AndroidVideo {
// The first press of each combination would otherwise rasterize every
// antialiased path on the GUI thread. Prepare button pixels once at the
// actual display scale, using the same artwork as the regular renderer.
class PadHighlights {
    struct Pixel { int index; QRgb color; };
    struct Artwork {
        InputDisplayDevice device;
        QSize size;
        qreal scale;
        QImage idle;
        std::array<QVector<Pixel>, 12> buttons;
        std::array<quint16, 12> conflicts{};
        std::atomic_bool ready{false};

        void prepare() {
            InputDisplayState state;
            state.players[0].device = device;
            auto draw = [&](unsigned mask) {
                state.players[0].buttons = mask;
                QImage image(size, QImage::Format_ARGB32_Premultiplied);
                image.fill(Qt::transparent);
                QPainter p(&image);
                InputDisplayPainter::paintRow(p, state, scale);
                p.end();
                return image;
            };
            idle = draw(0);
            if (idle.isNull()) return;
            const auto* base = reinterpret_cast<const QRgb*>(idle.constBits());
            const int count = size.width() * size.height();
            QVector<quint16> owner(count);
            for (unsigned bit = 0; bit < buttons.size(); ++bit) {
                const auto pressed = draw(1u << bit);
                if (pressed.isNull()) return;
                const auto* src = reinterpret_cast<const QRgb*>(pressed.constBits());
                for (int i = 0; i < count; ++i) {
                    if (base[i] == src[i]) continue;
                    // At very small scales antialiased edges may overlap.
                    // Such combinations still use the original painter.
                    conflicts[bit] |= owner[i];
                    owner[i] |= 1u << bit;
                    buttons[bit].append({i, src[i]});
                }
            }
            ready.store(true, std::memory_order_release);
        }
    };
    std::shared_ptr<Artwork> artwork_;

public:
    void clear() { artwork_.reset(); }

    QImage render(const InputDisplayState& state, QSize size, qreal scale) {
        const auto& pad = state.players.front();
        // Cap the base image at 256 KiB. Analog accessories, larger
        // layouts and multiplayer rows keep the existing row cache.
        if (pad.device < InputDisplayDevice::MegaDrive3 || pad.device > InputDisplayDevice::SG1000 ||
            size.isEmpty() || qint64(size.width()) * size.height() > 65536 ||
            std::any_of(state.players.begin() + 1, state.players.end(),
                        [](const auto& other) { return other.device != InputDisplayDevice::None; })) {
            clear();
            return {};
        }
        if (!artwork_ || artwork_->device != pad.device || artwork_->size != size || artwork_->scale != scale) {
            artwork_ = std::make_shared<Artwork>();
            artwork_->device = pad.device;
            artwork_->size = size;
            artwork_->scale = scale;
            // Skip superseded layouts when dequeued. The task only owns
            // images and never accesses the view or the GL context.
            QThreadPool::globalInstance()->start([weak = std::weak_ptr(artwork_)] {
                if (auto job = weak.lock()) job->prepare();
            }, -1);
            return {};
        }
        if (!artwork_->ready.load(std::memory_order_acquire)) return {};
        QImage result = artwork_->idle;
        for (unsigned bit = 0; bit < artwork_->buttons.size(); ++bit) {
            if (!(pad.buttons & (1u << bit))) continue;
            if (artwork_->conflicts[bit] & pad.buttons) return {};
            auto* dst = reinterpret_cast<QRgb*>(result.bits());
            for (auto pixel : artwork_->buttons[bit]) dst[pixel.index] = pixel.color;
        }
        return result;
    }
};
} // namespace AndroidVideo
