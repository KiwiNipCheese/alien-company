#include "game/own_equipment.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace oe = own_equipment;
constexpr uint32_t kManager = 0x134EF40, kSection = 0x134EF48, kWorld = 0x12F0C88, kCharacterVt = 0xEF5D80;
constexpr uint32_t kLight = 0x156C, kMedipen = 0x1570;
using NameKey = void*(__thiscall*)(void*, uint32_t*, const char*);
using Build = uintptr_t*(__thiscall*)(void*, uintptr_t*, const uint32_t*, const float*);
using Assign = void*(__thiscall*)(uintptr_t*, const uintptr_t*);
using Kind = void(__thiscall*)(void*, uint32_t);
using Start = void(__thiscall*)(void*, uintptr_t);
using Select = void(__thiscall*)(void*, unsigned, unsigned, unsigned);
uintptr_t base = 0; bool tried = false, ready = false; const char* reason = "not_seen";
struct Seen {
    uintptr_t body = 0, controller = 0, inventory = 0, light = 0, medipen = 0, slots[11]{};
    bool lightAlive = false, medipenAlive = false;
    uint8_t torch = 0, lit = 0, kept = 0, allowed = 0, held = 0; oe::Hands hands;
    uint32_t last = 0, instead = 0;
} seen;
oe::Rebuild rebuild; oe::Lasts empty; unsigned lights = 0, handsFreed = 0; uint32_t saidMedipen = 0;
SRWLOCK lock = SRWLOCK_INIT;
std::atomic<bool> twinKill{false}, twinDead{false}, twinEmpty{false}, twinHands{false};

bool Copy(uintptr_t at, void* out, size_t n) {
    if (at < 0x10000) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : 0; }
// A strong handle keeps the entity's memory, not its life: shut down it has no id, marked (+2D bit 0) it is about to be.
bool Alive(uintptr_t handle) { const auto e = handle ? Word(handle + 0xC) : 0u; return e && Word(e + 0xC) && !(Byte(e + 0x2D) & 1); }
bool Matches(uint32_t rva, const uint8_t* want, size_t n) {
    uint8_t got[16]{}; if (n > sizeof(got) || !Copy(base + rva, got, n)) return false;
    if (!std::memcmp(got, want, n)) return true;
    return got[0] == 0xE9;   // our own detour (the graph builder 530950: full_player_equipment.cpp)
}
bool Install(uintptr_t image) {
    if (tried) return ready && image == base;
    tried = true; base = image;
    const uint8_t name[] = {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x0C, 0x56, 0x50, 0x8B, 0xF1}, build[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68},
        kind[] = {0x55, 0x8B, 0xEC, 0x8A, 0x45, 0x08, 0x88, 0x41, 0x2C, 0x5D, 0xC2, 0x04, 0x00}, start[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68},
        select[] = {0x53, 0x8A, 0x5C, 0x24, 0x10, 0x56, 0x57};
    char text[19]{}; const char want[] = "Player_Torch_Light";
    ready = Matches(0x522520, name, sizeof(name)) && Matches(0x530950, build, sizeof(build)) && Matches(0x62A900, kind, sizeof(kind)) &&
        Matches(0x524B60, start, sizeof(start)) && Matches(0x3D7860, select, sizeof(select)) &&
        Copy(base + 0xEF49D8, text, sizeof(want)) && !std::memcmp(text, want, sizeof(want));
    reason = ready ? "ready" : "signatures";
    AIMP_INFO("own equipment: installed=%d (light builder 522520/530950/62A900/524B60, slot 3D7860)", int(ready));
    return ready;
}
// What 39DE70 does for a player that has no light yet (39E240..39E3E5).
const char* BuildLight(uintptr_t controller) {
    static const float identity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    alignas(16) float at[12]; std::memcpy(at, identity, sizeof(at));
    auto* manager = reinterpret_cast<void*>(Word(base + kManager)); uint32_t key[4]{}; uintptr_t made = 0; const uintptr_t zero = 0;
    __try {
        reinterpret_cast<NameKey>(base + 0x522520)(manager, key, reinterpret_cast<const char*>(base + 0xEF49D8));
        reinterpret_cast<Build>(base + 0x530950)(manager, &made, key, at);
        const auto entity = made ? Word(made + 0xC) : 0u;
        if (!entity) return "not_built";
        reinterpret_cast<Assign>(base + 0x673C0)(reinterpret_cast<uintptr_t*>(controller + kLight), &made);
        reinterpret_cast<Assign>(base + 0x673C0)(&made, &zero);
        reinterpret_cast<Kind>(base + 0x62A900)(reinterpret_cast<void*>(entity), 7);
        const auto handle = Word(controller + kLight);   // the callee gives this reference back
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(handle + 4));
        reinterpret_cast<Start>(base + 0x524B60)(manager, handle);
        *reinterpret_cast<volatile uint8_t*>(controller + 0x1574) = 0;   // not shown yet: 3C9EB0 shows it if the torch is on
        return "";
    } __except (EXCEPTION_EXECUTE_HANDLER) { return "fault"; }
}
void MarkForDestruction(uintptr_t handle) {
    __try { *reinterpret_cast<volatile uint8_t*>(Word(handle + 0xC) + 0x2D) |= 1; } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool SelectSlot(uintptr_t controller, uintptr_t inventory, unsigned slot) {
    __try {
        *reinterpret_cast<volatile uint8_t*>(inventory + 0x3BE9) = 0;
        reinterpret_cast<Select>(base + 0x3D7860)(reinterpret_cast<void*>(controller), slot, 0, 0); return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void SetEmptyHands(uintptr_t controller, uintptr_t inventory) {
    __try {
        for (const uint32_t field : {0x3BECu, 0x3BF0u}) *reinterpret_cast<volatile uint32_t*>(inventory + field) = 0;
        *reinterpret_cast<volatile uint8_t*>(inventory + 0x3BF4) = 0;
        reinterpret_cast<Select>(base + 0x3D7860)(reinterpret_cast<void*>(controller), 9, 0, 0);
        *reinterpret_cast<volatile uint8_t*>(inventory + 0x3BE9) = 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
bool Read(Seen& s) {
    const auto world = Word(base + kWorld), list = world ? Word(world + 8) : 0u, first = list && Word(list + 0x84) ? Word(Word(list + 0x80)) : 0u;
    s.inventory = world ? Word(world + 0x44) : 0; s.body = s.inventory ? Word(s.inventory + 0x3BC0) : 0;
    if (!s.body || s.body != first || Word(s.body) != base + kCharacterVt) return false;
    s.controller = Word(s.body + 0x1100);
    if (!s.controller || Word(s.controller + 0x1528) != s.body) return false;
    for (unsigned i = 0; i < 11; ++i) s.slots[i] = Word(s.controller + 4 * i);
    s.light = Word(s.controller + kLight); s.medipen = Word(s.controller + kMedipen);
    s.lightAlive = Alive(s.light); s.medipenAlive = Alive(s.medipen);
    s.torch = Byte(s.body + 0x2BA); s.lit = Byte(s.controller + 0x1574);
    s.allowed = Byte(s.body + 0x2BB); s.held = Byte(s.body + 0x2BC);
    s.kept = Byte(s.inventory + 0x3BE8);
    auto& h = s.hands; h.slot = Word(s.controller + 0x150C); h.drawn = Byte(s.controller + 0x1510); h.item = uint32_t(s.slots[9]);
    h.current = Word(s.inventory + 0x3BEC); h.pending = Word(s.inventory + 0x3BF0); h.pendingFlag = Byte(s.inventory + 0x3BF4); h.redraw = Byte(s.inventory + 0x3BE9);
    const auto service = Word(s.body + 0x3AD0); h.asked = service && Word(service + 0x24) == s.body ? Word(service + 0x3EC + 4) : 10u;
    // The gates of the selection itself (27A510): an action that keeps the hands, equipment not allowed, something held for a scene.
    const auto action = Word(s.body + 0x36C);
    h.busy = !action || !(Byte(action + 8) & 2) || !s.allowed || s.held || Word(s.body + 0x427C) || !(Word(s.body + 0x33C) & 0xFFFF);
    s.last = Word(s.controller + 0x1518); s.instead = h.slot != 9 ? h.slot : s.last < 7 && s.slots[s.last] ? s.last : 10;
    return true;
}
}
void OwnEquipmentPhase(uintptr_t image, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !image || !Install(image) || Word(base + kManager) != reinterpret_cast<uintptr_t>(manager)) return;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection);
    struct Native { CRITICAL_SECTION* s; explicit Native(CRITICAL_SECTION* c) : s(c) { EnterCriticalSection(s); } ~Native() { LeaveCriticalSection(s); } } native(section);
    Seen s; const auto generation = CharacterSpawnGeneration(); const auto now = GetTickCount();
    const bool live = generation && generation != UINT32_MAX && Read(s);
    if (!live) { empty = {}; rebuild.dead = {}; AcquireSRWLockExclusive(&lock); seen = {}; ReleaseSRWLockExclusive(&lock); return; }
    const bool settled = CheckpointWorldReady(generation);
    if (twinKill.exchange(false) && s.lightAlive) {   // what 3AC7C0 did to it when the friend's copy still shared it
        MarkForDestruction(s.light);
        AIMP_WARN("twin: the own light %08X is marked for destruction", unsigned(s.light));
    }
    if (rebuild.Step(settled && !s.lightAlive && !twinDead.load(), generation, now)) {
        const char* why = BuildLight(s.controller); if (!*why) ++lights;
        AIMP_WARN("own equipment: this player's flashlight had no light any more (handle %08X, medipen %08X alive=%d, generation %u): %s",
            unsigned(s.light), unsigned(s.medipen), int(s.medipenAlive), generation, *why ? why : "a new one is built");
        Read(s);
    }
    if (settled && !s.medipenAlive && saidMedipen != generation) { saidMedipen = generation;
        AIMP_WARN("own equipment: this player's medipen entity is gone (handle %08X, generation %u)", unsigned(s.medipen), generation); }
    if (twinEmpty.exchange(false)) {
        SetEmptyHands(s.controller, s.inventory); Read(s);
        AIMP_WARN("twin: the own hands wait for an item that does not come (slot %u, take-out mark %u)", s.hands.slot, s.hands.redraw);
    }
    if (empty.Step(settled && s.hands.Empty() && !twinHands.load(), now, oe::kEmptyMs)) {
        empty = {}; const bool done = SelectSlot(s.controller, s.inventory, s.instead); if (done) ++handsFreed;
        AIMP_WARN("own equipment: for %u ms this player's hands waited for an item that does not come (slot %u, take-out mark %u, current item %08X, last weapon %u): "
            "the mark is taken back, slot %u%s", oe::kEmptyMs, s.hands.slot, s.hands.redraw, s.hands.current ? Word(s.hands.current + 0x14) : 0u, s.last, s.instead, done ? "" : " FAILED");
        Read(s);
    }
    AcquireSRWLockExclusive(&lock); seen = s; ReleaseSRWLockExclusive(&lock);
}
void OwnEquipmentTwin(bool dead) { twinDead = dead; if (dead) twinKill = true; }
void OwnEquipmentTwinHands(bool stuck) { twinHands = stuck; if (stuck) twinEmpty = true; }
std::string OwnEquipmentJson() {
    AcquireSRWLockShared(&lock); const Seen s = seen; ReleaseSRWLockShared(&lock);
    char out[900];
    std::snprintf(out, sizeof(out), "{\"state\":\"%s\",\"light\":\"%08X\",\"lightAlive\":%s,\"medipen\":\"%08X\",\"medipenAlive\":%s,\"torch\":%u,\"lit\":%u,"
        "\"slot\":%u,\"drawn\":%u,\"runtime\":%u,\"current\":%u,\"pending\":%u,\"pendingFlag\":%u,\"asked\":%u,\"redraw\":%u,\"kept\":%u,\"allowed\":%u,\"held\":%u,"
        "\"busy\":%s,\"lastWeapon\":%u,\"slotsFilled\":%u,\"lightsBuilt\":%u,\"handsFreed\":%u}",
        reason, unsigned(s.light), s.lightAlive ? "true" : "false", unsigned(s.medipen), s.medipenAlive ? "true" : "false", unsigned(s.torch), unsigned(s.lit),
        s.hands.slot, s.hands.drawn, unsigned(s.hands.item != 0), unsigned(s.hands.current != 0), unsigned(s.hands.pending != 0), s.hands.pendingFlag, s.hands.asked,
        s.hands.redraw, unsigned(s.kept), unsigned(s.allowed), unsigned(s.held), s.hands.busy ? "true" : "false", s.last,
        [&] { unsigned m = 0; for (unsigned i = 0; i < 11; ++i) m |= s.slots[i] ? 1u << i : 0; return m; }(), lights, handsFreed);
    return out;
}
}
