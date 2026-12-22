#pragma once
#include "ControllerType.h"
#include <cstddef>

// A target is a bit index in the shared controller mask. Keep mappings,
// touch controls and the binding editor on the same device definition.
namespace ControllerTargets {
inline constexpr int mdTargets[] = {4, 5, 6, 7, 1, 0, 8, 10, 9, 11, 3, 2};
inline constexpr int heartbeatTargets[] = {4, 5, 6, 7, 1, 0, 10, 9, 8, 11, 3};
inline constexpr int md3Targets[] = {4, 5, 6, 7, 1, 0, 8, 3};
inline constexpr int smsTargets[] = {4, 5, 6, 7, 0, 8, 3};
inline constexpr int sgTargets[] = {4, 5, 6, 7, 0, 8};
inline constexpr int phaserTargets[] = {1, 2};
inline constexpr int menacerTargets[] = {1, 0, 8, 3, 2};
inline constexpr int justifierTargets[] = {1, 3, 2};
inline constexpr int mouseTargets[] = {1, 0, 8, 3};
inline constexpr int paddleTargets[] = {0};
inline constexpr int sportsTargets[] = {0, 8, 3};
constexpr ControllerType validControllerType(ConsoleProfile profile, ControllerType type) {
    if (profile == ConsoleProfile::MegaDrive &&
        (type == ControllerType::Menacer || type == ControllerType::Justifier ||
         type == ControllerType::Mouse || type == ControllerType::HeartBeat)) return type;
    if (profile == ConsoleProfile::MasterSystem &&
        (type == ControllerType::LightPhaser || type == ControllerType::Paddle || type == ControllerType::SportsPad)) return type;
    return ControllerType::Pad;
}
struct TargetRange {
    const int* first;
    std::size_t count;
    constexpr const int* begin() const { return first; }
    constexpr const int* end() const { return first + count; }
};
constexpr TargetRange gameTargetRange(ConsoleProfile profile, bool sixButton = true,
                            ControllerType type = ControllerType::Pad) {
    switch (validControllerType(profile, type)) {
    case ControllerType::LightPhaser: return {phaserTargets, 2};
    case ControllerType::Menacer: return {menacerTargets, 5};
    case ControllerType::Justifier: return {justifierTargets, 3};
    case ControllerType::Mouse: return {mouseTargets, 4};
    case ControllerType::Paddle: return {paddleTargets, 1};
    case ControllerType::SportsPad: return {sportsTargets, 3};
    case ControllerType::HeartBeat: return {heartbeatTargets, 11};
    case ControllerType::Pad: break;
    }
    if (profile == ConsoleProfile::MegaDrive)
        return sixButton ? TargetRange{mdTargets, 12} : TargetRange{md3Targets, 8};
    if (profile == ConsoleProfile::SG1000 || profile == ConsoleProfile::Pico) return {sgTargets, 6};
    return {smsTargets, 7};
}
}
