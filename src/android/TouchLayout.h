#pragma once
#include "input/ControllerTargets.h"
#include <QMargins>
#include <QRectF>
#include <algorithm>
#include <array>
#include <cmath>

// Coordinates are logical pixels. Both hit tests and paint use the same layout.
struct TouchLayout {
    struct Key { QPointF center; unsigned id; const char* text; };
    qreal unit;
    QPointF pad;
    std::array<Key, 8> buttons;
    ConsoleProfile profile;
    ControllerType device;
    bool directional() const { return device == ControllerType::Pad || device == ControllerType::HeartBeat; }
    std::array<QPointF,3> applied{};
    QPointF offset(int group) const { return applied[group]; }
    TouchLayout(int w, int h, int scale, ConsoleProfile system, const std::array<QPointF,3>& offsets,
                ControllerType controller = ControllerType::Pad, QMargins safe = {}) :
        unit(std::min({w/(system==ConsoleProfile::Pico?5.8:9.), h/3.5, std::clamp(std::min(w / 12., h / 6.), 40., 82.)*scale/100.})),
        pad(unit * 1.65, h - unit * 1.65),
        buttons{{
            {{w - 2.85*unit,h - .86*unit}, 1, "A"},
            {{w - 1.83*unit,h - 1.08*unit}, 0, "B"},
            {{w - .81*unit,h - 1.30*unit}, 8, "C"},
            {{w - 2.85*unit,h - 1.91*unit}, 10, "X"},
            {{w - 1.83*unit,h - 2.13*unit}, 9, "Y"},
            {{w - .81*unit,h - 2.35*unit}, 11, "Z"},
            {{w*.5 + unit*.76,h - .65*unit}, 3, "Start"},
            {{w*.5 - unit*.76,h - .65*unit}, 2, "Mode"}
        }} , profile(system), device(controller) {
        for(int i=0;i<3;i++) {
            QRectF group;
            if(i==0) group=QRectF(pad-QPointF(1.45*unit,1.45*unit),QSizeF(2.9*unit,2.9*unit));
            else for(const auto& key:buttons)
                if ((key.id==2||key.id==3)==(i==2)) group=group.united(bounds(key));
            // Clamp the controls in window coordinates without remapping the
            // game surface or adding the inset to saved positions on rotation.
            const auto clampAxis=[](qreal pos,qreal low,qreal high,int before,int after) {
                if (low+before<=high-after) { low+=before; high-=after; }
                return qBound(low,pos,high);
            };
            const QPointF shift(clampAxis(offsets[i].x()*w,-group.left(),w-group.right(),safe.left(),safe.right()),
                                clampAxis(offsets[i].y()*h,-group.top(),h-group.bottom(),safe.top(),safe.bottom()));
            applied[i]={shift.x()/qMax(w,1),shift.y()/qMax(h,1)};
            if(i==0) pad+=shift;
            else for(auto& key:buttons)
                if ((key.id==2||key.id==3)==(i==2)) key.center+=shift;
        }
        if (profile != ConsoleProfile::MegaDrive && device!=ControllerType::Mouse) {
            buttons[1].text=profile==ConsoleProfile::Pico ? "●" : "1";
            buttons[2].text=profile==ConsoleProfile::Pico ? "✎" : "2";
            if (profile==ConsoleProfile::MasterSystem) buttons[6].text="Pause";
        }
        if (device == ControllerType::HeartBeat) {
            buttons[2].text = "RPM-";
            buttons[3].text = "BPM-";
            buttons[4].text = "BPM+";
            buttons[5].text = "RPM+";
        }
        if (isLightgun(device)) {
            buttons[0].text = "◎";
            buttons[7].text = "↻";
            buttons[1].text = "2";
            buttons[2].text = "3";
        }
    }
    bool active(unsigned id, bool six) const {
        const auto system=profile==ConsoleProfile::Pico && device==ControllerType::Mouse
            ? ConsoleProfile::MegaDrive : profile;
        for (int target : ControllerTargets::gameTargetRange(system,six,device))
            if (unsigned(target)==id) return true;
        return false;
    }
    bool menuHit(QPointF p) const { return std::hypot(p.x(),p.y()) <= 60; }
    QRectF bounds(const Key& key) const {
        const bool small = key.id == 2 || key.id == 3;
        const QSizeF size = small ? QSizeF(unit*1.35,unit*.68) : QSizeF(unit*.96,unit*.96);
        return {key.center - QPointF(size.width()/2,size.height()/2), size};
    }
    unsigned hit(QPointF p, bool six) const {
        const auto d = (p-pad)/unit;
        const double r = std::hypot(d.x(),d.y());
        if (directional() && r <= 1.56) {
            if (r < .21) return 0;
            unsigned result = 0;
            if (std::abs(d.x()) > .38*r) result |= d.x() < 0 ? 64 : 128;
            if (std::abs(d.y()) > .38*r) result |= d.y() < 0 ? 16 : 32;
            return result;
        }
        for (const auto& k : buttons)
            if (active(k.id,six) && bounds(k).contains(p)) return 1u << k.id;
        return 0;
    }
};
