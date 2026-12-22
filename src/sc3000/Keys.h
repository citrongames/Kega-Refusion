#pragma once
#include <cstdint>
#include <cstring>

namespace ScKeyboard {
// IDs are physical matrix positions (row * 12 + column), independent of
// the host layout. Bit 84 is the separate reset switch (Z80 NMI).
inline constexpr unsigned Tag = 2;
inline constexpr unsigned Bytes = 11;
struct Key { const char *name; unsigned id, row, width; const char *kana; };
inline constexpr Key keys[] = {
    {"Home", 28, 0, 2, ""},
    {"1", 0, 0, 1, "ヌ"},
    {"2", 12, 0, 1, "フ"},
    {"3", 24, 0, 1, "ア"},
    {"4", 36, 0, 1, "ウ"},
    {"5", 48, 0, 1, "エ"},
    {"6", 60, 0, 1, "オ"},
    {"7", 72, 0, 1, "ヤ"},
    {"8", 8, 0, 1, "ユ"},
    {"9", 20, 0, 1, "ヨ"},
    {"0", 32, 0, 1, "ワ"},
    {"-", 44, 0, 1, "ホ"},
    {"^", 56, 0, 1, "ヘ"},
    {"Yen", 68, 0, 1, "ー"},
    {"Del", 40, 0, 2, ""},
    {"Func", 71, 1, 2, ""},
    {"Q", 1, 1, 1, "タ"},
    {"W", 13, 1, 1, "テ"},
    {"E", 25, 1, 1, "イ"},
    {"R", 37, 1, 1, "ス"},
    {"T", 49, 1, 1, "カ"},
    {"Y", 61, 1, 1, "ン"},
    {"U", 73, 1, 1, "ナ"},
    {"I", 7, 1, 1, "ニ"},
    {"O", 19, 1, 1, "ラ"},
    {"P", 31, 1, 1, "セ"},
    {"@", 43, 1, 1, "゛"},
    {"[", 55, 1, 1, "゜"},
    {"Break", 80, 1, 2, ""},
    {"Ctrl", 82, 2, 2, ""},
    {"A", 2, 2, 1, "チ"},
    {"S", 14, 2, 1, "ト"},
    {"D", 26, 2, 1, "シ"},
    {"F", 38, 2, 1, "ハ"},
    {"G", 50, 2, 1, "キ"},
    {"H", 62, 2, 1, "ク"},
    {"J", 74, 2, 1, "マ"},
    {"K", 6, 2, 1, "ノ"},
    {"L", 18, 2, 1, "リ"},
    {";", 30, 2, 1, "レ"},
    {":", 42, 2, 1, "ケ"},
    {"]", 54, 2, 1, "ム"},
    {"Enter", 66, 2, 2, ""},
    {"Shift", 83, 3, 2, ""},
    {"Z", 3, 3, 1, "ツ"},
    {"X", 15, 3, 1, "サ"},
    {"C", 27, 3, 1, "ソ"},
    {"V", 39, 3, 1, "ヒ"},
    {"B", 51, 3, 1, "コ"},
    {"N", 63, 3, 1, "ミ"},
    {"M", 75, 3, 1, "モ"},
    {",", 5, 3, 1, "ネ"},
    {".", 17, 3, 1, "ル"},
    {"/", 29, 3, 1, "メ"},
    {"Pi", 41, 3, 1, "ロ"},
    {"Up", 78, 3, 1, ""},
    {"Reset", 84, 3, 2, ""},
    {"Graph", 81, 4, 2, ""},
    {"Kana", 4, 4, 2, "カナ"},
    {"Space", 16, 4, 6, ""},
    {"Left", 65, 4, 1, ""},
    {"Down", 53, 4, 1, ""},
    {"Right", 77, 4, 1, ""}
};
inline bool known(unsigned id) {
    for (const Key& k : keys) if (k.id == id) return true;
    return false;
}
inline bool valid(const uint8_t* packet) {
    if (packet[0] != Tag) return false;
    static constexpr auto used = []{
        struct Masks { unsigned char byte[32]{}; } mask;
        for (const auto& k : keys) mask.byte[1 + k.id/8] |= 1u << (k.id%8);
        return mask;
    }();
    for (unsigned i=1;i<32;++i) if (packet[i] & ~used.byte[i]) return false;
    return true;
}
inline bool held(const uint8_t *packet, unsigned id) {
    return packet[0]==Tag && id<=84 && (packet[1+id/8] & (1u << (id%8)));
}
inline void set(uint8_t *packet, unsigned id, bool down) {
    if (id>84) return;
    packet[0]=Tag;
    const unsigned mask=1u << (id%8);
    auto& byte=packet[1+id/8];
    byte=uint8_t(down ? byte|mask : byte&~mask);
}
}
