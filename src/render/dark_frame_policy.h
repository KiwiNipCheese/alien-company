#pragma once
#include <cstdint>

// The finished frame of a player that has just come in: black, although it plays?
// Pure; tools/test_dark_frame.cpp. The runtime (render/dark_frame.cpp) reads a grid of single pixels of the game's own frame, before
// anything of the mod's is drawn.
namespace aimp::dark_frame {
constexpr uint32_t kWatchMs = 30000;     // after the admission, and after every new world
constexpr uint32_t kEveryMs = 250, kDarkMs = 3000;
constexpr unsigned kColumns = 16, kRows = 8, kPoints = kColumns * kRows;
constexpr uint32_t kBlack = 3;           // of 255, the brightest channel. A dark room has lamps, screens, the HUD
constexpr unsigned kMayShine = 2;        // the reticle's dot, one line of text
struct Watch {
    uint32_t began = 0, dark = 0, next = 0; bool on = false, told = false; unsigned samples = 0, blackSamples = 0;
    void Begin(uint32_t now) { *this = {}; began = now; on = true; }
    bool Wants(uint32_t now) { if (!on) return false; if (uint32_t(now - began) > kWatchMs) { on = false; return false; } return int32_t(now - next) >= 0 || !next; }
    // excused: the picture is dark on purpose (the cover, a film, the pause menu, a player that is down). True once: it is black and should not be.
    bool Sample(unsigned bright, bool excused, uint32_t now) {
        next = now + kEveryMs ? now + kEveryMs : 1; ++samples;
        if (excused || bright > kMayShine) { dark = 0; return false; }
        ++blackSamples; if (!dark) dark = now ? now : 1;
        if (told || uint32_t(now - dark) < kDarkMs) return false;
        told = true; return true; }
};
// The brightest channel (0-255) of one pixel; order as hud_notice::ByteOrder (1 RGBA8, 2 BGRA8, 3 RGB10A2).
inline uint32_t Brightest(uint32_t p, int order) {
    const uint32_t a = order == 3 ? (p & 1023) >> 2 : p & 255, b = order == 3 ? (p >> 10 & 1023) >> 2 : p >> 8 & 255, c = order == 3 ? (p >> 20 & 1023) >> 2 : p >> 16 & 255;
    return a > b ? (a > c ? a : c) : (b > c ? b : c);
}
}
