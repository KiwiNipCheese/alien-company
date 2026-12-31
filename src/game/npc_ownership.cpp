#include "game/npc_cutscene_actor.h"
#include "game/npc_ownership.h"
#include "game/npc_ownership_policy.h"
#include "game/npc_replica_ai.h"
#include "game/npc_kind.h"
#include "game/character_spawn.h"
#include "game/read_watch.h"
#include "core/config.h"
#include "core/frame_cost.h"
#include "core/twin.h"
#include "core/log.h"

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp {
namespace {
using namespace npc_ownership;

// Retail dde66521..., preferred base 00400000.
constexpr uintptr_t kCharacterVtable = 0xEF5D80;
constexpr uintptr_t kImageSize = 0x1F81000;
constexpr size_t kSpecKind = 0x4, kSpecPlayer = 0x1C, kSpecLocal = 0x1F;
constexpr uintptr_t kComponentExecutor = 0xF8;   // AI component+F8: behaviour-tree executor (334482)
constexpr uintptr_t kBodyAiActive = 0x2FA;       // 3342A0 skips the whole update when this byte is 0
constexpr DWORD kCensusSettleMs = 5000;          // after the replica bootstrap committed
constexpr DWORD kEnabledCacheMs = 100;

struct Held { uintptr_t body = 0, spec = 0; uint32_t id = 0, generation = 0, kind = 0; DWORD since = 0; unsigned reasserts = 0; };
SRWLOCK lock = SRWLOCK_INIT;
// More than any level has at once. Rows of a world that is gone are cleared at the next hold (FreeSlot): until 0.10.18 only the same address
// coming back cleared one, so after two levels with NPCs the 18 rows were full and nobody in the next level was held.
constexpr unsigned kHeldRows = 64;
Held held[kHeldRows];
std::atomic<uintptr_t> heldBodies[kHeldRows];   // mirror of held[].body for lock-free queries
std::atomic<uint32_t> heldRuns[kHeldRows];      // real 32B880 runs of that held body
uintptr_t base = 0;
std::atomic<unsigned> aiVisits{0}, heldVisits{0}, executorRuns{0}, executorSkips{0}, aiInactive{0}, heldExecutorCalls{0};
std::atomic<unsigned> holds{0}, reasserts{0}, restores{0}, forgets{0}, writeFailures{0}, reused{0};
std::atomic<bool> channelClient{false};
std::atomic<uint32_t> hostHoldLeaf{0}, hostHoldParent{0};
std::atomic<uint32_t> aiPhases{0}, lastAiPhaseAt{0};
std::atomic<bool> enabledCache{false};
std::atomic<DWORD> enabledAt{0};
std::atomic<bool> enabledValid{false};

struct Candidate { uintptr_t body = 0, spec = 0; uint32_t id = 0, generation = 0; };
Candidate candidate;                 // guarded by lock: first held body
DWORD committedSeenAt = 0;           // render thread only

struct Census {
    int seconds = 0; bool armed = false, done = false;
    uintptr_t body = 0, spec = 0; uint32_t id = 0; uint8_t flagAtArm = 0xFF, flagAtStop = 0xFF;
    DWORD armedAt = 0; ReadWatchSummary summary; ReadWatchSite sites[48]; size_t count = 0;
    const char* state = "off";
};
SRWLOCK censusLock = SRWLOCK_INIT;
Census census;
DWORD nextReport = 0;

bool Copy(uintptr_t at, void* out, size_t n)
{
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Put(uintptr_t at, uint8_t value)
{
    __try { *reinterpret_cast<volatile uint8_t*>(at) = value; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return at && Copy(at, &v, 4) ? v : 0; }
bool Byte(uintptr_t at, uint8_t& out) { return at && Copy(at, &out, 1); }
// A client is the process whose NPCs are replicas: an armed client load lease
// (from before the native load) or a bound NPC channel to a remote authority.
bool Enabled()
{
    const DWORD now = GetTickCount();
    if (!enabledValid.load(std::memory_order_acquire) || now - enabledAt.load(std::memory_order_relaxed) >= kEnabledCacheMs) {
        const bool value = NpcOwnershipPassiveEnabled() && (channelClient.load(std::memory_order_acquire) || NpcReplicaBootstrapClient());
        enabledCache.store(value, std::memory_order_relaxed);
        enabledAt.store(now, std::memory_order_relaxed);
        enabledValid.store(true, std::memory_order_release);
    }
    return enabledCache.load(std::memory_order_relaxed);
}
void Mirror(const Held* h, uintptr_t body)
{
    if (!h) return;
    const auto index = h - held;
    heldBodies[index].store(body, std::memory_order_release);
    if (body) heldRuns[index].store(0, std::memory_order_release);
}

Held* Find(uintptr_t body)
{
    for (auto& h : held) if (h.body && h.body == body) return &h;
    return nullptr;
}
Held* FreeSlot(uint32_t generation)
{
    for (auto& h : held) if (h.body && h.generation != generation) { Mirror(&h, 0); h = Held{}; ++forgets; }   // its world was unloaded with it
    for (auto& h : held) if (!h.body) return &h;
    return nullptr;
}
} // namespace

bool NpcOwnershipPassiveEnabled() { return Config::Get().npcPassiveReplicas; }
void NpcOwnershipSetHostHold(uint32_t leaf, uint32_t parent)
{
    const bool set = leaf && parent;
    hostHoldParent.store(set ? parent : 0, std::memory_order_release);
    hostHoldLeaf.store(set ? leaf : 0, std::memory_order_release);
}
void NpcOwnershipSetChannelClient(bool client)
{
    if (channelClient.exchange(client, std::memory_order_acq_rel) != client) enabledValid.store(false, std::memory_order_release);
}

void NpcOwnershipAiPhase(uintptr_t component, uintptr_t body)
{
    if (!body) return;
    // Simulation heartbeat: NPC AI phases stop while the native pause menu
    // (or anything else that halts the world update) is up; rendering continues.
    aiPhases.fetch_add(1, std::memory_order_relaxed);
    lastAiPhaseAt.store(GetTickCount(), std::memory_order_relaxed);
    if (!base) base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // Nothing to decide unless this is a replica client, the host's spawn gate holds a
    // pair, or a body is still held.
    const bool enabled = Enabled();
    const uint32_t holdLeaf = hostHoldLeaf.load(std::memory_order_acquire), holdParent = hostHoldParent.load(std::memory_order_acquire);
    if (!enabled && !(holdLeaf && holdParent)) {
        bool any = false;
        for (const auto& h : heldBodies) if (h.load(std::memory_order_relaxed)) { any = true; break; }
        if (!any) return;
    }
    frame_cost::Scope cost(frame_cost::Part::NpcHooks);
    ++aiVisits;
    uint8_t player = 1, flag = 1;
    const uintptr_t spec = Word(body + 0x64);
    const bool valid = Word(body) == base + kCharacterVtable && spec && Byte(spec + kSpecPlayer, player) && Byte(spec + kSpecLocal, flag);
    const uint32_t kind = valid ? Word(spec + kSpecKind) : 0;
    const uint32_t id = valid ? Word(body + 0x50) : 0, generation = CharacterSpawnGeneration();

    Observation o;
    o.enabled = enabled; o.bodyValid = valid; o.npc = valid && !player && npc_kind::Generic(kind) && !(enabled && NpcCutsceneActor(body)); o.flag = flag;
    o.hostHold = !enabled && valid && holdLeaf && holdParent && Word(body + 0x54) == holdLeaf && Word(body + 0x58) == holdParent;
    Action action = Action::None;
    Held snapshot;
    AcquireSRWLockExclusive(&lock);
    Held* h = Find(body);
    o.held = h != nullptr;
    o.heldSame = h && h->spec == spec && h->id == id && h->generation == generation;
    action = Decide(o);
    if (action == Action::Forget) {
        Mirror(h, 0);
        snapshot = *h; *h = Held{}; ++forgets;
        if (candidate.body == body) candidate = Candidate{};
        const Action next = AfterForget(o);
        if (next != Action::None) { action = next; ++reused; }   // its address is another character's now
    }
    switch (action) {
    case Action::Hold:
        if (Held* slot = FreeSlot(generation)) {
            if (Put(spec + kSpecLocal, 0)) {
                *slot = Held{body, spec, id, generation, kind, GetTickCount(), 0};
                Mirror(slot, body);
                ++holds;
                if (!candidate.body) candidate = Candidate{body, spec, id, generation};
            } else { ++writeFailures; action = Action::None; }
        } else {
            action = Action::None;
            static std::atomic<bool> told{false};
            if (!told.exchange(true)) AIMP_WARN("npc ownership: no row is free (%u): NPCs of this level run by themselves here", kHeldRows);
        }
        break;
    case Action::Reassert:
        if (Put(spec + kSpecLocal, 0)) { ++h->reasserts; ++reasserts; } else ++writeFailures;
        break;
    case Action::Restore:
        Mirror(h, 0);
        if (Put(spec + kSpecLocal, 1)) ++restores; else ++writeFailures;
        snapshot = *h; *h = Held{};
        if (candidate.body == body) candidate = Candidate{};
        break;
    default: break;   // Forget: done above
    }
    const bool nowHeld = Find(body) != nullptr;
    ReleaseSRWLockExclusive(&lock);

    if (nowHeld) {
        ++heldVisits;
        uint8_t now = flag, active = 0;
        Byte(spec + kSpecLocal, now);
        if (!Byte(body + kBodyAiActive, active) || !active) ++aiInactive;
        else if (ExecutorScheduled(Word(component + kComponentExecutor) != 0, now)) ++executorRuns;
        else ++executorSkips;
    }
    if (action == Action::Hold && snapshot.body)
        AIMP_INFO("npc ownership: body=%08X was id=%u kind=%u(%s) until now, spec=%08X; the new character in it is held in this same phase",
                  static_cast<unsigned>(body), snapshot.id, snapshot.kind, npc_kind::Name(snapshot.kind), static_cast<unsigned>(snapshot.spec));
    if (action == Action::Hold || action == Action::Restore || action == Action::Forget)
        AIMP_INFO("npc ownership: %s body=%08X id=%u kind=%u(%s) spec=%08X generation=%u spec+1F %u -> %u",
                  ActionName(action), static_cast<unsigned>(body), action == Action::Hold ? id : snapshot.id,
                  action == Action::Hold ? kind : snapshot.kind, npc_kind::Name(action == Action::Hold ? kind : snapshot.kind),
                  static_cast<unsigned>(action == Action::Hold ? spec : snapshot.spec), generation, flag,
                  action == Action::Hold ? 0u : action == Action::Restore ? 1u : flag);
}

uint32_t NpcOwnershipAiPhases() { return aiPhases.load(std::memory_order_relaxed); }

bool NpcOwnershipHeld(uintptr_t body)
{
    if (!body) return false;
    for (const auto& h : heldBodies) if (h.load(std::memory_order_acquire) == body) return true;
    return false;
}

NpcOwnershipBody NpcOwnershipBodyRead(uintptr_t body)
{
    NpcOwnershipBody out;
    if (!body) return out;
    AcquireSRWLockShared(&lock);
    for (unsigned i = 0; i < std::size(held); ++i) {
        if (held[i].body != body) continue;
        uint8_t flag = 0xFF;
        out.held = true; out.flag = Byte(held[i].spec + kSpecLocal, flag) ? flag : -1;
        out.heldExecutorRuns = heldRuns[i].load(std::memory_order_acquire);
        out.heldMs = GetTickCount() - held[i].since;
        break;
    }
    ReleaseSRWLockShared(&lock);
    return out;
}

void NpcOwnershipExecutorVisit(uintptr_t executor)
{
    if (!executor) return;
    const uintptr_t body = Word(executor + 0xC);   // executor+C = its Character (EEDF24 layout)
    if (!body) return;
    for (unsigned i = 0; i < std::size(heldBodies); ++i) {
        if (heldBodies[i].load(std::memory_order_acquire) != body) continue;
        ++heldExecutorCalls; heldRuns[i].fetch_add(1, std::memory_order_acq_rel);
        return;
    }
}

void NpcOwnershipPoll()
{
    if (!base) base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const DWORD now = GetTickCount();
    const int seconds = twin::NpcOwnershipCensusSeconds();
    if (seconds > 0) {
        AcquireSRWLockExclusive(&censusLock);
        census.seconds = seconds;
        if (!census.done && !census.armed) {
            const auto bootstrap = NpcReplicaBootstrapRead();
            if (bootstrap.committed && !bootstrap.failed && !committedSeenAt) committedSeenAt = now;
            AcquireSRWLockShared(&lock);
            const Candidate target = candidate;
            ReleaseSRWLockShared(&lock);
            uint8_t flag = 0xFF;
            census.state = !committedSeenAt ? "waiting_replica_bootstrap" : !target.body ? "waiting_replica" : "settling";
            if (committedSeenAt && now - committedSeenAt >= kCensusSettleMs && target.body &&
                target.generation == CharacterSpawnGeneration() && Word(target.body) == base + kCharacterVtable &&
                Word(target.body + 0x64) == target.spec && Word(target.body + 0x50) == target.id && Byte(target.spec + kSpecLocal, flag)) {
                if (ReadWatchActive()) census.state = "read_watch_busy";
                else if (!ReadWatchArm(target.spec + kSpecLocal, 1, "npc replica spec+1F", nullptr)) { census.done = true; census.state = "arm_failed"; }
                else {
                    census.armed = true; census.state = "armed"; census.armedAt = now;
                    census.body = target.body; census.spec = target.spec; census.id = target.id; census.flagAtArm = flag;
                    AIMP_INFO("npc ownership: census armed on body=%08X id=%u spec+1F=%u for %d s", static_cast<unsigned>(target.body), target.id, flag, seconds);
                }
            }
        } else if (census.armed && (now - census.armedAt >= DWORD(seconds) * 1000 || !ReadWatchActive())) {
            Byte(census.spec + kSpecLocal, census.flagAtStop);
            ReadWatchDisarm();
            census.count = ReadWatchSites(census.sites, std::size(census.sites), &census.summary);
            census.armed = false; census.done = true; census.state = "done";
            AIMP_INFO("npc ownership: census done body=%08X id=%u hits=%ld sites=%ld overflow=%ld elapsed=%lums",
                      static_cast<unsigned>(census.body), census.id, census.summary.hits, census.summary.sites,
                      census.summary.overflow, census.summary.elapsedMs);
        }
        ReleaseSRWLockExclusive(&censusLock);
    }
    if (now - nextReport >= DiagnosticPeriodMs(10000)) {
        nextReport = now;
        unsigned count = 0;
        AcquireSRWLockShared(&lock);
        for (const auto& h : held) count += h.body != 0;
        ReleaseSRWLockShared(&lock);
        if (count || holds.load()) {
            const auto gate = NpcReplicaGateRead();
            AIMP_INFO("npc ownership: passive=%d client=%d held=%u holds=%u reasserts=%u restores=%u forgets=%u heldVisits=%u executorRuns=%u executorSkips=%u aiInactive=%u heldExecutorCalls=%u "
                      "gate denied=%llu scriptFenced=%llu permitted=%llu idleHits=%llu attackDenied=%llu quiescing=%u",
                      NpcOwnershipPassiveEnabled(), Enabled(), count, holds.load(), reasserts.load(), restores.load(), forgets.load(),
                      heldVisits.load(), executorRuns.load(), executorSkips.load(), aiInactive.load(), heldExecutorCalls.load(),
                      static_cast<unsigned long long>(gate.denied), static_cast<unsigned long long>(gate.scriptFenced),
                      static_cast<unsigned long long>(gate.permitted), static_cast<unsigned long long>(gate.idleHits),
                      static_cast<unsigned long long>(gate.attackDenied), gate.quiescing);
        }
    }
}

std::string NpcOwnershipJson()
{
    char row[256];
    std::string bodies;
    unsigned count = 0;
    const DWORD now = GetTickCount();
    AcquireSRWLockShared(&lock);
    for (unsigned i = 0; i < std::size(held); ++i) {
        const auto& h = held[i];
        if (!h.body) continue;
        uint8_t flag = 0xFF;
        Byte(h.spec + kSpecLocal, flag);
        snprintf(row, sizeof(row), "%s{\"body\":\"%08X\",\"id\":%u,\"kind\":%u,\"flag\":%d,\"heldMs\":%lu,\"reasserts\":%u,\"executorRuns\":%u}",
                 count ? "," : "", static_cast<unsigned>(h.body), h.id, h.kind, flag == 0xFF ? -1 : flag, now - h.since, h.reasserts,
                 heldRuns[i].load(std::memory_order_acquire));
        bodies += row; ++count;
    }
    ReleaseSRWLockShared(&lock);
    const uint32_t phases = aiPhases.load(std::memory_order_relaxed), phaseAt = lastAiPhaseAt.load(std::memory_order_relaxed);
    char simulation[96];
    snprintf(simulation, sizeof(simulation), "\"aiPhases\":%u,\"lastAiPhaseAgeMs\":%ld", phases, phaseAt ? long(now - phaseAt) : -1L);
    char hostHold[64];
    snprintf(hostHold, sizeof(hostHold), "\"hostHold\":\"%08X:%08X\",", hostHoldLeaf.load(), hostHoldParent.load());
    if (!count && !holds.load() && !Enabled()) return std::string("{\"passive\":") + (NpcOwnershipPassiveEnabled() ? "true" : "false") +
        ",\"client\":false,\"held\":0," + hostHold + simulation + "}";
    const auto gate = NpcReplicaGateRead();
    std::string sites;
    AcquireSRWLockShared(&censusLock);
    const Census c = census;
    ReleaseSRWLockShared(&censusLock);
    for (size_t i = 0; i < c.count; ++i) {
        const auto eip = c.sites[i].eip;
        if (base && eip >= base && eip < base + kImageSize)
            snprintf(row, sizeof(row), "%s{\"resumeRva\":\"%06X\",\"hits\":%ld,\"thread\":%lu}", i ? "," : "",
                     static_cast<unsigned>(eip - base), c.sites[i].hits, c.sites[i].thread);
        else
            snprintf(row, sizeof(row), "%s{\"resume\":\"%08X\",\"hits\":%ld,\"thread\":%lu}", i ? "," : "",
                     static_cast<unsigned>(eip), c.sites[i].hits, c.sites[i].thread);
        sites += row;
    }
    char head[1536];
    snprintf(head, sizeof(head),
        "{\"passive\":%s,\"client\":%s,\"held\":%u,\"holds\":%u,\"reasserts\":%u,\"restores\":%u,\"forgets\":%u,\"reused\":%u,\"writeFailures\":%u,"
        "\"aiVisits\":%u,\"heldVisits\":%u,\"executorRuns\":%u,\"executorSkips\":%u,\"aiInactive\":%u,\"heldExecutorCalls\":%u,"
        "\"gate\":{\"actors\":%u,\"quiescing\":%u,\"denied\":%llu,\"scriptFenced\":%llu,\"permitted\":%llu,\"idleHits\":%llu,\"attackDenied\":%llu,\"conflicts\":%llu},"
        "\"census\":{\"seconds\":%d,\"state\":\"%s\",\"body\":\"%08X\",\"id\":%u,\"flagAtArm\":%d,\"flagAtStop\":%d,"
        "\"hits\":%ld,\"sites\":%ld,\"overflow\":%ld,\"elapsedMs\":%lu,\"readers\":[",
        NpcOwnershipPassiveEnabled() ? "true" : "false", Enabled() ? "true" : "false", count, holds.load(), reasserts.load(), restores.load(), forgets.load(), reused.load(),
        writeFailures.load(), aiVisits.load(), heldVisits.load(), executorRuns.load(), executorSkips.load(), aiInactive.load(), heldExecutorCalls.load(),
        gate.actors, gate.quiescing, static_cast<unsigned long long>(gate.denied), static_cast<unsigned long long>(gate.scriptFenced),
        static_cast<unsigned long long>(gate.permitted), static_cast<unsigned long long>(gate.idleHits), static_cast<unsigned long long>(gate.attackDenied),
        static_cast<unsigned long long>(gate.conflicts),
        c.seconds, c.state, static_cast<unsigned>(c.body), c.id, c.flagAtArm == 0xFF ? -1 : c.flagAtArm,
        c.flagAtStop == 0xFF ? -1 : c.flagAtStop, c.summary.hits, c.summary.sites, c.summary.overflow, c.summary.elapsedMs);
    return std::string(head) + sites + "]},\"bodies\":[" + bodies + "]," + hostHold + simulation + "}";
}

} // namespace aimp
