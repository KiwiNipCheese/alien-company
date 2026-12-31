#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// The files of the levels this one leads to, read and checked while both play ([net] level_warm, default 1).
//
// The first way into a level with a package (level_package.h) stops for its check: 750 MB hashed on the game's own thread, 0.84 s live, 2.6 s where the disk had to be read; every level of the campaign is entered for the first time once. The
// same files are what the load reads first, so afterwards they are in the system's memory as well.
//
// One thread at background priority (file_digest::Prefetch), once per level visit, kAfterMs after both began to play. Nothing waits for
// it: a file that is not there in time is hashed by the check itself, as before.
namespace aimp {
namespace level_warm {
constexpr uint32_t kAfterMs = 20000;      // the arrival's own loading of zones comes first
constexpr unsigned kMostLevels = 4;       // of those not read yet; the files of four are 3 GB of reading
// The levels a level's exits lead to: "Production\TECH_Comms" -> "TECH_COMMS", each once, without itself. Pure; tools/test_level_warm.cpp.
inline std::vector<std::string> Next(const std::vector<std::string>& targets, const std::string& here) {
    std::vector<std::string> out;
    const auto name = [](std::string s) {
        const auto at = s.find_last_of("\\/"); if (at != std::string::npos) s.erase(0, at + 1);
        for (auto& c : s) if (c >= 'a' && c <= 'z') c = char(c - 32);
        return s; };
    const auto own = name(here);
    for (const auto& t : targets) {
        const auto n = name(t);
        if (!n.empty() && n != own && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
    }
    return out;
}
}  // namespace level_warm
// Session tick: both play (or not).
void LevelWarmTick(bool playing);
}
