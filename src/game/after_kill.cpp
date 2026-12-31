#include "game/after_kill.h"
#include "game/after_kill_policy.h"
#include "game/active_level.h"
#include "game/beat_relay.h"
#include "game/character_spawn.h"
#include "game/entity_path.h"
#include "game/npc_position_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/spectate_gate.h"
#include "game/trigger_policy.h"
#include "game/world_animation.h"
#include "core/code_signature.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin_fault.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace ak = after_kill;
// 4540B0: thiscall(sound system, group, state), RET 8: the one way of a script or the music's own code to a global state. [12B1758] the sound system.
constexpr uintptr_t kSetState = 0x4540B0, kSystem = 0x12B1758, kManager = 0x134EF40, kCathode = 0x134EF48, kResolve = 0x5236A0, kAssignHandle = 0x673C0;
using SetStateFn = void(__thiscall*)(void*, uint32_t, uint32_t); SetStateFn originalSetState = nullptr;
uintptr_t image = 0; bool attempted = false;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
ak::Sounds sounds; bool ownKill = false;                       // under `lock`
ak::Quiet soundQuiet, blurQuiet; ak::StationUses uses; ak::StationPause pauses;   // frame pass; uses, pauses: CATHODE lock
uint32_t world = 0, nextLook = 0, nextStations = 0;
struct { uint32_t events = 0, lastEvent = 0, setBack = 0, atOnce = 0, unblurred = 0, sensor = 0, freed = 0, shortened = 0, lastStation = 0, stationsWaiting = 0, blur = 0, looks = 0; bool sensorRuns = false; } stats;
thread_local bool ours = false;

bool Copy(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; Copy(at, &v, 4); return v; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; Copy(at, &v, 1); return v; }
bool Enabled() { return image && Config::Get().afterKill; }

void SetState(uint32_t group, uint32_t state) {
    auto* self = reinterpret_cast<void*>(uintptr_t(Word(image + kSystem))); if (!self || !state) return;
    ours = true; __try { (originalSetState ? originalSetState : reinterpret_cast<SetStateFn>(image + kSetState))(self, group, state); } __except (EXCEPTION_EXECUTE_HANDLER) {} ours = false;
}
void __fastcall SetStateHook(void* self, void*, uint32_t group, uint32_t state) {
    if (!ours && (group == ak::kMixGroup || group == ak::kMusicGroup)) { Lock l; sounds.Set(group, state); }
    originalSetState(self, group, state);
}
ak::Own OwnPlayer() {
    ak::Own o; const auto body = npc_position_native::NativePlayer(image, Read); if (!body) return o;
    o.dead = !(Word(body + 0x33C) & 0xFFFF);
    const auto action = Word(body + 0x36C), vt = action ? Word(action) - uint32_t(image) : 0u;
    o.held = Byte(body + 0x297) || vt == 0xEAE690 || vt == 0xEAE278 || vt == 0xEADE68 || PlayerHidingKillNativeOwnsVictim(body) ||
        world_animation::PlaysScriptKill(body, [](uintptr_t at) { return Word(at); });
    o.away = spectate_gate::viewAway.load(std::memory_order_relaxed);
    return o;
}
void CleanSounds(bool own, const char* when) {
    ak::Sounds::Back b; { Lock l; if (!sounds.Dirty()) return; b = sounds.Clean(own); ownKill = false; ++stats.setBack; }
    SetState(ak::kMixGroup, b.mix); SetState(ak::kMusicGroup, b.music);
    AIMP_INFO("after a kill: the sound is given back (%s): mix %08X, music %08X", when, b.mix, b.music);
}
// The state word of an entity (+4), 0: not there. CATHODE lock held.
uint32_t State(void* manager, uint32_t leaf, uint32_t parent) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    const uint32_t pair[2] = {leaf, parent}; const uintptr_t empty = 0; uintptr_t handle = 0; uint32_t state = 0;
    reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, pair);
    const auto entity = handle ? Word(handle + 0xC) : 0; if (entity && Word(entity + 0xC) == leaf) state = Word(entity + 4);
    if (handle) reinterpret_cast<Assign>(image + kAssignHandle)(&handle, &empty);
    return state;
}
void Blur(void* manager, bool shows, uint32_t now) {
    uint32_t running = 0; for (unsigned i = 0; i < 4; ++i) if (State(manager, ak::kDepths[i], ak::kBlurParent) & ak::kRunning) running |= 1u << i;
    const auto sensor = State(manager, ak::kSensor, ak::kBlurParent); const bool off = sensor && !(sensor & ak::kRunning);
    { Lock l; stats.blur = running; stats.sensorRuns = (sensor & ak::kRunning) != 0; ++stats.looks; }
    if (!blurQuiet.Step(shows, running || off, now)) return;
    unsigned refused = 0; const char* why = nullptr;
    if (running) for (const auto& p : ak::kUnblur) if (const char* r = BeatRelayCallPin(manager, p.leaf, ak::kBlurParent, p.pin)) { ++refused; why = r; }
    if (off) if (const char* r = BeatRelayCallPin(manager, ak::kSensor, ak::kBlurParent, ak::kPinStart)) { ++refused; why = r; }
    { Lock l; stats.unblurred += running != 0; stats.sensor += off; }
    AIMP_INFO("after a kill: the blur of the kill is taken away (depths %X, sensor off %d): %u refused%s%s", running, off, refused, why ? ", " : "", why ? why : "");
}
void Stations(void* manager, uint32_t now) {
    const auto* here = [] { for (const auto& s : after_kill_catalog::kStations) if (!std::strcmp(s.level, active_level::Current().manifest ? active_level::Current().manifest->level : "")) return &s;
        return static_cast<const after_kill_catalog::Stations*>(nullptr); }();
    unsigned waiting = 0;
    for (unsigned i = 0; here && i < here->count; ++i) {
        const auto station = here->instance[i]; const bool runs = (State(manager, ak::kRestoreTimer, station) & ak::kRunning) != 0; waiting += runs;
        const bool used = uses.Has(station); const auto ran = pauses.Ran(i, runs, now);
        if (!ak::FreeStation(runs, used, ran, unsigned(Config::Get().stationPauseS)) || twin::Has(twin::Fault::StationLoad)) continue;
        const char* why = BeatRelayCallPin(manager, ak::kRestoreTimer, station, ak::kPinAbort);
        { Lock l; ++(used ? stats.shortened : stats.freed); stats.lastStation = station; }
        if (used) { AIMP_INFO("save station %08X: free again %u ms after this player's use, not after 90 s (%s)", station, ran, why ? why : "its own way out"); continue; }
        AIMP_INFO("after a load: save station %08X would stay red for the pause of a use before it: free again (%s)", station, why ? why : "its own way out");
    }
    Lock l; stats.stationsWaiting = waiting;
}
}

void AfterKillInstall(uintptr_t base) {
    if (attempted || !base) return; attempted = true; image = base;
    // push ebp; mov ebp,esp; push ebx; mov ebx,[ebp+8]; push esi; mov esi,ecx; cmp byte [esi+E5],0
    const uint8_t code[] = {0x55, 0x8B, 0xEC, 0x53, 0x8B, 0x5D, 0x08, 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0xE5, 0, 0, 0}; uint8_t bytes[sizeof(code)]{};
    const bool known = Copy(base + kSetState, bytes, sizeof(bytes)) && code_signature::MatchesHere(bytes, code, sizeof(code), base + kSetState);
    const bool hooked = known && HookFunction(reinterpret_cast<void*>(base + kSetState), reinterpret_cast<void*>(&SetStateHook), reinterpret_cast<void**>(&originalSetState));
    if (!hooked) { image = 0; AIMP_WARN("after a kill: the sound state call is not the retail code; nothing is cleaned"); return; }
    AIMP_INFO("after a kill: sound states 4540B0 hooked, [net] after_kill=%d", Config::Get().afterKill);
}
void AfterKillPosted(uint32_t event) {
    const auto* e = image ? ak::Find(event) : nullptr; if (!e) return;
    bool kill, dirty; { Lock l; kill = sounds.Event(*e); dirty = sounds.Dirty(); if (kill) { ++stats.events; stats.lastEvent = event; } }
    if (!kill || !dirty) return;
    const auto own = OwnPlayer(); const bool shows = ak::KillShows(own);
    { Lock l; ownKill = ownKill || shows; }
    AIMP_INFO("after a kill: sound event %08X sets mix %08X, music %08X (this player's own kill: %d, dead %d)", event, e->mix, e->music, shows, own.dead);
    // Somebody else's kill: its scream and bite go on in the sound this player had.
    if (!shows && Enabled()) { { Lock l; ++stats.atOnce; } CleanSounds(false, "another player's kill, at once"); }
}
void AfterKillOutput(uintptr_t entity, uint32_t key) {
    if (key != ak::kUsed || !image || !entity || Word(entity + 0xC) != ak::kStationUse) return;
    entity_path::Path path; uint32_t pair[2]{};
    if (entity_path::Capture(entity, Read, path) && trigger_policy::PathPair(path.ids.data(), path.count, pair)) uses.Add(pair[1]);
}
bool AfterKillLoses(uintptr_t entity) {        // twin only: the timer of a station somebody used here says nothing any more
    return uses.count && entity && Word(entity + 0xC) == ak::kRestoreTimer && twin::Has(twin::Fault::StationTimer);
}
void AfterKillPhase(uintptr_t base, void* manager, unsigned mode) {
    if (!image || base != image || mode == 1 || mode == 2 || !manager) return;
    const auto now = GetTickCount(); if (nextLook && int32_t(now - nextLook) < 0) return; nextLook = (now + 100) | 1;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kCathode); EnterCriticalSection(section);
    if (Word(base + kManager) == uint32_t(reinterpret_cast<uintptr_t>(manager)) && npc_position_native::NativePlayer(image, Read)) {
        if (world != CharacterSpawnGeneration()) { world = CharacterSpawnGeneration(); uses.Clear(); pauses.Clear(); nextStations = 0; Lock l; sounds.NewWorld(); }
        const auto own = OwnPlayer(); const bool shows = ak::KillShows(own); bool dirty, mine; { Lock l; dirty = sounds.Dirty(); mine = ownKill; }
        if (Enabled()) {
            if (soundQuiet.Step(shows, dirty, now)) CleanSounds(mine, mine ? "this player's own kill is over" : "nobody's kill is shown here");
            Blur(manager, shows, now);
            if (!nextStations || int32_t(now - nextStations) >= 0) { nextStations = (now + 1000) | 1; Stations(manager, now); }
        }
    }
    LeaveCriticalSection(section);
}
std::string AfterKillJson() {
    char out[640]; Lock l;
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"enabled\":%s,\"looks\":%u,\"blur\":%u,\"sensorRuns\":%s,\"unblurred\":%u,\"sensorStarts\":%u,\"sound\":{\"mix\":\"%08X\",\"music\":\"%08X\",\"killMix\":%s,\"killMusic\":%s,"
        "\"events\":%u,\"lastEvent\":\"%08X\",\"setBack\":%u,\"atOnce\":%u},\"stations\":{\"freed\":%u,\"shortened\":%u,\"last\":\"%08X\",\"waiting\":%u}}",
        Enabled() ? "true" : "false", stats.looks, stats.blur, stats.sensorRuns ? "true" : "false", stats.unblurred, stats.sensor, sounds.mix, sounds.music, sounds.mixKill ? "true" : "false",
        sounds.musicKill ? "true" : "false", stats.events, stats.lastEvent, stats.setBack, stats.atOnce, stats.freed, stats.shortened, stats.lastStation, stats.stationsWaiting);
    return out;
}
}