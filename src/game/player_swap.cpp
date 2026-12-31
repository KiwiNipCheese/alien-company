#include "game/player_swap.h"
#include "game/player_swap_policy.h"
#include "game/own_player_pin.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/entity_path.h"
#include "game/full_player_retirement.h"
#include "game/npc_position_native.h"
#include "game/pause_native.h"
#include "game/trigger_policy.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
// DespawnPlayer: entity vtable DD6E70, its interface (DD6AD8) at +14; the interface's trigger 97FA0 posts 61 (despawn) to the
// player's Character entity and never reads its two arguments. 38BAF0 = entry 0 of the player list.
constexpr uint32_t kTrigger = 0x97FA0, kEntityVt = 0xDD6E70, kIfaceVt = 0xDD6AD8, kIface = 0x14;
constexpr uint32_t kFadeValue = 0x15D0970 + 0x1B48, kFadeTicket = 0x15D0970 + 0x1B5C;
constexpr uint32_t kFade = 0x15D0970 + 0x1B44;   // the screen fade: 0 clear, 1 black, 2 fading in, 3 fading out (spectate.cpp)
constexpr uint32_t kResolve = 0x5236A0, kAssign = 0x673C0, kManager = 0x134EF40, kCritical = 0x134EF48, kCharacterVt = 0xEF5D80, kServiceVt = 0xEB19F0;
using TriggerFn = bool(__thiscall*)(void*, void*, void*);
TriggerFn original = nullptr;
uintptr_t base = 0; bool attempted = false, installed = false;
std::atomic<bool> hold{false};
SRWLOCK lock = SRWLOCK_INIT; player_swap::Swap swap; player_swap::WorldWatch watch; player_swap::Blackout blackout; player_swap::StuckFade stuck; unsigned fadesEnded = 0; uint32_t pair[2]{};const char* reason = "idle";   // under lock
thread_local bool ours = false;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Copy(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
void ClearFade() { __try { *reinterpret_cast<volatile uint32_t*>(base + kFade) = 0; *reinterpret_cast<volatile float*>(base + kFadeValue) = 1.f; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
void Blacken() { __try { *reinterpret_cast<volatile float*>(base + kFadeValue) = 0.f; *reinterpret_cast<volatile uint32_t*>(base + kFade) = 1; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }
bool Loading() { return CheckpointRead().LoadInFlight(); }
bool __fastcall Trigger(void* self, void*, void* handle, void* message) {
    const auto entity = reinterpret_cast<uintptr_t>(self) - kIface;
    uint32_t key[2]{}; entity_path::Path path;
    const bool known = Word(entity) == base + kEntityVt && entity_path::Capture(entity, Read, path) && trigger_policy::PathPair(path.ids.data(), path.count, key);
    const bool loading = Loading(); bool held = false, first = false;
    {   Lock l;
        first = swap.state != player_swap::State::Held;
        held = swap.Trigger(hold.load() && known && !loading, ours, GetTickCount());
        if (known && (first || !held)) { pair[0] = key[0]; pair[1] = key[1]; }
        reason = held ? "waits_for_the_session" : "despawn_runs"; }
    if (held) {
        if (first) AIMP_WARN("player swap: the level replaces this player (DespawnPlayer %08X:%08X); held until the partner's copy is retired", key[0], key[1]);
        return true;
    }
    AIMP_INFO("player swap: the level replaces this player (DespawnPlayer %08X:%08X%s)", key[0], key[1], ours ? ", released" : "");
    if (!loading) if (const auto body = npc_position_native::NativePlayer(base, Read)) own_player::NoteReplaced(CharacterSpawnGeneration(), {body, Word(body + 0x50), Word(body + 0x7C8)});
    return original(self, handle, message);
}
// The own player, when each native owner names it (full_player_copy.cpp LocalChange pins the same ones).
uint32_t StandingPlayer() {
    const auto body = npc_position_native::NativePlayer(base, Read);
    if (!body || Word(body) != base + kCharacterVt || !Word(body + 0x50) || !(Word(body + 0x33C) & 0xFFFF) || !Word(body + 0x7C8)) return 0;
    const auto world = Word(base + 0x12F0C88), inventory = Word(world + 0x44), recognition = Word(body + 0x31C), service = Word(body + 0x3AD0), controller = Word(body + 0x1100);
    if (!inventory || Word(inventory + 0x3BC0) != body || !recognition || Word(recognition + 0x44) != Word(base + 0x1359B44) + 0x48) return 0;
    if (!service || Word(service) != base + kServiceVt || Word(service + 0x24) != body || !controller || Word(controller + 0x1528) != body) return 0;
    return body;
}
}
void PlayerSwapInstall(uintptr_t module) {
    if (attempted) return; attempted = true; base = module;
    const uint8_t code[] = {0x83, 0xEC, 0x10, 0x57, 0x8B, 0xF9, 0xE8};   // sub esp,10; push edi; mov edi,ecx; call 38BAF0
    uint8_t bytes[sizeof(code)]{}; int32_t rel = 0;
    const bool exact = Copy(base + kTrigger, bytes, sizeof(bytes)) && !std::memcmp(bytes, code, sizeof(code)) && Copy(base + kTrigger + 7, &rel, 4) &&
        kTrigger + 11 + rel == 0x38BAF0 && Word(base + kIfaceVt + 0x284) == base + kTrigger;
    installed = exact && HookFunction(reinterpret_cast<void*>(base + kTrigger), reinterpret_cast<void*>(&Trigger), reinterpret_cast<void**>(&original));
    AIMP_INFO("player swap: DespawnPlayer trigger hook (97FA0)=%d", int(installed));
}
void PlayerSwapPolicy(bool value) { hold = value; }
bool PlayerSwapHeld(uint32_t* heldMs) {
    Lock l; const bool held = swap.state == player_swap::State::Held;
    if (heldMs) *heldMs = held ? GetTickCount() - swap.since : 0; return held;
}
bool PlayerSwapRelease(const char* why) { Lock l; if (!swap.Release(GetTickCount())) return false; reason = why; return true; }
void PlayerSwapDiscard(const char* why) { { Lock l; if (!swap.Discard()) return; reason = why; blackout.Dropped(CharacterSpawnGeneration()); } AIMP_INFO("player swap: the held despawn is dropped: %s", why); }
bool PlayerSwapPair(uint32_t out[2]) { Lock l; out[0] = pair[0]; out[1] = pair[1]; return pair[0] && pair[1]; }
bool PlayerSwapFollow(const uint32_t key[2]) {
    if (!installed || !key[0] || !key[1]) return false;
    { Lock l; if (!swap.Follow(GetTickCount())) return false; pair[0] = key[0]; pair[1] = key[1]; reason = "follows_the_host"; blackout.Dropped(0); }
    Blacken();
    AIMP_INFO("player swap: the host's player was replaced and this one's script leaves it alone; the same DespawnPlayer %08X:%08X runs here", key[0], key[1]);
    return true;
}
uint32_t PlayerSwapFade() { return base ? Word(base + kFade) : 0; }
bool PlayerSwapEndFade(const char* why) {
    const auto state = PlayerSwapFade(); if (!state) return false;
    ClearFade(); { Lock l; ++fadesEnded; }
    AIMP_WARN("screen fade: a fade nobody drives any more is ended, the picture is clear again (state %u, ticket %08X, generation %u): %s", state, Word(base + kFadeTicket), CharacterSpawnGeneration(), why);
    return true;
}
void PlayerSwapWatchFade(bool here) { Lock l; blackout.Dropped(here ? 0 : CharacterSpawnGeneration()); }
bool PlayerSwapSettled() { Lock l; return swap.state == player_swap::State::Idle; }
bool PlayerSwapPlayerThere() { return base && npc_position_native::NativePlayer(base, Read) != 0; }
bool PlayerSwapOwnStands() { return base && StandingPlayer() != 0; }
bool PlayerSwapRuns() { Lock l; return swap.state == player_swap::State::Queued || swap.state == player_swap::State::Swapping; }
bool PlayerSwapStands() { Lock l; return swap.state == player_swap::State::Idle && swap.settled; }
bool PlayerSwapDark() {
    player_swap::FadeNow f; if (!base || !Read(base + kFade, &f.state) || !Copy(base + kFadeValue, &f.value, 4)) return false;
    return player_swap::Dark(f);
}
bool PlayerSwapBirth() {
    const bool loading = Loading(); const auto now = GetTickCount(); bool same = false, twice = false;
    {   Lock l; watch.Poll(loading);
        same = installed && swap.Birth(loading, now);
        twice = !same && installed && watch.Twice(now) && swap.Twice(now);
        if (!twice) watch.Player();                        // the second one of a load came with that load, too
        watch.Requested(now);
        if (same) reason = "new_player_requested"; if (twice) reason = "player_requested_twice"; }
    if (twice) AIMP_INFO("player swap: the level asked for its player a second time in the same load; the world is the same (generation %u)", CharacterSpawnGeneration());
    return same || twice;
}
void PlayerSwapWorldEnds() { Lock l; swap.WorldEnds(); watch.Asked(); }
bool PlayerSwapWorldLoaded() { const bool loading = Loading(); Lock l; watch.Poll(loading); return watch.loading || watch.byLoad; }
bool PlayerSwapSecondBody() { Lock l; return swap.state == player_swap::State::Swapping && swap.again; }
void PlayerSwapPhase(uintptr_t module, void* manager, unsigned mode) {
    if (!installed || module != base || mode == 1 || mode == 2) return;
    const bool loading = Loading(); const auto standing = StandingPlayer(); uint32_t key[2]{}; bool run = false, done = false, lost = false, twice = false;
    {   Lock l; watch.Poll(loading); const auto before = swap; swap.Step(standing, GetTickCount());
        twice = before.again; done = !before.settled && swap.settled; lost = swap.lost != before.lost;
        if (done) reason = "new_player_stands"; if (lost) reason = "no_new_player";
        run = swap.state == player_swap::State::Queued; key[0] = pair[0]; key[1] = pair[1]; }
    // The next copy is built beside the new player; the receipts of the retired one name the old.
    if (done && !twice && !FullPlayerRetirementAdoptPlayer(standing)) AIMP_WARN("player swap: the retired copy's receipt does not fit the new player; no copy can be built beside it");
    if (done) AIMP_INFO("player swap: the new player stands (body %08X, script pair %08X:%08X); the world goes on", standing, Word(standing + 0x54), Word(standing + 0x58));
    if (lost) AIMP_WARN("player swap: the level despawned its player and made no other one");
    bool light = false; { Lock l; light = blackout.Step(CharacterSpawnGeneration(), standing != 0, Word(base + kFade) != 0, GetTickCount()); }
    if (light) { ClearFade();
        AIMP_INFO("player swap: a fade that came with the host's image (or a dropped scene's) never ended here; the screen is cleared"); }
    // Anywhere and on either PC: a fade that nothing drives any more.
    player_swap::FadeNow fade; Read(base + kFade, &fade.state); Read(base + kFadeTicket, &fade.ticket); Copy(base + kFadeValue, &fade.value, 4);
    bool stands = false; { Lock l; stands = stuck.Step(fade, standing != 0 && !loading && !PauseNativeApplied(base), GetTickCount()); }
    if (stands) { char why[96]; std::snprintf(why, sizeof(why), "it stood still for %u ms at %.2f", player_swap::StuckFade::StandsMs, fade.value); PlayerSwapEndFade(why); }
    if (!run) return;
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kCritical); EnterCriticalSection(section);
    uintptr_t handle = 0; const uintptr_t empty = 0; bool ok = false;
    if (Word(base + kManager) == reinterpret_cast<uintptr_t>(manager)) {
        reinterpret_cast<Resolve>(base + kResolve)(manager, &handle, key); const uintptr_t entity = handle ? Word(handle + 12) : 0;
        if (entity && Word(entity) == base + kEntityVt && Word(entity + kIface) == base + kIfaceVt) {
            ours = true; ok = reinterpret_cast<TriggerFn>(base + kTrigger)(reinterpret_cast<void*>(entity + kIface), nullptr, nullptr); ours = false; }
        if (handle) reinterpret_cast<Assign>(base + kAssign)(&handle, &empty);
    }
    LeaveCriticalSection(section);
    if (!ok) { PlayerSwapDiscard("the DespawnPlayer entity is gone or has no player"); }
}
std::string PlayerSwapJson(const std::string& more) {
    Lock l; char out[420];
    std::snprintf(out, sizeof(out), "{\"installed\":%s,\"hold\":%s,\"state\":\"%s\",\"reason\":\"%s\",\"pair\":\"%08X:%08X\",\"holds\":%u,\"passes\":%u,\"births\":%u,"
        "\"discards\":%u,\"lost\":%u,\"twice\":%u,\"settled\":%s,\"fade\":%u,\"fadesEnded\":%u", installed ? "true" : "false", hold.load() ? "true" : "false", player_swap::Name(swap.state), reason, pair[0], pair[1],
        swap.holds, swap.passes, swap.births, swap.discards, swap.lost, swap.twice, swap.settled ? "true" : "false", base ? Word(base + kFade) : 0u, fadesEnded);
    return std::string(out) + more + "}";
}
}