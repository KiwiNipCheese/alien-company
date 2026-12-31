#pragma once
#include <cstdint>
#include <string>

// A load that waits 40 s for zones nobody asks for (six loads of three saves, 39.46 s each, black with the loading sign).
//
// While a save is restored the script manager stands in mode 2 (529B20, every step of the loading screen). It goes on when its scripts have started, every zone that is
// asked for is loaded (546330), and 546710 agrees: that one reads the list of zones that were loaded when the save was made and refuses as long as one of them is neither
// asked for nor loaded; or after 40000 ms ([124C85C]). Alone the list is what lies round the player, and the first look of the camera asks for it. In a session the host
// also keeps the zones round its friend's copy loaded (world_activity.h): a save made while the friend was far away lists those too, and after the
// load nobody asks for them.
// Its answer counts for 2 s, asked again at every step and only while everything that IS asked for has been loaded; then the load goes on as retail does after
// its 40 s. Saves that already carry such a list are served as well.
namespace aimp {
struct RestoreWaitPolicy {
    static constexpr uint32_t GraceMs = 2000, GapMs = 1500;      // Gap: no question for so long: another load
    uint64_t since = 0, last = 0; uint32_t cut = 0, longestMs = 0;
    // The answer to give for the native one.
    bool Answer(bool native, uint64_t now) {
        if (last && now - last > GapMs) since = 0;
        last = now; if (native) { since = 0; return true; }
        if (!since) { since = now ? now : 1; return false; }
        const auto ms = uint32_t(now - since); if (ms > longestMs) longestMs = ms;
        if (ms < GraceMs) return false;
        since = 0; ++cut; return true;
    }
};
void RestoreWaitInstall(uintptr_t base);
std::string RestoreWaitJson();
}