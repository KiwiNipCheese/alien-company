#pragma once
#include <cstdint>
#include <string>
namespace aimp {
bool FullPlayerExplosionInstall(uintptr_t base);
bool FullPlayerExplosionAvailable();
void FullPlayerExplosionClear();
bool FullPlayerExplosionRetireReady();
// Only the synchronous original native blast packet dispatch may bypass the
// local-player fallback used by the direct-source friendly-fire classifier.
// Health authority suppression always runs before this predicate.
bool FullPlayerExplosionUnattributedDamage(uintptr_t component,uintptr_t cause);
struct FullPlayerExplosionSnapshot {
    bool installed=false,failed=false;
    uint32_t active=0,collected=0,attributed=0,excluded=0,retired=0;
    const char* reason="not_installed";
};
FullPlayerExplosionSnapshot FullPlayerExplosionRead();
// Every blast on this machine: where it went off, by whom, where this machine has the nearest NPC then, and whether it struck it. Both machines run a
// thrown item's blast; only the host's hurts. Log lines "blast N", status `blasts`.
std::string FullPlayerBlastJson();
// Twin only (twin-copy-blast-misses:1, host): the partner's copy's blasts leave the NPCs alone, as when an NPC ran out of their reach meanwhile.
void FullPlayerExplosionTwinMiss(bool on);
// After a fault: the leases hold plain values only, so one whose slot changed is simply dropped.
bool FullPlayerExplosionRecover();
}
