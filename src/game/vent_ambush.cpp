#include "game/vent_ambush.h"
#include "game/beat_relay.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/full_player_traversal.h"
#include "game/nearer_player.h"
#include "game/npc_position_native.h"
#include "game/own_interaction.h"
#include "game/spectate_gate.h"
#include "net/ambush_wire.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace va = vent_ambush;
constexpr uint32_t kUpdate = 0xC1C0, kSpring = 0xBB40, kKill = 0xB8F0, kGoal = 0x2C5D70, kPost = 0x530640, kResolve = 0x5236A0, kRelease = 0x673C0;
constexpr uint32_t kAuthoredAction = 0xEADB58, kCharacterVt = 0xEF5D80;
constexpr uint32_t kReplicaWaitMs = 300;      // the friend's own part begins with its replica Alien's, or after this
constexpr uint32_t kOwnPartMs = 12000;        // the longest of the four animations is under 6 s
constexpr uint32_t kGoneMs = 3000;            // no update of its brain for so long: the Alien is gone
constexpr uint32_t kLetGoMs = 1500;           // the animation is over: the host's word that this player is down comes within the link's delay
uintptr_t image = 0; bool hooked = false;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
bool Copy(uintptr_t at, void* out, size_t n) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : 0; }

enum class Side : uint8_t { Off, Host, Client };
std::atomic<Side> side{Side::Off};
va::Host host; va::Friend mate; uint32_t generation = 0, heardAt = 0; uint64_t peer = 0; bool gone = false;       // under `lock`
struct Stats { uint32_t armed = 0, disarmed = 0, asks = 0, sprung = 0, refusedUnwarned = 0, refusedReplica = 0, kills = 0, swapped = 0, told = 0, answers = 0, heard = 0, rejected = 0, sendFailed = 0,
    begun = 0, ended = 0, unresolved = 0, parts = 0, partsRefused = 0, late = 0, outputsDropped = 0; const char* last = "idle"; } stats;
// What the managers said last, for the status: the test reads the Alien's own decision here.
struct Watch { uintptr_t alien = 0; uint32_t state = 0, killing = 0, at = 0; bool allowed = false, drool = false, preyIsCopy = false; va::Key node; float vent[3]{}, root[3]{}, ownM = -1, copyM = -1; uint32_t route = 0; } watch[va::kVents];
// The own player's part of a kill (friend).
struct Part { std::atomic<uint32_t> leaf{0}, parent{0}; const va::Variant* variant = nullptr; va::Vent vent; uint32_t due = 0, startedAt = 0, overAt = 0; bool waiting = false, playing = false; } part;
thread_local bool takesCopy = false;

bool Owned(uintptr_t body) { const auto profile = body ? Word(body + 0x64) : 0; return profile && Byte(profile + 0x1F) != 0; }
uintptr_t Own() { return npc_position_native::NativePlayer(image, Read); }
uintptr_t CopyBody() { FullPlayerNativeContext c; return FullPlayerCopyContext(c, false) ? c.body : 0; }
// A3D0, else 38BAF0: the player this Alien hunts; while it hunts nobody, the nearer one (nearer_player.h, the answer C1C0 itself gets at 00C296).
uintptr_t Prey(uintptr_t manager, uintptr_t alien, uintptr_t own) { const auto wanted = Word(Word(alien + 0x34A8) + 0x10); const auto body = wanted ? uintptr_t(Word(wanted + 0x42C)) : 0; return body && Word(body) == image + kCharacterVt ? body : own ? NearerPlayerIdle(manager, own) : 0; }
float Flat(const float* a, uintptr_t body) { float p[3]{}; if (!body || !Copy(body + 0x70, p, sizeof(p))) return -1; return std::sqrt((a[0] - p[0]) * (a[0] - p[0]) + (a[2] - p[2]) * (a[2] - p[2])); }
// Not one that lies on the floor already, stands up under protection, or is held by a grab.
bool Takes(uintptr_t body) { return body && Word(body) == image + kCharacterVt && (Word(body + 0x33C) & 0xFFFF) && !spectate_gate::Shielded(body) && !(Word(body + 0x294) >> 24); }

using UpdateFn = uint32_t(__thiscall*)(void*); UpdateFn updateOriginal = nullptr;
using SpringFn = uint32_t(__thiscall*)(void*, uintptr_t); SpringFn springOriginal = nullptr;
using KillFn = uint32_t(__thiscall*)(void*, const uint32_t*, uintptr_t); KillFn killOriginal = nullptr;

// A vent is chosen on the hunted player's way to the objective ([body+3500], updated by 321270 for every body). Only the tracker's marker sets where that
// way leads (431A80 -> 2C5D70), for this machine's own player: hunting the friend the Alien never chose a vent. Both have
// the same objective, so the friend's copy goes the host's way.
void Goal(uintptr_t own, uintptr_t copy) {
    const auto from = own ? uintptr_t(Word(own + 0x3500)) : 0, to = copy ? uintptr_t(Word(copy + 0x3500)) : 0; float at[3]{};
    if (!from || !to || from == to || Word(to + 8) != copy || !Byte(from + 0x455) || !Copy(from + 0xC, at, sizeof(at)) || !std::isfinite(at[0] + at[1] + at[2])) return;
    using GoalFn = void(__thiscall*)(void*, const float*); reinterpret_cast<GoalFn>(image + kGoal)(reinterpret_cast<void*>(to), at);
}
void NewWorld() {      // `lock` held
    const auto g = CharacterSpawnGeneration(); if (g == generation) return;
    generation = g; host.NewWorld(); mate.NewWorld(); for (auto& w : watch) w = {};
}
uint32_t __fastcall Update(void* self, void*) {
    if (side.load(std::memory_order_acquire) == Side::Host) if (const auto hunter = uintptr_t(Word(reinterpret_cast<uintptr_t>(self))); hunter && Owned(hunter)) {
        const auto own = Own(), copy = CopyBody(); if (copy && Prey(reinterpret_cast<uintptr_t>(self), hunter, own) == copy) Goal(own, copy); }
    const auto result = updateOriginal(self);
    if (side.load(std::memory_order_acquire) != Side::Host) return result;
    const auto manager = reinterpret_cast<uintptr_t>(self); const auto alien = uintptr_t(Word(manager));
    if (!alien || !Owned(alien)) return result;
    const auto now = GetTickCount(); const auto own = Own(), copy = CopyBody(), prey = Prey(manager, alien, own);
    Watch w; w.alien = alien; w.at = now; w.state = Word(manager + 0x28); w.killing = Word(manager + 0x1C); w.allowed = Byte(manager + 0x51) != 0; w.drool = Byte(manager + 0x50) != 0;
    w.preyIsCopy = copy && prey == copy; w.node = {Word(manager + 0x2C), Word(manager + 0x30)}; Copy(manager + 0x34, w.vent, sizeof(w.vent)); Copy(alien + 0x70, w.root, sizeof(w.root));
    if (const auto route = uintptr_t(Word(prey + 0x3500))) w.route = Word(route + 0x450);      // the way to the objective: without one no vent is chosen
    // No vent chosen: +34 was never written (after a load -431601888, 8.3e27, nan), and "inf" in the status made all of it unreadable.
    if (!w.node.leaf || !std::isfinite(w.vent[0] + w.vent[1] + w.vent[2])) { w.vent[0] = w.vent[1] = w.vent[2] = 0; w.ownM = w.copyM = -1; }
    else { w.ownM = Flat(w.vent, own); w.copyM = Flat(w.vent, copy); }
    const bool armed = va::Armed(w.state, w.drool) && !w.killing && va::VariantOf(w.node.leaf) && w.node;
    const va::Vent vent = armed ? va::Vent{w.node, {Word(alien + 0x54), Word(alien + 0x58)}} : va::Vent{};
    uintptr_t others[2]{}; bool changed, moved = false; va::Key was; static uint32_t said = 0;
    {
        Lock l; NewWorld();
        for (auto& row : watch) if (row.alien == alien || !row.alien) { was = row.node; moved = row.state != w.state || row.killing != w.killing || !(row.node == w.node); row = w; break; }
        changed = host.See(alien, vent, now);
        if (changed) ++(armed ? stats.armed : stats.disarmed);
        if (armed) {
            // Both, its prey too: for that one retail first wants a clear way of less than 4 m (+18), which stayed away with the prey right under the vent.
            if (own && host.Visible(w.node, now)) others[0] = own;
            if (copy && host.Warned(w.node, now)) others[1] = copy;
        }
    }
    if (changed) AIMP_INFO("vent ambush: the Alien %s the vent %08X:%08X at %.1f %.1f %.1f (it hunts %s)", armed ? "waits above" : "leaves", armed ? w.node.leaf : was.leaf, armed ? w.node.parent : was.parent,
        w.vent[0], w.vent[1], w.vent[2], w.preyIsCopy ? "the friend" : "the host");
    if (moved && ++said <= 200) AIMP_INFO("vent ambush: trap state %u kill %u node %08X:%08X, its prey %.1f m off", w.state, w.killing, w.node.leaf, w.node.parent, w.preyIsCopy ? w.copyM : w.ownM);
    for (const auto other : others) if (Takes(other) && !Word(manager + 0x1C)) { InterlockedIncrement(reinterpret_cast<volatile LONG*>(&stats.asks)); springOriginal(self, other); }
    return result;
}
// The one question that begins a kill: is this player under the vent? (retail: for its prey only)
uint32_t __fastcall Spring(void* self, void*, uintptr_t target) {
    const auto where = side.load(std::memory_order_acquire);
    if (where != Side::Off) {
        const auto manager = reinterpret_cast<uintptr_t>(self);
        if (!Owned(Word(manager))) { Lock l; ++stats.refusedReplica; stats.last = "the_host_decides"; return 0; }
        if (where == Side::Host) {
            if (spectate_gate::Shielded(target)) return 0;
            if (target && target == CopyBody()) {
                const va::Key node{Word(manager + 0x2C), Word(manager + 0x30)}; Lock l; NewWorld();
                if (!host.Warned(node, GetTickCount())) { ++stats.refusedUnwarned; stats.last = "not_warned_yet"; return 0; }
            }
        }
    }
    return springOriginal(self, target);
}
uint32_t __fastcall Kill(void* self, void*, const uint32_t* node, uintptr_t victim) {
    const auto where = side.load(std::memory_order_acquire);
    if (where == Side::Off) return killOriginal(self, node, victim);
    if (!Owned(Word(reinterpret_cast<uintptr_t>(self)))) { Lock l; ++stats.refusedReplica; return 0; }
    va::Key key; Copy(reinterpret_cast<uintptr_t>(node), &key, sizeof(key));
    const auto own = Own(), copy = CopyBody(); const auto* v = va::VariantOf(key.leaf);
    takesCopy = where == Side::Host && copy && victim == copy; const auto result = killOriginal(self, node, victim); takesCopy = false;
    if (where != Side::Host || !v || (victim != own && victim != copy)) return result;
    { Lock l; NewWorld(); host.Killed(key, victim == copy ? va::Victim::Client : va::Victim::Host, GetTickCount()); ++stats.kills; stats.last = victim == copy ? "took_the_friend" : "took_the_host"; }
    (victim == copy ? spectate_gate::copyTakenAt : spectate_gate::ownTakenAt) = GetTickCount() | 1;
    if (victim == own) FullPlayerTraversalTell(v->victim, key.parent);
    AIMP_INFO("vent ambush: the Alien takes the %s under %s %08X:%08X", victim == copy ? "friend" : "host", v->name, key.leaf, key.parent);
    return result;
}

uintptr_t EntityOf(void* manager, const va::Key& k) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    uintptr_t handle = 0; const uintptr_t empty = 0; reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, &k);
    const auto entity = handle ? uintptr_t(Word(handle + 0xC)) : 0; if (handle) reinterpret_cast<Assign>(image + kRelease)(&handle, &empty);
    return entity && Word(entity + 0xC) == k.leaf ? entity : 0;
}
// As the Alien's brain says it (A2D0, A310): from the Alien to the vent's node. Without a replica here the own player stands for it: nothing behind it asks who.
bool Post(void* manager, const va::Vent& vent, uint32_t event) {
    using EventFn = void(__thiscall*)(void*, const void*, const void*, uint32_t, uint32_t, uint32_t, double);
    if (!EntityOf(manager, vent.node)) return false;
    va::Key from = vent.alien; if (!EntityOf(manager, from)) { const auto own = Own(); if (!own) return false; from = {Word(own + 0x54), Word(own + 0x58)}; }
    reinterpret_cast<EventFn>(image + kPost)(manager, &vent.node, &from, event, 0, 0, 0.0); return true;
}
bool ReplicaPlays(void* manager, const va::Key& alien) {
    const auto entity = EntityOf(manager, alien); const auto body = entity ? uintptr_t(Word(entity + 0xE4)) : 0;
    return body && Word(body) == image + kCharacterVt && Word(Word(body + 0x36C)) == image + kAuthoredAction;
}
void PartEnds(void* manager, const char* why) {
    FullPlayerTraversalTaken(true);
    if (part.variant && part.variant->interaction) BeatRelayCallPin(manager, part.variant->interaction, part.vent.node.parent, own_interaction::kStop);
    AIMP_INFO("vent ambush: the own player's part is over (%s)", why);
    part.leaf = 0; part.parent = 0; part.variant = nullptr; part.waiting = part.playing = false;
}
void PartStep(void* manager, uint32_t now) {      // CATHODE section held
    if (!part.variant) return;
    const auto own = Own();
    if (part.waiting) {
        if (!ReplicaPlays(manager, part.vent.alien) && int32_t(now - part.due) < 0) return;
        part.waiting = false; part.leaf = part.variant->victim; part.parent = part.vent.node.parent;       // before the start: no output of it may count
        Post(manager, part.vent, va::kAnimStarted);                                                        // the drool ends, the vent's Interaction takes the controls
        const char* why = own && !spectate_gate::Shielded(own) ? FullPlayerTraversalTake(manager, part.variant->victim, part.vent.node.parent) : "own_player_is_down";
        { Lock l; ++(why ? stats.partsRefused : stats.parts); stats.last = why ? why : "own_part_plays"; }
        AIMP_INFO("vent ambush: the Alien takes this player under %s %08X: %s", part.variant->name, part.vent.node.parent, why ? why : "its part begins");
        if (why) { PartEnds(manager, why); return; }
        part.playing = true; part.startedAt = now; part.overAt = 0; spectate_gate::ownTakenAt = now | 1; return;
    }
    const bool plays = part.playing && FullPlayerTraversalTaken(false);
    const bool down = own && spectate_gate::downed.load(std::memory_order_relaxed) == own;
    if (plays && !down && now - part.startedAt < kOwnPartMs) return;
    if (down && plays && now - part.startedAt < kOwnPartMs) return;       // it is told that it is down a moment before its own animation ends
    if (!part.overAt) part.overAt = now ? now : 1;
    if (down) PartEnds(manager, "down");
    else if (now - part.overAt >= kLetGoMs) PartEnds(manager, "never_told_down");
}
}  // namespace

void VentAmbushInstall(uintptr_t base) {
    if (hooked || !base || !Config::Get().ventAmbush) return;
    image = base; uint8_t b[12]{};
    // push esi; mov esi,ecx; mov ecx,[esi+10]; push edi; test ecx,ecx | sub esp,0C; push esi; mov esi,[esp+14]; push edi; mov edi,ecx | push ebp; mov ebp,esp; and esp,-10; mov eax,fs:[0]
    static const uint8_t update[] = {0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x10, 0x57, 0x85, 0xC9}, spring[] = {0x83, 0xEC, 0x0C, 0x56, 0x8B, 0x74, 0x24, 0x14, 0x57, 0x8B, 0xF9}, kill[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x64, 0xA1},
        goal[] = {0x80, 0xB9, 0x55, 0x04, 0x00, 0x00, 0x00, 0x8B, 0x54, 0x24, 0x04};      // cmp byte [ecx+455],0; mov edx,[esp+4]
    const auto is = [&](uint32_t at, const uint8_t* want, size_t n) { return Copy(base + at, b, n) && !std::memcmp(b, want, n); };
    if (!is(kUpdate, update, sizeof(update)) || !is(kSpring, spring, sizeof(spring)) || !is(kKill, kill, sizeof(kill)) || !is(kGoal, goal, sizeof(goal))) { AIMP_WARN("vent ambush: another game version, off"); return; }
    const FunctionHook hooks[] = {
        {reinterpret_cast<void*>(base + kUpdate), reinterpret_cast<void*>(&Update), reinterpret_cast<void**>(&updateOriginal)},
        {reinterpret_cast<void*>(base + kSpring), reinterpret_cast<void*>(&Spring), reinterpret_cast<void**>(&springOriginal)},
        {reinterpret_cast<void*>(base + kKill), reinterpret_cast<void*>(&Kill), reinterpret_cast<void**>(&killOriginal)}};
    hooked = HookFunctionBatch(hooks, std::size(hooks));
    LARGE_INTEGER c{}; QueryPerformanceCounter(&c); host.stream = (uint32_t(c.QuadPart) ^ GetCurrentProcessId() << 16) | 1u;
    AIMP_INFO("vent ambush: the Alien's trap manager (C1C0, BB40, B8F0) hooks=%d", hooked);
}
void VentAmbushReset() { Lock l; side = Side::Off; peer = 0; host.Partner(); mate.Silent(); gone = true; }
void VentAmbushTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay) {
    if (!hooked) return;
    const auto self = SteamTransport::Get().SelfSteamId(); const auto now = GetTickCount(); uint8_t bytes[va::kTellBytes]; unsigned size = 0; uint64_t to = 0;
    {
        Lock l; uint64_t with = 0; auto where = Side::Off;
        if (authority && self && gameplay && Config::Get().ventAmbush) {
            if (authority != self) { where = Side::Client; with = authority; }
            else for (unsigned i = 0; i < count && !with; ++i) if (admitted && admitted[i] && admitted[i] != self) { where = Side::Host; with = admitted[i]; }
        }
        if (where != side.load() || with != peer) { host.Partner(); mate.Silent(); if (where != Side::Client) gone = true; peer = with; side.store(where, std::memory_order_release); }
        if (where == Side::Off) return;
        NewWorld(); to = with;
        if (where == Side::Host) for (auto& w : watch) if (w.alien && now - w.at > kGoneMs) { if (host.See(w.alien, {}, now)) ++stats.disarmed; w = {}; }      // it left the world
        if (where == Side::Host) { va::Tell t; if (host.Next(now, t)) size = va::Encode(t, bytes, sizeof(bytes)); }
        else { va::Answer a; if (mate.Next(now, a)) size = va::Encode(a, bytes, sizeof(bytes)); }
    }
    if (!size) return;
    const bool ok = SteamTransport::Get().Send(to, bytes, size, P2PSend::Reliable); Lock l; ++(ok ? stats.told : stats.sendFailed);
}
bool VentAmbushReceive(uint64_t sender, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != va::Magic) return false;
    const auto now = GetTickCount(); Lock l; const auto where = side.load();
    if (where == Side::Off || sender != peer) { ++stats.rejected; return true; }
    if (where == Side::Host) { va::Answer a; if (va::Decode(data, size, a) && host.Hear(a, now)) ++stats.answers; else ++stats.rejected; }
    else { va::Tell t; if (va::Decode(data, size, t) && mate.Hear(t)) { ++stats.heard; heardAt = now; } else ++stats.rejected; }
    return true;
}
void VentAmbushPhase(uintptr_t base, void* manager, unsigned mode) {
    if (!hooked || mode == 1 || mode == 2 || !base) return;
    { Lock l; if (side.load() != Side::Client && !gone && !part.variant) return; }
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
    if (Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager)) {
        const auto now = GetTickCount(); const auto before = generation; { Lock l; NewWorld(); gone = false; }
        if (before != generation && part.variant) { part.leaf = 0; part.parent = 0; part.variant = nullptr; part.waiting = part.playing = false; FullPlayerTraversalTaken(true); }
        va::Kill kill; bool due = false, stale = false; va::Vent vent;
        { Lock l; const auto serial = mate.playedKill; due = mate.KillDue(heardAt, now, kill); stale = !due && serial != mate.playedKill; if (stale) ++stats.late;
          if (due) { vent.node = kill.node; for (const auto& r : mate.rows) if (r.on && r.vent.node == kill.node) vent = r.vent; for (unsigned i = 0; i < mate.last.count; ++i) if (mate.last.vents[i].node == kill.node) vent = mate.last.vents[i]; } }
        if (due && kill.victim == va::Victim::Host) spectate_gate::copyTakenAt = now | 1;
        if (due && kill.victim == va::Victim::Client && !part.variant) { part.variant = va::VariantOf(kill.node.leaf); part.vent = vent; part.due = now + kReplicaWaitMs; part.waiting = true; }
        for (unsigned i = 0; i < va::kVents; ++i) { va::Vent v; { Lock l; if (!mate.Stop(v)) break; ++stats.ended; } Post(manager, v, va::kDroolStop); AIMP_INFO("vent ambush: the vent %08X:%08X is quiet again", v.node.leaf, v.node.parent); }
        for (unsigned i = 0; i < va::kVents; ++i) {
            va::Vent v; unsigned row = 0; { Lock l; if (!mate.Start(v, row)) break; }
            const bool ok = Post(manager, v, va::kDroolStart); Lock l; if (!ok) { ++stats.unresolved; stats.last = "vent_not_here"; break; }
            mate.Started(row, v, now); ++stats.begun; AIMP_INFO("vent ambush: the Alien waits above the vent %08X:%08X; it drools here too", v.node.leaf, v.node.parent);
        }
        PartStep(manager, now);
    }
    LeaveCriticalSection(section);
}
bool VentAmbushOutput(uintptr_t entity) {
    const auto leaf = part.leaf.load(std::memory_order_acquire); if (!leaf || !entity || Word(entity + 0xC) != leaf) return false;
    uint32_t pair[2]{}; using Pair = uint32_t*(__thiscall*)(void*, uint32_t*);
    __try { reinterpret_cast<Pair>(image + 0x4C3360)(reinterpret_cast<void*>(entity), pair); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    if (pair[1] != part.parent.load()) return false;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&stats.outputsDropped)); return true;
}
uint32_t VentAmbushEvent(const uint32_t* target, uint32_t type) {
    if (!takesCopy || type != va::kAnimStarted || !target || !va::VariantOf(Word(reinterpret_cast<uintptr_t>(target)))) return type;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&stats.swapped)); return va::kDroolStop;
}
std::string VentAmbushJson() {
    Lock l; const auto now = GetTickCount(); const auto where = side.load(); char row[560];
    std::snprintf(row, sizeof(row), "{\"enabled\":%s,\"hooked\":%s,\"side\":\"%s\",\"last\":\"%s\",\"aliens\":[", Config::Get().ventAmbush ? "true" : "false", hooked ? "true" : "false",
        where == Side::Host ? "host" : where == Side::Client ? "client" : "off", stats.last);
    const auto num = [](float v) { return v == v && v < 1e9f && v > -1e9f ? v : -1.0f; };   // a distance not measured yet is no number: it broke status.json
    std::string out = row; bool first = true;
    for (const auto& w : watch) if (w.alien) {
        std::snprintf(row, sizeof(row), "%s{\"state\":%u,\"killing\":%u,\"allowed\":%s,\"drool\":%s,\"prey\":\"%s\",\"node\":\"%08X:%08X\",\"vent\":[%.2f,%.2f,%.2f],\"root\":[%.2f,%.2f,%.2f],\"ownM\":%.2f,\"copyM\":%.2f,\"route\":%u,\"warned\":%s,\"ageMs\":%u}", first ? "" : ",",
            w.state, w.killing, w.allowed ? "true" : "false", w.drool ? "true" : "false", w.preyIsCopy ? "friend" : "host", w.node.leaf, w.node.parent, num(w.vent[0]), num(w.vent[1]), num(w.vent[2]), num(w.root[0]), num(w.root[1]), num(w.root[2]), num(w.ownM), num(w.copyM), w.route,
            host.Warned(w.node, now) ? "true" : "false", now - w.at);
        out += row; first = false; }
    out += "],\"shown\":["; first = true;
    for (const auto& r : mate.rows) if (r.on) { std::snprintf(row, sizeof(row), "%s{\"node\":\"%08X:%08X\",\"ms\":%u}", first ? "" : ",", r.vent.node.leaf, r.vent.node.parent, now - r.since); out += row; first = false; }
    std::snprintf(row, sizeof(row), "],\"part\":{\"playing\":%s,\"parent\":\"%08X\"},\"counters\":{\"armed\":%u,\"disarmed\":%u,\"asks\":%u,\"kills\":%u,\"refusedUnwarned\":%u,\"refusedReplica\":%u,\"swapped\":%u,\"told\":%u,\"answers\":%u,\"heard\":%u,"
        "\"rejected\":%u,\"sendFailed\":%u,\"begun\":%u,\"ended\":%u,\"unresolved\":%u,\"parts\":%u,\"partsRefused\":%u,\"late\":%u,\"outputsDropped\":%u}}",
        part.playing ? "true" : "false", part.parent.load(), stats.armed, stats.disarmed, stats.asks, stats.kills, stats.refusedUnwarned, stats.refusedReplica, stats.swapped, stats.told, stats.answers, stats.heard, stats.rejected, stats.sendFailed,
        stats.begun, stats.ended, stats.unresolved, stats.parts, stats.partsRefused, stats.late, stats.outputsDropped);
    return out + row;
}
}  // namespace aimp
