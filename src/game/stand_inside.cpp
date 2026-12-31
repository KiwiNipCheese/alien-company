#include "game/stand_inside.h"
#include "game/stand_inside_policy.h"
#include "game/join_arrival.h"
#include "game/character_spawn.h"
#include "game/active_level.h"
#include "game/door_catalog.h"
#include "game/door_operation.h"
#include "game/door_trace.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace si = stand_inside;
struct Seen { si::Lock lock; bool shut = false, placed = false; join_arrival::Vec at; };
Seen seen[si::kDoors]; join_arrival::Vec lastLocked{}; unsigned doors = 0, turn = 0; uint32_t generation = 0; const char* level = nullptr;
si::Flood flood; uint32_t began = 0; double workMs = 0; bool forLost = false;
struct Lost { bool valid = false, inside = false; float place[3]{}; uint32_t at = 0, generation = 0; } lost;
SRWLOCK lock = SRWLOCK_INIT; std::atomic<uint32_t> asked{0}, yes{0};
bool Matrix(uintptr_t base, uintptr_t entity, float out[12]) {
    using M = float*(__thiscall*)(void*, float*);
    __try { reinterpret_cast<M>(base + 0x4C2900)(reinterpret_cast<void*>(entity), out); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
void Look(uintptr_t base, unsigned i) {
    const auto paths = door_catalog::Paths(); if (i >= doors) return;
    DoorPathSnapshot s; auto& d = seen[i]; bool open = false, locked = false;
    if (!DoorPathRead(paths[i], s) || !DoorDesiredState(s.flags, open, locked)) return;
    if (float m[12]{}; Matrix(base, s.entity, m)) { d.at = {m[3], m[7], m[11]}; d.placed = join_arrival::Finite(d.at); }
    if (d.lock.Step(locked, GetTickCount())) { lastLocked = d.at; AIMP_INFO("stand inside: door %u at %.1f,%.1f,%.1f is locked now", i, d.at.x, d.at.y, d.at.z); }
    d.shut = !open; }
void Fresh(uintptr_t base) {
    const auto g = CharacterSpawnGeneration(); const char* l = active_level::Manifest().level; const auto n = door_catalog::Paths().count;
    if (g == generation && l == level && doors == (n > si::kDoors ? si::kDoors : n)) return;
    generation = g; level = l; doors = n > si::kDoors ? si::kDoors : n; turn = 0; for (auto& d : seen) d = {};
    flood.End(si::Way::None, "none"); began = 0; AcquireSRWLockExclusive(&lock); if (lost.generation != g) lost = {}; ReleaseSRWLockExclusive(&lock); (void)base; }
void Ask(uintptr_t base, const float fell[3], const float partner[3]) {
    for (unsigned i = 0; i < doors; ++i) Look(base, i);
    static si::Door list[si::kDoors]; for (unsigned i = 0; i < doors; ++i) { const auto& d = seen[i]; list[i] = {d.at, d.lock.known && d.placed, d.shut, d.lock.locked, d.lock.since}; }
    began = GetTickCount(); workMs = 0; ++asked;
    if (!JoinArrivalFloorReady(base)) { flood.End(si::Way::Undecided, "no_navmesh"); return; }
    flood.Begin({fell[0], fell[1], fell[2]}, {partner[0], partner[1], partner[2]}, list, doors, [](join_arrival::Vec p, join_arrival::Vec e, join_arrival::Vec& o) { return JoinArrivalFloor(p, e, o); }); }
void Go(uintptr_t base) {
    if (flood.way != si::Way::Looking) return;
    // One that has been told to get up counts as up for 8 s (spectate_policy.h Ledger::AboutUp): the answer has to come long before.
    if (GetTickCount() - began > si::kLookMs) { flood.End(si::Way::Undecided, "took_too_long"); return; }
    if (!JoinArrivalFloorReady(base)) return;
    LARGE_INTEGER q0, q, hz; QueryPerformanceFrequency(&hz); QueryPerformanceCounter(&q0); double ms = 0;      // 3 ms of a frame at most
    do { flood.Step([](join_arrival::Vec p, join_arrival::Vec e, join_arrival::Vec& o) { return JoinArrivalFloor(p, e, o); }, 100);
        QueryPerformanceCounter(&q); ms = double(q.QuadPart - q0.QuadPart) * 1000.0 / double(hz.QuadPart); } while (flood.way == si::Way::Looking && ms < 3.0);
    workMs += ms;
    if (flood.way != si::Way::Looking)
        AIMP_INFO("stand inside: from %.1f,%.1f,%.1f to %.1f,%.1f,%.1f: %s (%s, door %d), %u places, %u questions, %u ms (%.1f ms of work)", flood.cells[0].x, flood.cells[0].y, flood.cells[0].z,
            flood.to.x, flood.to.y, flood.to.z, si::Name(flood.way), flood.reason, flood.door, flood.count, flood.probes, unsigned(GetTickCount() - began), workMs);
    if (flood.way == si::Way::Shut) ++yes; }
}

void StandInsideWatch(uintptr_t base, void*) {
    if (!Config::Get().standUpInside || !base) return;
    Fresh(base); if (!doors) return;
    for (unsigned n = 0; n < 4; ++n) { Look(base, turn); turn = (turn + 1) % doors; } }
StandInside StandInsideAsk(uintptr_t base, void*, const float fell[3], const float partner[3]) {
    if (!Config::Get().standUpInside || !base) return StandInside::No;
    Fresh(base); if (flood.way == si::Way::None || forLost) { forLost = false; Ask(base, fell, partner); }
    Go(base);
    if (flood.way == si::Way::Looking) return StandInside::Looking;
    if (flood.way != si::Way::Shut) return StandInside::No;
    return StandInside::Yes; }
void StandInsideForget() { if (!forLost) { flood.End(si::Way::None, "none"); began = 0; } }
void StandInsideLost(uintptr_t base, void*, const float* place, const float own[3]) {
    if (!Config::Get().standUpInside || !base) return;
    Fresh(base); AcquireSRWLockExclusive(&lock); Lost l = lost; ReleaseSRWLockExclusive(&lock); const auto now = GetTickCount();
    if (!place) { if (l.valid) { AcquireSRWLockExclusive(&lock); lost = {}; ReleaseSRWLockExclusive(&lock); if (forLost) { forLost = false; flood.End(si::Way::None, "none"); } } return; }
    if (!l.valid || std::memcmp(l.place, place, 12)) { l = {}; l.valid = true; l.generation = CharacterSpawnGeneration(); std::memcpy(l.place, place, 12); }
    if (!l.at || (now - l.at > 10000 && flood.way != si::Way::Looking)) { l.at = now ? now : 1; forLost = true; Ask(base, place, own); }
    Go(base);
    if (forLost && flood.way != si::Way::Looking) l.inside = flood.way == si::Way::Shut;
    AcquireSRWLockExclusive(&lock); lost = l; ReleaseSRWLockExclusive(&lock); }
bool StandInsidePlace(float out[3]) {
    AcquireSRWLockShared(&lock); const bool ok = lost.valid && lost.inside && lost.generation == CharacterSpawnGeneration(); if (ok) std::memcpy(out, lost.place, 12); ReleaseSRWLockShared(&lock); return ok; }
std::string StandInsideJson() {
    unsigned since = 0; for (unsigned i = 0; i < doors; ++i) since += seen[i].lock.since; char out[360];
    AcquireSRWLockShared(&lock); std::snprintf(out, sizeof(out), "{\"way\":\"%s\",\"reason\":\"%s\",\"door\":%d,\"places\":%u,\"asked\":%u,\"yes\":%u,\"doors\":%u,\"lockedSince\":%u,\"lastLocked\":[%.1f,%.1f,%.1f],\"lost\":%s,\"lostInside\":%s}",
        si::Name(flood.way), flood.reason, flood.door, flood.count, asked.load(), yes.load(), doors, since, lastLocked.x, lastLocked.y, lastLocked.z, lost.valid ? "true" : "false", lost.inside ? "true" : "false"); ReleaseSRWLockShared(&lock); return out; }
}
