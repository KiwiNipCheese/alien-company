// The files of the next levels, read in advance (level_warm.h).
#include "game/level_warm.h"
#include "core/config.h"
#include "core/file_digest.h"
#include "core/log.h"
#include "game/active_level.h"
#include "game/character_spawn.h"
#include "game/level_package.h"
#include <windows.h>

namespace aimp {
void LevelWarmTick(bool playing) {
    static uint32_t since = 0, warmed = 0;   // session thread only; warmed: the generation this was done in
    const uint32_t now = GetTickCount(), generation = CharacterSpawnGeneration();
    if (!playing || !Config::Get().levelWarm || !generation || warmed == generation) { since = 0; return; }
    if (!since) { since = now ? now : 1; return; }
    if (uint32_t(now - since) < level_warm::kAfterMs) return;
    warmed = generation;
    const auto& level = active_level::Manifest();
    std::vector<std::string> targets, files; std::string names; unsigned levels = 0;
    for (const auto& s : level.switches) if (s.target) targets.push_back(s.target);
    for (const auto& next : level_warm::Next(targets, level.directory)) {
        if (levels == level_warm::kMostLevels) break;
        const auto of = LevelPackageFiles(next.c_str()); if (of.empty()) continue;   // none, or it was visited: checked already
        ++levels;
        files.insert(files.end(), of.begin(), of.end()); names += (names.empty() ? "" : ", ") + next;
    }
    if (files.empty()) return;
    AIMP_INFO("level warm: reading %u files of %s in the background", unsigned(files.size()), names.c_str());
    file_digest::Prefetch(files.data(), files.size(), 1ull << 31);
}
}
