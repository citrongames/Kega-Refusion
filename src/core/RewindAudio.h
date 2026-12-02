#pragma once
#include <QByteArray>
#include <algorithm>
#include <array>
#include <cstring>

// Presentation only: one frame of stereo PCM, never part of rewind/save state.
class RewindAudio {
public:
    void reset() { tail_ = {}; }
    QByteArray convert(const QByteArray& pcm, int rate) {
        if (rate < 8000 || rate > 192000 || pcm.isEmpty() || pcm.size() % 4 ||
            pcm.size() > rate / 20 * 4) { reset(); return {}; }
        const qsizetype frames = pcm.size() / 4;
        QByteArray result(pcm.size(), Qt::Uninitialized);
        for (qsizetype i = 0; i < frames; ++i)
            std::memcpy(result.data() + i * 4, pcm.constData() + (frames - 1 - i) * 4, 4);
        // Bridge discontinuities without changing duration or swapping L/R.
        // At faster rewind, omitted frames remain omitted: no extra core runs.
        const int ramp = int(std::min<qsizetype>(frames, std::max(1, rate / 1000)));
        for (int i = 0; i < ramp; ++i) {
            std::array<qint16,2> sample;
            std::memcpy(sample.data(), result.constData() + i * 4, 4);
            for (int c = 0; c < 2; ++c)
                sample[c] = qint16((int(tail_[c]) * (ramp - i - 1) + int(sample[c]) * (i + 1)) / ramp);
            std::memcpy(result.data() + i * 4, sample.data(), 4);
        }
        std::memcpy(tail_.data(), result.constData() + (frames - 1) * 4, 4);
        return result;
    }
private:
    std::array<qint16,2> tail_{};
};
