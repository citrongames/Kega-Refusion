#pragma once

// Shared by the input UI and the emulation host; no Qt dependency.
enum class ConsoleProfile { MegaDrive, MasterSystem, GameGear, SG1000, Pico };

enum class ControllerType {
    Pad = 0, LightPhaser = 1, Menacer = 2, Justifier = 3, Mouse = 4, Paddle = 5, SportsPad = 6, HeartBeat = 7
};
constexpr bool isLightgun(ControllerType type) {
    return type == ControllerType::LightPhaser || type == ControllerType::Menacer ||
           type == ControllerType::Justifier;
}
constexpr bool isAnalogController(ControllerType type) {
    return type == ControllerType::Mouse || type == ControllerType::Paddle || type == ControllerType::SportsPad;
}
enum class AimSource { Mouse = 0, LeftStick = 1 };

constexpr bool isRelativeController(ControllerType type) {
    return type == ControllerType::Mouse || type == ControllerType::SportsPad;
}
