#include "game/burning.h"
#include "game/burning_policy.h"
#include "game/beat_relay.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace bn = burning;
constexpr uintptr_t kManager = 0x134EF40, kCathode = 0x134EF48, kResolve = 0x5236A0, kAssignHandle = 0x673C0, kPair = 0x4C3360;
// Entity +14 is the class's own interface: its table, and the value at +20.
constexpr uint32_t kCounterInterface = 0xE44658, kBoolInterface = 0xEA1748;
constexpr uint32_t kLookMs = 50;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bn::Watch watch; bn::Gas gases[4]; uint32_t world = 0, shared = 0, thoughtAt = 0, nextLook = 0; uintptr_t body = 0;   // all under `lock`
struct { uint32_t thinks = 0, events = 0, copyDropped = 0, healed = 0, downs = 0, resets = 0, gas = 0, keys = 0, refused = 0; int count = 0, wanted = 0; const char* why = "none"; } stats;
std::atomic<bool> asked{false};

bool Copy(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; Copy(at, &v, 4); return v; }
// The engine's own (leaf, parent) of an entity: shared_fire hangs under no level root, entity_path.h refuses it.
bool Pair(uintptr_t image, uintptr_t entity, uint32_t pair[2]) {
    using Fn = uint32_t*(__thiscall*)(void*, uint32_t*);
    __try { reinterpret_cast<Fn>(image + kPair)(reinterpret_cast<void*>(entity), pair); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return pair[1] != 0;
}
void NewWorld() { const auto now = CharacterSpawnGeneration(); if (now == world) return; world = now; watch.NewWorld(); for (auto& g : gases) g = {}; shared = thoughtAt = 0; body = 0; }   // lock held
// The value of a counter or a switch of the script. CATHODE lock held. False: not loaded, or something else.
bool Value(uintptr_t image, void* manager, uint32_t leaf, uint32_t parent, uint32_t table, int& out) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    const uint32_t pair[2] = {leaf, parent}; const uintptr_t empty = 0; uintptr_t handle = 0; bool ok = false;
    reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, pair);
    const uintptr_t entity = handle ? Word(handle + 0xC) : 0;
    if (entity && Word(entity + 0xC) == leaf && Word(entity + 0x14) == image + table) {
        if (table == kBoolInterface) { uint8_t b = 0; ok = Copy(entity + 0x20, &b, 1); out = b; } else ok = Copy(entity + 0x20, &out, 4); }
    if (handle) reinterpret_cast<Assign>(image + kAssignHandle)(&handle, &empty);
    return ok;
}
void Refused(const char* what, const char* why) { static unsigned said = 0; { Lock l; ++stats.refused; } if (++said <= 6) AIMP_WARN("burning: %s refused: %s", what, why); }

void Flames(uintptr_t image, void* manager, uintptr_t own, bool key, uint32_t now) {
    // The script is only asked while something of it concerns this player.
    bn::Watch copy; uint32_t parent; bool burns;
    { Lock l; copy = watch; parent = shared; burns = thoughtAt && uint32_t(now - thoughtAt) < bn::kThinksMs; }
    if (!parent || (!burns && !copy.healed && !key)) return;
    int count = 0; if (!Value(image, manager, bn::kCounter, parent, kCounterInterface, count)) return;
    float at[3]{}; const bool placed = Copy(own + 0x70, at, sizeof(at));
    // Events come in this same thread (frame pass, CATHODE lock): nothing changes `watch` between the copy and this.
    if (placed) copy.Look(at, [&](uint32_t volume) { int on = 0; return Value(image, manager, bn::kFireOn, volume, kBoolInterface, on) && on; });
    const int wanted = copy.Wanted(); const auto act = key ? copy.LetGo(count) : copy.Step(count, burns, now);
    { Lock l; watch = copy; stats.count = count; stats.wanted = wanted; }
    if (act.downs) {
        int done = 0; for (int i = 0; i < act.downs; ++i) { if (const char* why = BeatRelayCallPin(manager, bn::kCounter, parent, bn::kDown)) { Refused("the counter's Down", why); break; } ++done; }
        static unsigned said = 0; const bool say = ++said <= 40;
        { Lock l; ++stats.healed; stats.downs += done; stats.why = copy.why; }
        if (say) AIMP_WARN("burning: this player's fire is put out: %s; the script counted %d, %d is right, %d taken away; at (%.2f, %.2f, %.2f)", copy.why, count, key ? 0 : wanted, done, at[0], at[1], at[2]);
    }
    if (act.reset) {
        if (const char* why = BeatRelayCallPin(manager, bn::kCounter, parent, bn::kReset)) Refused("the counter's reset", why);
        else { AIMP_INFO("burning: an exit came late, the script counted %d; it counts from 0 again", count); Lock l; ++stats.resets; }
    }
}
void Choking(uintptr_t image, void* manager, bool key, uint32_t now) {
    for (auto& slot : gases) {
        bn::Gas g; { Lock l; g = slot; }
        if (!g.Hurts(now)) continue;
        int present = 0; if (!Value(image, manager, bn::kGasOn, g.parent, kBoolInterface, present)) continue;
        const bool stop = g.Step(present != 0, now) || key; { Lock l; if (slot.parent == g.parent) slot.goneAt = g.goneAt; }
        if (!stop) continue;
        if (const char* why = BeatRelayCallPin(manager, bn::kGasStop, g.parent, bn::kTrigger)) { Refused("the gas's StopDamage", why); continue; }
        AIMP_WARN("burning: the gas of %08X is %s and still hurt: stopped", g.parent, present ? "let go by a key" : "gone"); Lock l; ++stats.gas;
    }
}
}

void BurningOutput(uintptr_t image, uintptr_t entity, uint32_t key) {
    if (key != bn::kOnThink || !entity) return;
    const auto leaf = Word(entity + 0xC); if (leaf != bn::kHurter && leaf != bn::kGasHurter) return;
    uint32_t pair[2]{}; if (!Pair(image, entity, pair) || pair[0] != leaf) return;
    const auto now = GetTickCount(); Lock l; NewWorld();
    if (leaf == bn::kHurter) { ++stats.thinks; shared = pair[1]; thoughtAt = now ? now : 1; return; }
    bn::Gas* spare = nullptr;
    for (auto& g : gases) { if (g.parent == pair[1]) { g.thoughtAt = now; return; } if (!g.Hurts(now) && !spare) spare = &g; }
    if (spare) { *spare = {}; spare->parent = pair[1]; spare->thoughtAt = now; }
}
void BurningEvent(uint32_t volume, uintptr_t who, bool enter) {
    const auto image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto own = npc_position_native::NativePlayer(image, Read); if (!own || who != own) return;
    float at[3]{}; Copy(own + 0x70, at, sizeof(at));
    Lock l; NewWorld(); if (body && body != own) watch.NewBody(); body = own; ++stats.events; watch.Event(volume, enter, at);
}
void BurningCopyDropped() { Lock l; ++stats.copyDropped; }
void BurningPhase(uintptr_t base, void* manager, unsigned mode) {
    if (!base || !manager || mode == 1 || mode == 2) return;
    const auto now = GetTickCount(); const bool key = asked.exchange(false);
    { Lock l; if (!key && nextLook && int32_t(now - nextLook) < 0) return; nextLook = (now + kLookMs) | 1; NewWorld(); if (!key && !shared && !gases[0].parent) return; }
    if (!Config::Get().ownershipBurningWatch && !key) return;
    const auto own = npc_position_native::NativePlayer(base, Read); if (!own) return;
    { Lock l; if (body && body != own) watch.NewBody(); body = own; if (key) ++stats.keys; }
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kCathode); EnterCriticalSection(section);
    if (Word(base + kManager) == uint32_t(reinterpret_cast<uintptr_t>(manager))) { Flames(base, manager, own, key, now); Choking(base, manager, key, now); }
    LeaveCriticalSection(section);
}
bool FireLetGo() {
    asked = true; const auto now = GetTickCount(); Lock l;
    if (world != CharacterSpawnGeneration()) return false;
    if (thoughtAt && uint32_t(now - thoughtAt) < bn::kThinksMs) return true;
    for (const auto& g : gases) if (g.Hurts(now)) return true;
    return false;
}
std::string BurningJson() {
    const auto now = GetTickCount(); char out[560]; Lock l;
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"enabled\":%s,\"burns\":%s,\"count\":%d,\"wanted\":%d,\"standsIn\":%d,\"thinks\":%u,\"events\":%u,\"copyDropped\":%u,\"healed\":%u,\"downs\":%u,\"resets\":%u,"
        "\"lostExits\":%u,\"gasStopped\":%u,\"keys\":%u,\"refused\":%u,\"why\":\"%s\"}", Config::Get().ownershipBurningWatch ? "true" : "false",
        thoughtAt && uint32_t(now - thoughtAt) < bn::kThinksMs ? "true" : "false", stats.count, stats.wanted, [] { int n = 0; for (const auto& f : watch.fires) n += f.parent ? f.inside : 0; return n; }(),
        stats.thinks, stats.events, stats.copyDropped, stats.healed, stats.downs, stats.resets, watch.lost, stats.gas, stats.keys, stats.refused, stats.why);
    return out;
}
}
