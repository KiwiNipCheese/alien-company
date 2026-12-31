#pragma once
// Which devices nothing carries to the other machine (device_catalog.h, generated): a use of one is said in the log, so a
// player's "that button did nothing for the other player" has a line behind it. Pure; beat_relay.cpp DeviceLogUse is the runtime.
#include "game/device_catalog.h"
#include <cstring>

namespace aimp::device_log {
namespace dc = device_catalog;
inline const dc::Table* Select(const char* level) {
    for (const auto& t : dc::Tables) if (level && !std::strcmp(t.level, level)) return &t;
    return nullptr;
}
inline const dc::Point* Find(const dc::Table& t, uint32_t leaf, uint32_t parent) {
    unsigned lo = 0, hi = t.count;
    while (lo < hi) {
        const auto mid = (lo + hi) / 2; const auto& p = t.points[mid];
        if (p.leaf < leaf || (p.leaf == leaf && p.parent < parent)) lo = mid + 1; else hi = mid;
    }
    return lo < t.count && t.points[lo].leaf == leaf && t.points[lo].parent == parent ? &t.points[lo] : nullptr;
}
// Why nothing carries this device's use; nullptr when something does (its own channel logs it).
inline const char* Reason(const dc::Table& t, uint32_t leaf, uint32_t parent) {
    const auto* p = Find(t, leaf, parent);
    return !p ? "in no table" : p->how < dc::SharedHows ? nullptr : dc::Hows[p->how];
}
// One line per device in 10 s, and one line in a second altogether.
struct Gate {
    static constexpr uint32_t kSameMs = 10000, kAnyMs = 1000;
    struct Seen { uint32_t leaf = 0, parent = 0, at = 0; bool used = false; } seen[16];
    unsigned next = 0; uint32_t last = 0; bool any = false;
    bool Pass(uint32_t leaf, uint32_t parent, uint32_t now) {
        if (any && now - last < kAnyMs) return false;
        for (auto& s : seen) if (s.used && s.leaf == leaf && s.parent == parent) {
            if (now - s.at < kSameMs) return false;
            s.at = last = now; return true;
        }
        seen[next++ % 16] = {leaf, parent, now, true}; last = now; any = true; return true;
    }
};
}  // namespace aimp::device_log
