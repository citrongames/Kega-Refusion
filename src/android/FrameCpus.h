#pragma once
#include "FrameCpuPolicy.h"
#include <QFile>
#include <sched.h>

// Owned by the emulation thread. Never change the process, UI or audio mask.
class AndroidFrameCpus final {
    cpu_set_t original{}, faster{};
    FrameCpuPolicy pressure;
    bool probed = false, available = false, active = false;

    bool select(const char* attribute) {
        std::array<unsigned,CPU_SETSIZE> scores{};
        for (int i=0; i<CPU_SETSIZE; ++i) {
            if (!CPU_ISSET(i,&original)) continue;
            QFile file(QStringLiteral("/sys/devices/system/cpu/cpu%1/").arg(i)
                       + QString::fromLatin1(attribute));
            if (!file.open(QIODevice::ReadOnly)) return false;
            scores[i] = file.readLine(32).trimmed().toUInt();
            if (!scores[i]) return false;
        }
        const unsigned cutoff = FrameCpuPolicy::threshold(scores);
        if (!cutoff) return false;
        CPU_ZERO(&faster);
        for (int i=0; i<CPU_SETSIZE; ++i)
            if (scores[i] > cutoff) CPU_SET(i,&faster);
        return true;
    }
public:
    ~AndroidFrameCpus() { release(); }

    void prepare() {
        if (probed) return;
        probed = true;
        if (sched_getaffinity(0,sizeof(original),&original) != 0) return;
        available = select("cpu_capacity") || select("cpufreq/cpuinfo_max_freq");
    }
    void frame(qint64 remaining, qint64 period) {
        if (!available || active || !pressure.busy(remaining,period)) return;
        active = sched_setaffinity(0,sizeof(faster),&faster) == 0;
        if (!active) available = false;
    }
    void release() {
        if (active) sched_setaffinity(0,sizeof(original),&original);
        active = false;
        pressure = {};
    }
};
