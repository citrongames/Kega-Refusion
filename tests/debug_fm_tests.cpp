#include "MdFmFixture.h"
#include "core/LibretroHost.h"
#include <QCoreApplication>
#include <QFile>
#include <QJsonObject>
#include <QLibrary>
#include <QTemporaryDir>
#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool good, const char* why) { if (!good) throw std::runtime_error(why); }
void save(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size(), "fixture write");
}
// Adapted from the project's original SMS FM fixture; parameter is YM2413
// melody channel number. PSG is silent and FM alone is routed to output.
QByteArray smsFmRom(unsigned channel) {
    QByteArray b(32768, char(0)); int pc = 0;
    const auto byte = [&](unsigned v) { b[pc++] = char(v); };
    const auto out = [&](unsigned v, unsigned port) {
        byte(0x3e); byte(v); byte(0xd3); byte(port);
        for (int delay = 0; delay < 24; ++delay) byte(0x00); // OPLL I/O pipeline
    };
    byte(0xf3); byte(0x31); byte(0xf0); byte(0xdf);
    for (unsigned v : {0x9fu, 0xbfu, 0xdfu, 0xffu}) out(v, 0x7f);
    out(1, 0xf2);
    out(0x30 + channel, 0xf0); out(0x10, 0xf1);
    out(0x10 + channel, 0xf0); out(0x80, 0xf1);
    out(0x20 + channel, 0xf0); out(0x15, 0xf1);
    byte(0x18); byte(0xfe);
    b.replace(0x7ff0, 8, "TMR SEGA"); b[0x7fff] = char(0x4c);
    return b;
}

double energy(LibretroHost& host, int count = 5) {
    double total = 0; size_t samples = 0;
    for (int frame = 0; frame < count; ++frame) {
        host.runFrame();
        const auto& pcm = host.audio();
        require(!pcm.isEmpty() && pcm.size() % 2 == 0, "PCM stream missing");
        if (frame == 0) continue; // allow held output and blip to settle
        const auto* data = reinterpret_cast<const qint16*>(pcm.constData());
        for (qsizetype i = 0; i < pcm.size() / 2; ++i) {
            total += double(data[i]) * data[i]; ++samples;
        }
    }
    return samples ? std::sqrt(total / samples) : 0;
}

void useNukedSms(LibretroHost& host, QString& error) {
    auto config = host.movieConfiguration();
    auto options = config.value(QStringLiteral("options")).toObject();
    options.insert(QStringLiteral("genesis_plus_gx_ym2413_core"), QStringLiteral("nuked"));
    config.insert(QStringLiteral("options"), options);
    require(host.prepareMovie(config, error), qPrintable(error));
}

void checkSavedFm(LibretroHost& host, bool nuked, QString& error) {
    const auto model = [](bool selected) {
        return selected ? QStringLiteral("nuked (ym2612)") : QStringLiteral("mame (ym2612)");
    };
    const auto active = [&] {
        return host.movieConfiguration().value("options").toObject().value("genesis_plus_gx_ym2612").toString();
    };
    require(host.saveState(0, error), qPrintable(error));
    const auto sample = [&] {
        for (int i = 0; i < 3; ++i) host.runFrame(); // Allow the output filter to settle.
        return host.audio();
    };
    require(host.loadState(0, error), qPrintable(error));
    const auto reference = sample();
    host.setNukedYm2612(!nuked);
    require(active() == model(nuked), "pending choice changed the running FM engine");
    require(host.hardReset(error), qPrintable(error));
    require(active() == model(!nuked), "power cycle did not select pending FM engine");
    require(host.loadState(0, error), qPrintable(error));
    require(active() == model(nuked), "cross-engine state did not restore its FM engine");
    require(!reference.isEmpty() && sample() == reference, "restored FM samples differ across engines");
}

using Memory = void* (*)(unsigned);
void checkChannel(LibretroHost& host, unsigned channel, unsigned bit, Memory memory) {
    const double normal = energy(host, 10);
    if (bit < 10) {
        const auto* ram = static_cast<const unsigned char*>(memory(RETRO_MEMORY_SYSTEM_RAM));
        require(ram && ram[0] == 0x5a && ram[1] == 0x5a,
                "MD fixture did not complete YM2612 setup");
    }
    host.setDebugMasks(0, quint64(1) << bit);
    const double muted = energy(host, 7);
    host.setDebugMasks(0, quint64(1) << ((bit == 4 || bit == 10) ? bit + 1 : bit - 1));
    const double other = energy(host, 7);
    host.setDebugMasks(0, 0);
    const double resumed = energy(host, 7);
    std::printf("bit=%u ch=%u normal=%.1f muted=%.1f other=%.1f resumed=%.1f\n",
                bit, channel, normal, muted, other, resumed);
    require(normal > 20, "FM fixture produced no signal");
    require(muted < normal * 0.18 + 12, "own FM mask did not silence channel");
    require(other > normal * 0.45, "other FM mask silenced active channel");
    require(resumed > normal * 0.45, "FM signal did not resume");
    if (bit == 4 || bit == 10) {
        host.setDebugAudioGain(bit, 50);
        const double half = energy(host, 7);
        host.setDebugAudioGain(bit, 100);
        const double full = energy(host, 7);
        std::printf("gain bit=%u half=%.1f full=%.1f\n", bit, half, full);
        require(half > normal * 0.30 && half < normal * 0.70, "50% FM gain did not scale output");
        require(full > normal * 0.45, "100% FM gain did not restore output");
    }
}

void run(const QString& core, bool nuked) {
    QTemporaryDir dir; require(dir.isValid(), "temporary directory");
    QString error;
    QLibrary inspect(core);
    auto memory = reinterpret_cast<Memory>(inspect.resolve("retro_get_memory_data"));
    require(memory != nullptr, "core memory API");
    for (unsigned channel = 0; channel < 6; ++channel) {
        const auto path = dir.filePath(QStringLiteral("fm%1.md").arg(channel));
        save(path, mdFmRom(channel));
        LibretroHost host(core, dir.filePath(QStringLiteral("md-data%1").arg(channel)));
        host.setNukedYm2612(nuked);
        require(host.load(path, error), qPrintable(error));
        checkChannel(host, channel, 4 + channel, memory);
        if (!channel) checkSavedFm(host, nuked, error);
    }
    for (unsigned channel = 0; channel < 9; ++channel) {
        const auto path = dir.filePath(QStringLiteral("fm%1.sms").arg(channel));
        save(path, smsFmRom(channel));
        LibretroHost host(core, dir.filePath(QStringLiteral("sms-data%1").arg(channel)));
        require(host.load(path, error), qPrintable(error));
        if (nuked) useNukedSms(host, error);
        checkChannel(host, channel, 10 + channel, memory);
    }
    std::puts(nuked ? "PASS: Nuked MD/SMS FM channel masks" : "PASS: MAME MD/SMS FM channel masks");
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    try {
        require(argc >= 2, "core path required");
        run(QString::fromLocal8Bit(argv[1]), argc >= 3 && QByteArray(argv[2]) == "--nuked");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what()); return 1;
    }
}
