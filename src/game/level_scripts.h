#pragma once
// The active level's generated parity data:
//   * trigger classes, story gates, lifts, scenes, beats and movies: tools/trigger-manifest/generate.py, one table per session
//     level (trigger_catalog.h, story_gate_catalog.h, lift_catalog.h, scene_catalog.h, beat_catalog.h, movie_catalog.h), each keyed by its level and the
//     COMMANDS.PAK digest it was generated from;
//   * traversal instances and the copy's identity composite: the level manifest (active_level.h).
// TECH_COMMS always uses its own data. Every other level uses its tables only with [net] level_parity
// (default 0: those systems run retail there, as before the data was per level: empty trigger, gate and
// lift tables, no traversal replay, the copy's synthetic pair).
#include "game/level_manifest.h"
#include "game/trigger_catalog.h"
#include "game/story_gate_catalog.h"
#include "game/lift_catalog.h"
#include "game/scene_catalog.h"
#include "game/beat_catalog.h"
#include "game/movie_catalog.h"
#include "game/way_catalog.h"
#include <cstring>

namespace aimp::level_scripts {
inline constexpr const char* Reference = "TECH_COMMS";
inline bool IsReference(const level_manifest::Manifest& m) { return m.level && !std::strcmp(m.level, Reference); }
// Whether manifest m's per-level data applies (TECH_COMMS, or any level with level_parity).
inline bool Applies(const level_manifest::Manifest& m, bool parity) { return parity || IsReference(m); }
// hex: 64 lowercase hex digits; true when they spell digest d.
inline bool SameDigest(const char* hex, const level_manifest::Digest& d) {
    if (!hex || std::strlen(hex) != 64) return false;
    const char digits[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32; ++i)
        if (hex[2 * i] != digits[d[i] >> 4] || hex[2 * i + 1] != digits[d[i] & 15]) return false;
    return true;
}
// Pure (offline tests): the table generated for m's level from an archive m accepts, or nullptr (no table,
// or another level without level_parity).
template<class Table> const Table* Select(const level_manifest::Manifest& m, const Table* tables, unsigned count, bool parity) {
    if (!Applies(m, parity) || !m.level) return nullptr;
    for (unsigned i = 0; i < count; ++i) {
        const auto& t = tables[i];
        if (!t.level || std::strcmp(t.level, m.level)) continue;
        for (const auto& d : m.accepted) if (SameDigest(t.archive, d)) return &t;
    }
    return nullptr;
}

// Runtime (level_scripts.cpp): the active level's tables; an empty table (level "", count 0) when none applies.
const trigger_catalog::Table& Triggers();
const story_gate_catalog::Table& Gates();
const lift_catalog::Table& Lifts();
const scene_catalog::Table& Scenes();
const beat_catalog::Table& Beats();
const movie_catalog::Table& Movies();
const way_catalog::Table& Ways();
// The active level's per-level data applies (Applies on active_level::Manifest() and [net] level_parity).
bool Active();
}  // namespace aimp::level_scripts
