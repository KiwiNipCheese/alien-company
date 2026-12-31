#pragma once
// Every generated level manifest the DLL carries (src/game/levels/registry.inc, tools/level-manifest)
// and the selection of the active level from a verified checkpoint.
#include "game/level_manifest.h"
#include <cstdint>

namespace aimp::level_registry {
level_manifest::Span<const level_manifest::Manifest*> All();
const level_manifest::Manifest* FindByLevel(const char* level);            // generator id, e.g. "TECH_HUB"
const level_manifest::Manifest* FindByNativeName(const char* name);        // e.g. "Production\Tech_Comms"
const level_manifest::Manifest* FindByArchive(const level_manifest::Digest& archive);
// The level whose canonical COMMANDS.PAK digest is `canonical` (what a load identity carries).
const level_manifest::Manifest* FindByCanonical(const level_manifest::Digest& canonical);
// The level a CHSV names at +32 ("Production\..."), when it is registered; null otherwise.
const level_manifest::Manifest* ForCheckpoint(const uint8_t* bytes,unsigned count);
// Activates the checkpoint's level when it is a registered session level (manifest.session) that
// fits the runtime capacities. Returns whether the checkpoint's level is now the active level; the
// active level is unchanged when the checkpoint names an unregistered or non-session level.
bool ActivateForCheckpoint(const uint8_t* bytes,unsigned count);
}
