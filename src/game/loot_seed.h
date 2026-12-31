#pragma once
#include <cstdint>
#include <string>

// The load barrier's agreed loot seed, written into the native GC item pool's
// rng right after the coordinated checkpoint load restores the pool (hook on
// 3A4910), on both PCs. Retail facts and the census: game/loot_seed_policy.h.
// Unarmed (every uncoordinated load) the hook only calls the
// original, so retail behaviour is unchanged.
namespace aimp {
struct LootSeedSnapshot {
    bool installed=false,armed=false,applied=false,failed=false;
    uint32_t seed=0,offset=0,written=0,previous=0,generation=0,nextGeneration=0,restores=0,applications=0;
    const char* reason="idle";
};
bool LootSeedInstall(uintptr_t base);
bool LootSeedAvailable();
// Immediately before CheckpointLoadSlot(slot): the next native pool restore takes
// `seed` (plus the twin-only offset). False when the hook is not installed.
bool LootSeedArm(uint32_t seed,uint32_t generation,uint32_t nextGeneration);
// The barrier's WorldReady: true when this load's pool restore received the seed.
bool LootSeedFinish(uint32_t generation);
void LootSeedCancel(const char* reason);
LootSeedSnapshot LootSeedRead();
// Snapshot plus a read-only census of the live pool (rng, bag, world-item
// records, collected keys) and of the pickup channel's observed sources, for
// comparing both PCs (status.json "loot").
std::string LootSeedJson();
// Twin testbed only ([debug] loot_seed_offset, inert unless AIMP_TWIN): this
// endpoint writes the agreed seed plus N, like two PCs whose rng differs.
uint32_t LootSeedTwinOffset();
// Twin only: twin-loot-none, the pool's bag is empty from now on, so the next container draws nothing (what the script then gives to a player who
// lacks something, its helper loot, is not the pool's).
const char* LootSeedTwinNone();
}
