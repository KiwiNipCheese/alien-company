#include "game/npc_weapon_relay.h"

#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include "game/npc_position_native.h"
#include "game/npc_replica_native.h"
#include "net/session_timeouts.h"

#include <windows.h>
#include <cstdio>
#include <cstring>

// Contract: npc_weapon_relay.h. Wire and pure policy: net/npc_weapon_wire.h.

namespace aimp {
namespace {
namespace nw = npc_weapon;
namespace ne = native_event;

// --- retail AI.exe (sha256 DDE66521...), RVAs ---------------------------------
constexpr uintptr_t kFireRva = 0x384850;          // thiscall(item, HITD*, count), RET 8: the 0x100014 post
constexpr uintptr_t kPostRva = 0x530640;          // thiscall(manager, &pair, &pair, type, bytes, data, double)
constexpr uintptr_t kDrawRva = 0x3D5C90;          // fastcall(controller): draw the current slot
constexpr uintptr_t kHolsterRva = 0x3C3980;       // fastcall(controller): holster
constexpr uintptr_t kOnFiredRva = 0x4C9BF0;       // on_fired_success helper: thiscall(entity, a, b, double), RET 10
constexpr uintptr_t kOnImpactRva = 0x4C9C80;      // on_impact helper, same shape
constexpr uintptr_t kManagerRva = 0x134EF40, kSectionRva = 0x134EF48;
constexpr uintptr_t kCharacterVtable = 0xEF5D80, kCharacterTable = 0x1307A48;
constexpr uintptr_t kAimedWeaponVtable = 0xE23C80;   // slot +40 = 14A240 (the 0x14 handler)
constexpr uint32_t kController = 0x1100, kSlot = 0x150C, kDrawn = 0x1510, kItemPair = 0x14, kItemOwner = 0x28;

using FireFn = void(__thiscall*)(void*, const void*, uint32_t);
using PostFn = void(__thiscall*)(void*, const uint32_t*, const uint32_t*, uint32_t, uint32_t, const void*, double);
using ControllerFn = void(__fastcall*)(void*);
using OutputFn = void(__thiscall*)(void*, uint32_t, uint32_t, double);

uintptr_t g_base = 0;
bool g_attempted = false, g_fireHook = false, g_censusHook = false, g_signatures = false;
FireFn g_fireOriginal = nullptr;
OutputFn g_firedOriginal = nullptr, g_impactOriginal = nullptr;

SRWLOCK g_lock = SRWLOCK_INIT;
NpcWeaponRole g_role = NpcWeaponRole::None;
ne::Players g_players;
uint32_t g_generation = 0;

constexpr unsigned kOut = 32, kIn = 32, kPosts = 8, kApplyPerPass = 4, kEntities = 8, kRecent = 8;
NpcWeaponOut g_out[kOut];
unsigned g_outHead = 0, g_outCount = 0;
struct In { nw::Shot shot; uint32_t receivedAt = 0, generation = 0; };
In g_in[kIn];
unsigned g_inHead = 0, g_inCount = 0;
struct Desired { ne::Pair shooter; uint8_t slot = 0xFF, drawn = 0; bool pending = false; uint32_t lastTry = 0; };
Desired g_desired[nw::MaxStates];

// Host frame pass: last drawn states sent.
nw::State g_sentStates[nw::MaxStates];
uint8_t g_sentCount = 0;
uint32_t g_lastStatePoll = 0, g_lastStateSend = 0;

enum Skip : unsigned {
    kNotSimulated, kBadCount, kBadRecord, kQueueFull,                          // host
    kStale, kGeneration, kShooterUnresolved, kShooterOwned, kWeaponUnresolved, // client
    kNoManager, kPostFault, kInQueueFull, kRoleNone, kSkipCount
};
const char* const kSkipNames[kSkipCount] = {"not_simulated_here", "bad_count", "bad_record", "queue_full",
    "stale", "generation_changed", "shooter_unresolved", "shooter_locally_owned", "weapon_unresolved",
    "no_cathode_manager", "post_faulted", "in_queue_full", "role_none"};
struct Stats {
    // host
    uint32_t fireCalls = 0, captured = 0, sentShots = 0, sentStates = 0, sendFailures = 0, playerShots = 0, records = 0;
    // client
    uint32_t received = 0, statesReceived = 0, applied = 0, appliedRecords = 0, unmappedHits = 0, weaponRemapped = 0;
    uint32_t draws = 0, holsters = 0, slotMismatch = 0, drawFaults = 0, heldForClock = 0, lastLagMs = 0, maxLagMs = 0;
    uint32_t skips[kSkipCount] = {};
    uint8_t lastRecord[nw::kRecordBytes] = {};
    ne::Pair lastShooter, lastWeapon;
    uint32_t lastCount = 0, lastPostEntity = 0;
} g_stats;
// Twin census: on_fired_success / on_impact calls per AIMED_WEAPON entity.
struct EntityCount { uint32_t entity = 0, fired = 0, impacts = 0, id = 0, vtable = 0; ne::Pair weapon; bool replica = false; };
EntityCount g_entities[kEntities];
uint32_t g_firedTotal = 0, g_impactTotal = 0, g_replicaFired = 0, g_replicaImpacts = 0;
struct Applied { ne::Pair weapon; uint32_t entity = 0; };
Applied g_replicaWeapons[kRecent];
unsigned g_replicaNext = 0;

uint8_t g_posts[kPosts][nw::kMaxRecords * nw::kRecordBytes];
unsigned g_postNext = 0;

bool Copy(uintptr_t at, void* out, size_t n)
{
    if (!at) return false;
    __try { memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : 0; }
bool ReadFn(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
bool Match(uintptr_t rva, const uint8_t* bytes, size_t n)
{
    uint8_t got[16] = {};
    return n <= sizeof(got) && Copy(g_base + rva, got, n) && !memcmp(got, bytes, n);
}
void Count(Skip s) { ++g_stats.skips[s]; }   // caller holds g_lock

// A Character by script pair among the 18 native slots.
uintptr_t BodyByPair(const ne::Pair& pair)
{
    for (unsigned i = 0; i < 18; ++i) {
        const uint32_t body = Word(g_base + kCharacterTable + i * 0xB0);
        if (body && Word(body) == g_base + kCharacterVtable && Word(body + 0x54) == pair.leaf && Word(body + 0x58) == pair.parent) return body;
    }
    return 0;
}

// What both players' weapons fired on this machine, by weapon slot (twin scenarios weapon_*): shots, their records, the ones
// that hit a character, the damage in them (HITD +4E, u16), when the running burst began and ended (300 ms without a shot ends one).
struct PlayerShots { uint32_t shots = 0, records = 0, onCharacters = 0, damage = 0, bursts = 0, burstAt = 0, lastAt = 0, burstShots = 0; ne::Pair lastHit; };
PlayerShots g_player[2][7];   // [0] this machine's own player, [1] the partner's copy
void CountPlayerShot(bool copy, unsigned slot, const void* records, uint32_t count)   // caller holds g_lock
{
    if (slot >= 7) return;
    auto& p = g_player[copy][slot];
    const uint32_t now = GetTickCount();
    if (!p.shots || now - p.lastAt > 300) { ++p.bursts; p.burstAt = now; p.burstShots = 0; }
    ++p.shots; ++p.burstShots; p.lastAt = now;
    for (uint32_t i = 0; i < count && i < nw::kMaxRecords; ++i) {
        uint8_t r[nw::kRecordBytes];
        if (!Copy(reinterpret_cast<uintptr_t>(records) + i * nw::kRecordBytes, r, sizeof(r))) return;
        ++p.records;
        const ne::Pair hit = ne::ReadPair(r + nw::kRecHit);
        if (hit.Valid()) p.lastHit = hit;
        if (!hit.Valid() || !BodyByPair(hit)) continue;
        uint16_t damage = 0; memcpy(&damage, r + 0x4E, 2);
        ++p.onCharacters; p.damage += damage;
    }
}

// --- host ---------------------------------------------------------------------
void Capture(uintptr_t item, const void* records, uint32_t count)
{
    const uint32_t owner = Word(item + kItemOwner);
    if (!owner || Word(owner) != g_base + kCharacterVtable) return;
    const uint32_t spec = Word(owner + 0x64);
    if (!spec) return;
    AcquireSRWLockExclusive(&g_lock);
    const bool host = g_role == NpcWeaponRole::Host;
    const ne::Players players = g_players;
    ++g_stats.fireCalls;
    bool burst = false, copy = false;
    if (Byte(spec + 0x1C)) {   // players present their own shots on both machines
        ++g_stats.playerShots;
        // The first shot of a burst goes into both logs: how late the partner's copy fires is read from them (tools/latency_table.py).
        static uint32_t firedAt[2]{}; static bool fired[2]{};
        copy = players.copy.Valid() && Word(owner + 0x54) == players.copy.leaf && Word(owner + 0x58) == players.copy.parent;
        const uint32_t at = GetTickCount();
        burst = !fired[copy] || at - firedAt[copy] > 300; fired[copy] = true; firedAt[copy] = at;
        if (twin::Active()) CountPlayerShot(players.copy.Valid() && Word(owner + 0x54) == players.copy.leaf && Word(owner + 0x58) == players.copy.parent,
                                            Word(item + 0x48), records, count);
    }
    ReleaseSRWLockExclusive(&g_lock);
    if (burst) AIMP_INFO("player shot: %s, weapon slot %u", copy ? "the partner's copy" : "own", Word(item + 0x48));
    if (!host || Byte(spec + 0x1C)) return;
    NpcWeaponOut out;
    out.kind = nw::Kind::Shot;
    Skip skip = kSkipCount;
    if (Byte(spec + 0x1F) != 1) skip = kNotSimulated;
    else if (!count || count > nw::kMaxRecords) skip = kBadCount;
    else if (!Copy(reinterpret_cast<uintptr_t>(records), out.shot.records, count * nw::kRecordBytes)) skip = kBadRecord;
    else {
        out.shot.count = uint8_t(count);
        out.shot.shooter = {Word(owner + 0x54), Word(owner + 0x58)};
        out.shot.weapon = {Word(item + kItemPair), Word(item + kItemPair + 4)};
        out.shot.hostTick = GetTickCount();
        nw::TagRoles(out.shot, players);
        if (!nw::ValidShot(out.shot)) skip = kBadRecord;
    }
    out.capturedAt = GetTickCount();
    AcquireSRWLockExclusive(&g_lock);
    if (skip == kSkipCount && g_outCount == kOut) skip = kQueueFull;
    if (skip != kSkipCount) Count(skip);
    else {
        g_out[(g_outHead + g_outCount++) % kOut] = out;
        ++g_stats.captured; g_stats.records += count;
        memcpy(g_stats.lastRecord, out.shot.records, nw::kRecordBytes);
        g_stats.lastShooter = out.shot.shooter; g_stats.lastWeapon = out.shot.weapon; g_stats.lastCount = count;
    }
    const uint32_t n = g_stats.captured;
    ReleaseSRWLockExclusive(&g_lock);
    if (skip == kSkipCount && (n <= 10 || n % 100 == 0))
        AIMP_INFO("npc weapons: host shot #%u by %08X:%08X weapon %08X:%08X records %u (hit %08X:%08X role %s)", n,
                  out.shot.shooter.leaf, out.shot.shooter.parent, out.shot.weapon.leaf, out.shot.weapon.parent, count,
                  ne::ReadPair(out.shot.records + nw::kRecHit).leaf, ne::ReadPair(out.shot.records + nw::kRecHit).parent,
                  ne::RoleName(out.shot.roles[0]));
}

void __fastcall Fire(void* item, void*, const void* records, uint32_t count)
{
    g_fireOriginal(item, records, count);
    Capture(reinterpret_cast<uintptr_t>(item), records, count);
}

// Frame pass: drawn state of every armed human this process simulates.
void HostStates(uint32_t now)
{
    if (now - g_lastStatePoll < 250) return;
    g_lastStatePoll = now;
    NpcWeaponOut out;
    out.kind = nw::Kind::States;
    for (unsigned i = 0; i < 18 && out.states < nw::MaxStates; ++i) {
        const uint32_t body = Word(g_base + kCharacterTable + i * 0xB0);
        if (!body || Word(body) != g_base + kCharacterVtable) continue;
        const uint32_t spec = Word(body + 0x64), kind = spec ? Word(spec + 4) : 0;
        if (!spec || kind < 3 || kind > 9 || Byte(spec + 0x1C) || Byte(spec + 0x1F) != 1) continue;
        const uint32_t controller = Word(body + kController), slot = controller ? Word(controller + kSlot) : 0xFF;
        if (!controller || slot > 10 || !Word(controller + slot * 4)) continue;
        nw::State& s = out.state[out.states++];
        s.shooter = {Word(body + 0x54), Word(body + 0x58)};
        s.slot = uint8_t(slot); s.drawn = Byte(controller + kDrawn) ? 1 : 0;
    }
    if (!out.states) return;
    const bool changed = out.states != g_sentCount || memcmp(out.state, g_sentStates, sizeof(nw::State) * out.states);
    if (!changed && now - g_lastStateSend < 2000) return;
    out.capturedAt = now;
    AcquireSRWLockExclusive(&g_lock);
    if (g_role == NpcWeaponRole::Host && g_outCount < kOut) {
        g_out[(g_outHead + g_outCount++) % kOut] = out;
        memcpy(g_sentStates, out.state, sizeof(nw::State) * out.states); g_sentCount = out.states; g_lastStateSend = now;
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// --- client -------------------------------------------------------------------
struct Section {
    CRITICAL_SECTION* section = nullptr;
    Section()
    {
        const auto manager = Word(g_base + kManagerRva);
        if (!manager) return;
        auto* candidate = reinterpret_cast<CRITICAL_SECTION*>(g_base + kSectionRva);
        EnterCriticalSection(candidate);
        if (Word(g_base + kManagerRva) != manager) { LeaveCriticalSection(candidate); return; }
        section = candidate;
    }
    ~Section() { if (section) LeaveCriticalSection(section); }
};
bool CallPost(uint32_t manager, const uint32_t* pair, uint32_t bytes, const void* data)
{
    __try { reinterpret_cast<PostFn>(g_base + kPostRva)(reinterpret_cast<void*>(uintptr_t(manager)), pair, pair, nw::kFiredEvent, bytes, data, 0.0); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallController(uintptr_t rva, uint32_t controller)
{
    __try { reinterpret_cast<ControllerFn>(g_base + rva)(reinterpret_cast<void*>(uintptr_t(controller))); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The replica's weapon item for the host's weapon pair: exact pair on any slot,
// else the item of its current slot (the client's own script gave it).
uint32_t ReplicaWeapon(uint32_t body, const ne::Pair& wire, ne::Pair& pair, bool& remapped)
{
    const uint32_t controller = Word(body + kController);
    remapped = false;
    if (!controller) return 0;
    for (uint32_t slot = 0; slot <= 10; ++slot) {
        const uint32_t item = Word(controller + slot * 4);
        if (item && Word(item + kItemOwner) == body && Word(item + kItemPair) == wire.leaf && Word(item + kItemPair + 4) == wire.parent) {
            pair = wire; return item;
        }
    }
    const uint32_t slot = Word(controller + kSlot), item = slot <= 10 ? Word(controller + slot * 4) : 0;
    if (!item || Word(item + kItemOwner) != body) return 0;
    pair = {Word(item + kItemPair), Word(item + kItemPair + 4)};
    if (!pair.Valid()) return 0;
    remapped = true;
    return item;
}

// The CATHODE entity of a script pair: the same logical lookup as
// npc_position_native::Bind (instance table [1354678] keyed by the pair's
// parent -> composite -> the unique child whose id (+C) is the leaf), without
// Bind's Character vtable requirement. Census evidence only.
uint32_t g_lastEntityVtable = 0;
uint32_t ResolveEntity(const ne::Pair& pair)
{
    const uint32_t owner = Word(g_base + 0x1354678), container = owner ? Word(owner) : 0;
    const uint32_t count = container ? Word(container + 8) : 0, array = container ? Word(container + 12) : 0;
    if (!count || count > 500000 || !array) return 0;
    uint32_t lo = 0, hi = count;
    while (lo < hi) { const uint32_t mid = (lo + hi) / 2; if (Word(array + mid * 8 + 4) < pair.parent) lo = mid + 1; else hi = mid; }
    if (lo == count || Word(array + lo * 8 + 4) != pair.parent) return 0;
    const uint32_t allocation = Word(array + lo * 8), composite = allocation ? Word(allocation + 12) : 0;
    const uint32_t children = composite ? Word(composite + 0x2C) : 0, n = children ? Word(children + 8) : 0, items = children ? Word(children + 12) : 0;
    if (!items || n > npc_position_native::kMaxChildren) return 0;
    uint32_t selected = 0;
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t ref = Word(items + i * 4), entity = ref ? Word(ref + 12) : 0;
        if (entity && Word(entity + 12) == pair.leaf) { if (selected) return 0; selected = entity; }
    }
    if (selected) g_lastEntityVtable = Word(selected) - uint32_t(g_base);
    return selected;
}

// Presentation clock of the replica with this body id (host sample ticks).
bool PresentationTick(uint32_t id, uint32_t& tick)
{
    const NpcReplicaNativeSnapshot s = NpcReplicaNativeRead();
    for (const auto& r : s.rows)
        if (r.active && r.id == id && r.presentationTimeMs) { tick = r.presentationTimeMs; return true; }
    return false;
}

void ApplyShot(In& in, const ne::Players& players, uint32_t now)
{
    Skip skip = kSkipCount;
    const uint32_t body = in.generation == CharacterSpawnGeneration() ? uint32_t(BodyByPair(in.shot.shooter)) : 0;
    const uint32_t spec = body ? Word(body + 0x64) : 0;
    ne::Pair weapon;
    bool remapped = false;
    uint32_t unmapped = 0, entity = 0;
    if (in.generation != CharacterSpawnGeneration()) skip = kGeneration;
    else if (!body || !spec) skip = kShooterUnresolved;
    else if (Byte(spec + 0x1F)) skip = kShooterOwned;
    else if (!ReplicaWeapon(body, in.shot.weapon, weapon, remapped)) skip = kWeaponUnresolved;
    else {
        unmapped = nw::Remap(in.shot, weapon, players);
        const uint32_t manager = Word(g_base + kManagerRva);
        uint8_t* data = g_posts[g_postNext];
        g_postNext = (g_postNext + 1) % kPosts;
        memcpy(data, in.shot.records, in.shot.count * nw::kRecordBytes);
        const uint32_t pair[2] = {weapon.leaf, weapon.parent};
        Section section;
        if (!manager || !section.section) skip = kNoManager;
        else if (!CallPost(manager, pair, in.shot.count * nw::kRecordBytes, data)) skip = kPostFault;
        if (skip == kSkipCount && g_censusHook) entity = ResolveEntity(weapon);
    }
    AcquireSRWLockExclusive(&g_lock);
    if (skip != kSkipCount) Count(skip);
    else {
        ++g_stats.applied; g_stats.appliedRecords += in.shot.count; g_stats.unmappedHits += unmapped;
        if (remapped) ++g_stats.weaponRemapped;
        g_stats.lastLagMs = now - in.receivedAt;
        if (g_stats.lastLagMs > g_stats.maxLagMs) g_stats.maxLagMs = g_stats.lastLagMs;
        g_stats.lastShooter = in.shot.shooter; g_stats.lastWeapon = weapon; g_stats.lastCount = in.shot.count;
        g_stats.lastPostEntity = entity;
        memcpy(g_stats.lastRecord, in.shot.records, nw::kRecordBytes);
        bool known = false;
        for (const auto& a : g_replicaWeapons) if (a.weapon == weapon && a.entity == entity) known = true;
        if (!known) { g_replicaWeapons[g_replicaNext] = {weapon, entity}; g_replicaNext = (g_replicaNext + 1) % kRecent; }
    }
    const uint32_t n = skip == kSkipCount ? g_stats.applied : g_stats.skips[skip];
    ReleaseSRWLockExclusive(&g_lock);
    if (n <= 10 || n % 100 == 0)
        AIMP_INFO("npc weapons: client shot by %08X:%08X (body %08X) -> %s weapon %08X:%08X%s entity %08X records %u unmapped %u",
                  in.shot.shooter.leaf, in.shot.shooter.parent, body, skip == kSkipCount ? "posted 0x100014" : kSkipNames[skip],
                  weapon.leaf, weapon.parent, remapped ? " (current slot)" : "", entity, in.shot.count, unmapped);
}

void ClientStates(uint32_t now)
{
    Desired due[nw::MaxStates];
    unsigned count = 0;
    AcquireSRWLockExclusive(&g_lock);
    for (auto& d : g_desired)
        if (d.pending && now - d.lastTry >= 1000) { d.lastTry = now; d.pending = false; due[count++] = d; }
    ReleaseSRWLockExclusive(&g_lock);
    for (unsigned i = 0; i < count; ++i) {
        const Desired& d = due[i];
        const uint32_t body = uint32_t(BodyByPair(d.shooter)), spec = body ? Word(body + 0x64) : 0;
        if (!body || !spec || Byte(spec + 0x1F)) continue;   // not (yet) a passive replica here
        const uint32_t controller = Word(body + kController);
        if (!controller) continue;
        const uint32_t slot = Word(controller + kSlot);
        bool mismatch = false, ok = true, changed = false;
        if (slot != d.slot) mismatch = true;
        else if ((Byte(controller + kDrawn) ? 1 : 0) != d.drawn && Word(controller + slot * 4)) {
            Section section;
            ok = section.section && CallController(d.drawn ? kDrawRva : kHolsterRva, controller);
            changed = true;
        }
        AcquireSRWLockExclusive(&g_lock);
        if (mismatch) ++g_stats.slotMismatch;
        if (changed && !ok) ++g_stats.drawFaults;
        if (changed && ok) { if (d.drawn) ++g_stats.draws; else ++g_stats.holsters; }
        ReleaseSRWLockExclusive(&g_lock);
        if (changed)
            AIMP_INFO("npc weapons: replica %08X:%08X %s slot %u -> %s", d.shooter.leaf, d.shooter.parent,
                      d.drawn ? "draw" : "holster", d.slot, ok ? "done" : "faulted");
    }
}

// --- twin census ----------------------------------------------------------------
void Census(void* entity, bool fired)
{
    const uint32_t e = uint32_t(reinterpret_cast<uintptr_t>(entity));
    const uint32_t id = Word(e + 12), vtable = Word(e) - uint32_t(g_base);
    AcquireSRWLockExclusive(&g_lock);
    (fired ? g_firedTotal : g_impactTotal)++;
    bool replica = false;
    // The output helpers run on the AIMED_WEAPON's event-handler base, entity+14 (vtable E23A40; the entity's own is E23DD8).
    for (const auto& a : g_replicaWeapons) if (a.entity && (a.entity == e || a.entity + 0x14 == e)) replica = true;
    if (replica) (fired ? g_replicaFired : g_replicaImpacts)++;
    EntityCount* slot = nullptr;
    for (auto& c : g_entities) if (c.entity == e) slot = &c;
    if (!slot) for (auto& c : g_entities) if (!c.entity) { slot = &c; c.entity = e; c.id = id; c.vtable = vtable; break; }
    if (slot) { (fired ? slot->fired : slot->impacts)++; slot->replica = replica; }
    ReleaseSRWLockExclusive(&g_lock);
}
void __fastcall OnFired(void* entity, void*, uint32_t a, uint32_t b, double c)
{
    Census(entity, true);
    g_firedOriginal(entity, a, b, c);
}
void __fastcall OnImpact(void* entity, void*, uint32_t a, uint32_t b, double c)
{
    Census(entity, false);
    g_impactOriginal(entity, a, b, c);
}

} // namespace

void NpcWeaponRelayInstall()
{
    if (g_attempted) return;
    g_attempted = true;
    g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 384850: xorps xmm0,xmm0; push ebx; mov ebx,[esp+0C]; ... 384871 mov ecx,[134EF40]; push 100014h.
    const uint8_t fire[] = {0x0F, 0x57, 0xC0, 0x53, 0x8B, 0x5C, 0x24, 0x0C};
    const uint8_t fireEvent[] = {0x68, 0x14, 0x00, 0x10, 0x00};
    const uint8_t post[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF};
    // 4C9BF0/4C9C80: push ebp; mov ebp,esp; fld qword [ebp+10]; ... push <pin>; ... ret 10.
    const uint8_t output[] = {0x55, 0x8B, 0xEC, 0xDD, 0x45, 0x10};
    const bool fireShape = Match(kFireRva, fire, sizeof(fire)) && Match(0x384877, fireEvent, sizeof(fireEvent)) &&
                           Word(g_base + 0x384873) == g_base + kManagerRva;
    const bool drawShape = Word(g_base + kAimedWeaponVtable + 0x40) == g_base + 0x14A240;
    // 530640 may already carry alien_replica_owner.cpp's detour (a JMP): accept its retail prologue or a hook.
    const bool postShape = Match(kPostRva, post, sizeof(post)) || Byte(g_base + kPostRva) == 0xE9;
    g_signatures = fireShape && postShape && drawShape;
    if (g_signatures && Config::Get().weaponRelay)
        g_fireHook = HookFunction(reinterpret_cast<void*>(g_base + kFireRva), reinterpret_cast<void*>(&Fire), reinterpret_cast<void**>(&g_fireOriginal));
    // Census (twin only): the on_fired_success / on_impact pins (globals VA 17513F8 / 1751404 = RVA 13513F8 / 1351404).
    if (g_signatures && twin::Active() && Match(kOnFiredRva, output, sizeof(output)) && Match(kOnImpactRva, output, sizeof(output)) &&
        Word(g_base + 0x4C9C04) == g_base + 0x13513F8 && Word(g_base + 0x4C9C94) == g_base + 0x1351404)
        g_censusHook = HookFunction(reinterpret_cast<void*>(g_base + kOnFiredRva), reinterpret_cast<void*>(&OnFired), reinterpret_cast<void**>(&g_firedOriginal)) &&
                       HookFunction(reinterpret_cast<void*>(g_base + kOnImpactRva), reinterpret_cast<void*>(&OnImpact), reinterpret_cast<void**>(&g_impactOriginal));
    AIMP_INFO("npc weapons: signatures=%d fire384850=%d census4C9BF0/4C9C80=%d weapon_relay=%d", g_signatures, g_fireHook, g_censusHook,
              Config::Get().weaponRelay);
}

void NpcWeaponRelayConfigure(NpcWeaponRole role)
{
    if (!g_base) g_base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!g_signatures || !Config::Get().weaponRelay) role = NpcWeaponRole::None;
    ne::Players players;
    uint32_t generation = 0;
    if (role != NpcWeaponRole::None) {
        generation = CharacterSpawnGeneration();
        const uintptr_t local = npc_position_native::NativePlayer(g_base, ReadFn);
        if (local && Word(local) == g_base + kCharacterVtable) players.local = {Word(local + 0x54), Word(local + 0x58)};
        FullPlayerNativeContext copy;
        if (FullPlayerCopyContext(copy, false) && copy.generation == generation)
            players.copy = {Word(copy.body + 0x54), Word(copy.body + 0x58)};
    }
    AcquireSRWLockExclusive(&g_lock);
    if (role != g_role || role == NpcWeaponRole::None) {
        g_outHead = g_outCount = 0; g_inHead = g_inCount = 0;
        for (auto& d : g_desired) d = Desired{};
        g_sentCount = 0; g_lastStateSend = 0;
    }
    g_role = role; g_players = players; g_generation = generation;
    ReleaseSRWLockExclusive(&g_lock);
}

bool NpcWeaponRelayTake(NpcWeaponOut& out)
{
    AcquireSRWLockExclusive(&g_lock);
    const bool any = g_outCount != 0;
    if (any) { out = g_out[g_outHead]; g_outHead = (g_outHead + 1) % kOut; --g_outCount; }
    ReleaseSRWLockExclusive(&g_lock);
    return any;
}

void NpcWeaponRelaySent(bool ok, nw::Kind kind)
{
    AcquireSRWLockExclusive(&g_lock);
    if (!ok) ++g_stats.sendFailures;
    else if (kind == nw::Kind::Shot) ++g_stats.sentShots;
    else ++g_stats.sentStates;
    ReleaseSRWLockExclusive(&g_lock);
}

bool NpcWeaponRelaySubmit(const nw::Packet& packet, uint32_t receivedAt)
{
    AcquireSRWLockExclusive(&g_lock);
    bool ok = g_role == NpcWeaponRole::Client;
    if (!ok) Count(kRoleNone);
    else if (packet.kind == nw::Kind::Shot) {
        ++g_stats.received;
        if (g_inCount == kIn) { Count(kInQueueFull); ok = false; }
        else {
            In& in = g_in[(g_inHead + g_inCount++) % kIn];
            in.shot = packet.shot; in.receivedAt = receivedAt; in.generation = g_generation;
        }
    } else {
        ++g_stats.statesReceived;
        for (unsigned i = 0; i < packet.states; ++i) {
            const nw::State& s = packet.state[i];
            Desired* slot = nullptr;
            for (auto& d : g_desired) if (d.shooter == s.shooter) slot = &d;
            if (!slot) for (auto& d : g_desired) if (!d.shooter.Valid()) { slot = &d; break; }
            if (!slot) continue;
            // Re-checked against the replica on every receipt (changes, and every 2 s).
            slot->shooter = s.shooter; slot->slot = s.slot; slot->drawn = s.drawn; slot->pending = true;
        }
    }
    ReleaseSRWLockExclusive(&g_lock);
    return ok;
}

void NpcWeaponRelayTriggerPhase(uintptr_t, void*, unsigned mode)
{
    if (mode == 1 || mode == 2) return;
    AcquireSRWLockShared(&g_lock);
    const NpcWeaponRole role = g_role;
    const ne::Players players = g_players;
    const unsigned pending = g_inCount;
    ReleaseSRWLockShared(&g_lock);
    const uint32_t now = GetTickCount();
    if (role == NpcWeaponRole::Host) { HostStates(now); return; }
    if (role != NpcWeaponRole::Client) return;
    ClientStates(now);
    if (!pending) return;
    for (unsigned n = 0; n < kApplyPerPass; ++n) {
        In in;
        AcquireSRWLockExclusive(&g_lock);
        const bool any = g_inCount != 0;
        if (any) in = g_in[g_inHead];
        ReleaseSRWLockExclusive(&g_lock);
        if (!any) return;
        const uint32_t body = uint32_t(BodyByPair(in.shot.shooter));
        uint32_t tick = 0;
        const bool clock = body && PresentationTick(Word(body + 0x50), tick);
        const nw::Release due = nw::Due(now, in.receivedAt, in.shot.age, in.shot.hostTick, clock, tick, session_timeouts::kOrderedEventMaxAgeMs);
        if (due == nw::Release::Wait) {
            AcquireSRWLockExclusive(&g_lock); ++g_stats.heldForClock; ReleaseSRWLockExclusive(&g_lock);
            return;
        }
        AcquireSRWLockExclusive(&g_lock);
        g_inHead = (g_inHead + 1) % kIn; --g_inCount;
        if (due == nw::Release::Stale) Count(kStale);
        ReleaseSRWLockExclusive(&g_lock);
        if (due == nw::Release::Now) ApplyShot(in, players, now);
    }
}

std::string NpcWeaponRelayJson()
{
    AcquireSRWLockShared(&g_lock);
    const Stats s = g_stats;
    const NpcWeaponRole role = g_role;
    const unsigned out = g_outCount, in = g_inCount;
    EntityCount entities[kEntities];
    memcpy(entities, g_entities, sizeof(entities));
    const uint32_t fired = g_firedTotal, impacts = g_impactTotal, replicaFired = g_replicaFired, replicaImpacts = g_replicaImpacts;
    Applied weapons[kRecent];
    memcpy(weapons, g_replicaWeapons, sizeof(weapons));
    PlayerShots shots[2][7];
    memcpy(shots, g_player, sizeof(shots));
    ReleaseSRWLockShared(&g_lock);
    char hex[nw::kRecordBytes * 2 + 1] = {};
    for (unsigned i = 0; i < nw::kRecordBytes; ++i) snprintf(hex + i * 2, 3, "%02X", s.lastRecord[i]);
    char head[1400];
    snprintf(head, sizeof(head),
        "{\"role\":\"%s\",\"hooks\":{\"signatures\":%s,\"fire\":%s,\"census\":%s},"
        "\"host\":{\"fireCalls\":%u,\"playerShots\":%u,\"captured\":%u,\"records\":%u,\"sentShots\":%u,\"sentStates\":%u,\"sendFailures\":%u,\"pending\":%u},"
        "\"client\":{\"received\":%u,\"statesReceived\":%u,\"applied\":%u,\"appliedRecords\":%u,\"unmappedHits\":%u,\"weaponRemapped\":%u,"
        "\"draws\":%u,\"holsters\":%u,\"slotMismatch\":%u,\"drawFaults\":%u,\"heldForClock\":%u,\"lastLagMs\":%u,\"maxLagMs\":%u,\"pending\":%u},"
        "\"last\":{\"shooter\":\"%08X:%08X\",\"weapon\":\"%08X:%08X\",\"records\":%u,\"entity\":\"%08X\",\"entityVtable\":\"%06X\",\"record\":\"%s\"},"
        "\"census\":{\"fired\":%u,\"impacts\":%u,\"replicaFired\":%u,\"replicaImpacts\":%u,\"entities\":[",
        role == NpcWeaponRole::Host ? "host" : role == NpcWeaponRole::Client ? "client" : "none",
        g_signatures ? "true" : "false", g_fireHook ? "true" : "false", g_censusHook ? "true" : "false",
        s.fireCalls, s.playerShots, s.captured, s.records, s.sentShots, s.sentStates, s.sendFailures, out,
        s.received, s.statesReceived, s.applied, s.appliedRecords, s.unmappedHits, s.weaponRemapped,
        s.draws, s.holsters, s.slotMismatch, s.drawFaults, s.heldForClock, s.lastLagMs, s.maxLagMs, in,
        s.lastShooter.leaf, s.lastShooter.parent, s.lastWeapon.leaf, s.lastWeapon.parent, s.lastCount, s.lastPostEntity, g_lastEntityVtable, hex,
        fired, impacts, replicaFired, replicaImpacts);
    std::string json = head;
    bool first = true;
    for (const auto& e : entities) {
        if (!e.entity) continue;
        char row[160];
        snprintf(row, sizeof(row), "%s{\"entity\":\"%08X\",\"id\":\"%08X\",\"vtable\":\"%06X\",\"fired\":%u,\"impacts\":%u,\"replica\":%s}", first ? "" : ",", e.entity,
                 e.id, e.vtable, e.fired, e.impacts, e.replica ? "true" : "false");
        json += row; first = false;
    }
    json += "],\"replicaWeapons\":[";
    first = true;
    for (const auto& w : weapons) {
        if (!w.weapon.Valid()) continue;
        char row[80];
        snprintf(row, sizeof(row), "%s{\"pair\":\"%08X:%08X\",\"entity\":\"%08X\"}", first ? "" : ",", w.weapon.leaf, w.weapon.parent, w.entity);
        json += row; first = false;
    }
    json += "]},\"players\":{";
    const uint32_t now = GetTickCount();
    for (unsigned who = 0; who < 2; ++who) {
        json += who ? ",\"copy\":{" : "\"local\":{";
        first = true;
        for (unsigned slot = 0; slot < 7; ++slot) {
            const auto& p = shots[who][slot];
            if (!p.shots) continue;
            char row[256];
            snprintf(row, sizeof(row), "%s\"%u\":{\"shots\":%u,\"records\":%u,\"onCharacters\":%u,\"damage\":%u,\"bursts\":%u,\"burstShots\":%u,\"burstMs\":%u,\"ageMs\":%u,\"lastHit\":\"%08X:%08X\"}",
                     first ? "" : ",", slot, p.shots, p.records, p.onCharacters, p.damage, p.bursts, p.burstShots, p.lastAt - p.burstAt, now - p.lastAt, p.lastHit.leaf, p.lastHit.parent);
            json += row; first = false;
        }
        json += "}";
    }
    json += "},\"skips\":{";
    first = true;
    for (unsigned i = 0; i < kSkipCount; ++i) {
        if (!s.skips[i]) continue;
        char row[64];
        snprintf(row, sizeof(row), "%s\"%s\":%u", first ? "" : ",", kSkipNames[i], s.skips[i]);
        json += row; first = false;
    }
    return json + "}}";
}

} // namespace aimp
