#include "game/copy_steps.h"
#include "game/copy_steps_policy.h"
#include "game/full_player_equipment.h"
#include "core/config.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cctype>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

namespace aimp { namespace {
namespace cs = copy_steps;
constexpr uintptr_t kBanks = 0x2B7010, kAskFor = 0x2B6F00, kStep = 0x39FA90, kSoundSystem = 0x12B1758, kGrounds = 0x12B1778, kDefaultGround = 0x12B17F0,
    kSection = 0x134A7EC, kDefaultShoe = 0x12B17F8, kCharacter = 0xEF5D80, kUnload = 0x457510;
constexpr uintptr_t kComponent = 0x11A0, kBodyObject = 0x184, kShoeNow = 0x178, kGroundNow = 0x140, kGroundBefore = 0x144, kGroundIsDecal = 0x148;
constexpr uintptr_t kSlotsAt = 0x268, kSlotSize = 0x1C, kGaitNames = 0x38, kBankRows = 0x200, kBankSystem = 0xC4;       // [sound system + C4] + 38: {name, id} by SOUND argument number
constexpr unsigned kWalkArgument = 0x12, kSneakArgument = 0x0F, kRunArgument = 0x0E, kKnownGrounds = 15;
constexpr unsigned kBankRowCount = 13;
constexpr size_t kTraceRows = 20000;
using AskForFn = void(__thiscall*)(void*, const uint32_t*, const uint32_t*, uintptr_t);
using StepFn = void(__thiscall*)(void*, uint32_t);
using UnloadFn = void(__thiscall*)(void*, void*, uint32_t);
uintptr_t base = 0;
std::atomic<bool> installed{false};
// 2B7010 runs in a job (SOUND_UPDATE, 383650) on any worker and holds kSection meanwhile; the steps are posted on the main thread without it. So everything
// here happens at the end of a frame on that thread, where no step is under way, and only while the section can be had, so that no pass is.
std::atomic<uint32_t> frameThread{0}, stepThread{0};      // of CopyStepsFrame; the same once a step was seen on it (animation jobs post some too)
std::atomic<uint32_t> dropped[cs::kStandInCount]{};      // GetTickCount | 1 of the newest dropped event
thread_local uint32_t wantedGait = 0;
uint32_t standIns = 0, standInSteps = 0, standInSilent = 0, askedAgain[2]{}, otherThread = 0, busy = 0;      // CopyStepsFrame alone
cs::Ask ask[2];
cs::Failed failed[2]; uint32_t reloaded[2]{}, lostByTwin = 0; std::atomic<bool> loseBank{false};
struct Row { int64_t us = 0; bool partner = false, standIn = false; uint32_t event = 0, ground = 0, shoe = 0, gait = 0, playing = 0; float at[3]{}, speed = 0; uint32_t flags = 0; float values[4]{}; };
SRWLOCK lock = SRWLOCK_INIT;                             // counts, last rows, trace; never held across a native call
cs::Count counts[2], minuteFrom[2]; uint32_t lastPartnerStep = 0, minuteAt = 0, minuteAsked[2]{};
Row last[8]; unsigned lastAt = 0; std::vector<Row> trace; bool tracing = false;
constexpr uint32_t kValues[4] = {cs::WwiseId("OBSTRUCTION"), cs::WwiseId("OCCLUSION"), cs::WwiseId("DISTANCE_TO_LISTENER"), cs::WwiseId("STEALTH_LEVEL")};
std::atomic<bool> watchValues{false}; std::atomic<uintptr_t> watched[2]{}; std::atomic<float> seen[2][4]{};

bool Read(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Put(uintptr_t at, const void* v, size_t n) { __try { std::memcpy(reinterpret_cast<void*>(at), v, n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; Read(at, &v, 4); return v; }
bool Same(uintptr_t rva, const char* bytes, size_t n) { char got[16]{}; return n <= sizeof got && Read(base + rva, got, n) && !std::memcmp(got, bytes, n); }
bool On() { return installed.load(std::memory_order_relaxed) && Config::Get().remoteSteps; }
// This machine's player, as the copy's own context names it (not slot 0 of the registry: in HAB_AIRPORT that is somebody else). Read once a frame.
std::atomic<uintptr_t> ownBody{0};
uintptr_t Own() { const uintptr_t body = ownBody.load(std::memory_order_relaxed); return body && Word(body) == uint32_t(base + kCharacter) ? body : 0; }

struct Named { uint32_t name = 0, id = 0; };
Named NamedAt(uintptr_t at) { Named n; Read(at, &n, 8); return n; }
// The pair this body's newest step asked a bank for, as 39FA90 forms it.
bool PairOf(uintptr_t body, Named& ground, Named& shoe) {
    const uintptr_t c = body + kComponent; uint8_t decal = 0; Read(c + kGroundIsDecal, &decal, 1);
    const uintptr_t surface = Word(c + (decal ? kGroundBefore : kGroundNow)); if (!surface) return false;      // no step yet
    ground = NamedAt(surface + 4); bool known = false;
    for (unsigned i = 0; i < kKnownGrounds && ground.id; ++i) known |= Word(base + kGrounds + 8 * i + 4) == ground.id;
    if (!known) ground = NamedAt(base + kDefaultGround);
    shoe = NamedAt(c + kShoeNow); if (!shoe.id) shoe = NamedAt(base + kDefaultShoe);
    return ground.id && ground.name && shoe.id && shoe.name;
}
bool CallAskFor(void* system, const Named& ground, const Named& shoe, uintptr_t body) {
    __try { reinterpret_cast<AskForFn>(base + kAskFor)(system, &ground.name, &shoe.name, body); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool CallStep(uintptr_t body) {
    __try { reinterpret_cast<StepFn>(base + kStep)(reinterpret_cast<void*>(body + kComponent), 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Twin only: the bank of the partner's ground as a failed load leaves it: unloaded by the engine's own call, its slot still naming it.
bool CallUnload(void* system, uintptr_t bank) {
    __try { reinterpret_cast<UnloadFn>(base + kUnload)(reinterpret_cast<void*>(uintptr_t(Word(uintptr_t(system) + kBankSystem))), reinterpret_cast<void*>(bank), 0); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void KeepBanks(void* system, const uintptr_t (&bodies)[2], uint32_t now) {
    cs::Slot slots[cs::kSlots]; float before[cs::kSlots]; cs::Bank banks[cs::kSlots]{}; uintptr_t rowOf[cs::kSlots]{}; const uintptr_t first = reinterpret_cast<uintptr_t>(system) + kSlotsAt;
    for (unsigned i = 0; i < cs::kSlots; ++i) {
        uint32_t row[7]{}; if (!Read(first + i * kSlotSize, row, kSlotSize)) return;
        slots[i].pair = {row[2], row[4]}; std::memcpy(&slots[i].priority, &row[5], 4); before[i] = slots[i].priority;
        if (!row[2] || row[0] >= kBankRowCount) continue;
        rowOf[i] = reinterpret_cast<uintptr_t>(system) + kBankRows + 8 * row[0];
        const uintptr_t bank = Word(rowOf[i] + 4); uint8_t state[2]{}; const bool there = bank && Read(bank + 0xC, state, 2);
        banks[i] = cs::StateOf((row[6] & 0xFF) != 0, there, state[0] != 0, state[1] != 0);
    }
    Named ground[2], shoe[2]; cs::Pair pairs[2];
    for (unsigned p = 0; p < 2; ++p) if (bodies[p] && PairOf(bodies[p], ground[p], shoe[p])) pairs[p] = {ground[p].id, shoe[p].id};
    const bool lose = loseBank.exchange(false);
    for (unsigned p = 0; p < 2; ++p) {
        unsigned at = 0; while (at < cs::kSlots && !(pairs[p] && slots[at].pair == pairs[p])) ++at;
        const bool here = at < cs::kSlots && rowOf[at];
        if (lose && p == 1 && here && banks[at] == cs::Bank::Loaded) {
            const uint8_t none = 0;
            if (CallUnload(system, Word(rowOf[at] + 4)) && Put(first + at * kSlotSize + 0x18, &none, 1)) ++lostByTwin;
            continue;
        }
        if (!failed[p].Step(pairs[p], here ? banks[at] : cs::Bank::Absent, now) || Config::Get().debugStepBankFailed) continue;
        // Emptied, and its row names no bank, or the engine would take the bank asked for next for the one already there and not load it.
        const uint32_t none = 0;
        if (Put(first + at * kSlotSize + 8, &none, 4) && Put(rowOf[at] + 4, &none, 4)) { slots[at].pair = {}; ++reloaded[p]; }
    }
    const unsigned missing = cs::Keep(slots, pairs, 2);
    for (unsigned i = 0; i < cs::kSlots; ++i) if (slots[i].priority != before[i]) Put(first + i * kSlotSize + 0x14, &slots[i].priority, 4);
    for (unsigned p = 0; p < 2; ++p) if (ask[p].Step(pairs[p], (missing >> p & 1) != 0, now) && CallAskFor(system, ground[p], shoe[p], bodies[p])) ++askedAgain[p];
}
void PlayStandIns(uintptr_t copy, uint32_t now) {
    static uint32_t records[cs::kStandInCount][8]{};      // the engine keeps the record's address on the object
    for (unsigned i = 0; i < cs::kStandInCount; ++i) {
        const uint32_t at = dropped[i].exchange(0); if (!at || uint32_t(now - at) > cs::kStaleMs + 1) continue;
        const auto& s = cs::kStandIns[i];
        if (s.gait) {
            AcquireSRWLockShared(&lock); const uint32_t step = lastPartnerStep; ReleaseSRWLockShared(&lock);
            if (step && uint32_t(now - step) < cs::kStepApartMs) continue;
            wantedGait = s.gait; const bool done = CallStep(copy); wantedGait = 0; if (done) ++standInSteps;
        } else { records[i][0] = s.plays; ++standIns; if (!FullPlayerAudioPostRecord(records[i])) ++standInSilent; }
    }
}
void Minute(uint32_t now) {
    AcquireSRWLockExclusive(&lock);
    if (!minuteAt) { minuteAt = now | 1; for (unsigned i = 0; i < 2; ++i) minuteFrom[i] = counts[i]; ReleaseSRWLockExclusive(&lock); return; }
    if (uint32_t(now - minuteAt) < 60000) { ReleaseSRWLockExclusive(&lock); return; }
    const cs::Count o = counts[0].Since(minuteFrom[0]), p = counts[1].Since(minuteFrom[1]);
    for (unsigned i = 0; i < 2; ++i) minuteFrom[i] = counts[i]; minuteAt = now | 1;
    ReleaseSRWLockExclusive(&lock);
    if (o.steps || p.steps)
        AIMP_INFO("steps, last minute: partner %u (run %u, walk %u, sneak %u, scuff %u), %u of them the general sound, %u silent; own %u, %u the general sound, %u silent; "
            "step sounds asked for again: partner %u, own %u; loads that had failed since the start: partner %u, own %u; %u stand-ins (%u silent) and %u stand-in steps", p.steps, p.run, p.walk, p.sneak, p.scuff, p.general, p.silent,
            o.steps, o.general, o.silent, askedAgain[1] - minuteAsked[1], askedAgain[0] - minuteAsked[0], reloaded[1], reloaded[0], standIns, standInSilent, standInSteps);
    for (unsigned i = 0; i < 2; ++i) minuteAsked[i] = askedAgain[i];
}
// Twin only: the engine's own request for one pair a frame, with this machine's player as the one who asks.
std::atomic<unsigned> crowd{0};
void Crowd(void* system) {
    static const char flats[] = "FLATS", boots[] = "BOOTS";
    const unsigned left = crowd.load(); const uintptr_t own = left ? Own() : 0; if (!own) return;
    const unsigned at = left - 1; crowd = at;
    const char* name = at & 1 ? flats : boots; const Named shoe{uint32_t(reinterpret_cast<uintptr_t>(name)), cs::WwiseId(name)};
    CallAskFor(system, NamedAt(base + kGrounds + 8 * (at / 2)), shoe, own);
}
uint32_t Argument(const void* params, unsigned i) { return Word(reinterpret_cast<uintptr_t>(params) + cs::kPairs + 8 * i + 4); }
}

void CopyStepsFrame() {
    if (!installed.load(std::memory_order_relaxed)) return;
    const uintptr_t copy = FullPlayerAudioPositionedCopy(); const uint32_t now = GetTickCount(), thread = stepThread.load();
    if (copy) { FullPlayerNativeContext c; ownBody = FullPlayerCopyContext(c, false) ? c.local : 0; Minute(now); } else ownBody = 0;
    frameThread = GetCurrentThreadId();
    if (!(copy && On()) && !crowd.load(std::memory_order_relaxed)) return;
    if (thread != GetCurrentThreadId()) { AcquireSRWLockShared(&lock); const bool steps = counts[0].steps + counts[1].steps != 0; ReleaseSRWLockShared(&lock); if (steps) ++otherThread; return; }
    void* system = reinterpret_cast<void*>(uintptr_t(Word(base + kSoundSystem))); if (!system) return;
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection);
    if (!TryEnterCriticalSection(section)) { ++busy; return; }         // the pass is running: the next frame does it
    if (copy && On()) { const uintptr_t bodies[2] = {Own(), copy}; PlayStandIns(copy, now); KeepBanks(system, bodies, now); }
    if (crowd.load(std::memory_order_relaxed)) Crowd(system);
    LeaveCriticalSection(section);
}
void CopyStepsInstall(uintptr_t image) {
    if (installed.load()) return;
    base = image;
    if (!Same(kBanks, "\x81\xEC\x10\x01\x00\x00\x0F\x57\xC9\xF3\x0F\x10\x15", 13) || !Same(kAskFor, "\x8B\x44\x24\x0C\x8B\x90\x24\x13\x00\x00", 10) ||
        !Same(kStep, "\x55\x8B\xEC\x83\xE4\xF0\x81\xEC\xC4\x01\x00\x00", 12) ||
        !Same(kUnload, "\x55\x8B\xEC\x8B\x41\x08\x80\xB8\xE5\x00\x00\x00\x00", 13)) { AIMP_WARN("copy steps: retail signatures differ; steps stay as the engine makes them"); return; }
    installed = true;
    AIMP_INFO("copy steps: ready, remote_steps=%d", Config::Get().remoteSteps);
}
const void* CopyStepsArguments(uint32_t event, const void* params, void* room) {
    if (!On() || !cs::IsStep(event)) return params;
    uint8_t p[cs::kParams]; if (!Read(reinterpret_cast<uintptr_t>(params), p, sizeof p) || p[cs::kPairCount] < cs::kArguments) return params;
    const uint32_t was = Argument(params, cs::kGait), gait = cs::Gait(event, Argument(params, cs::kGround), Argument(params, cs::kShoe), was, wantedGait);
    if (gait == was) return params;
    const unsigned number = gait == cs::kRun ? kRunArgument : gait == cs::kWalk ? kWalkArgument : kSneakArgument;
    const Named name = NamedAt(Word(Word(Word(base + kSoundSystem) + 0xC4) + kGaitNames) + 8 * number);
    if (name.id != gait) return params;
    std::memcpy(p + cs::kPairs + 8 * cs::kGait, &name, 8); std::memcpy(room, p, sizeof p); return room;
}
bool CopyStepsOwn(uintptr_t object) { if (!installed.load(std::memory_order_relaxed)) return false; const uintptr_t own = Own(); return object && own && Word(own + kComponent + kBodyObject) == object; }
void CopyStepsPosted(bool partner, uint32_t event, const void* params, uint32_t playing) {
    uint8_t given = 0; Read(reinterpret_cast<uintptr_t>(params) + cs::kPairCount, &given, 1);
    if (given < cs::kArguments) return;        // a clip's bare event: it has no ground and plays nothing
    if (!wantedGait && GetCurrentThreadId() == frameThread.load()) stepThread = GetCurrentThreadId();
    static LARGE_INTEGER second{}; if (!second.QuadPart) QueryPerformanceFrequency(&second);
    LARGE_INTEGER n; QueryPerformanceCounter(&n);
    Row r; r.us = n.QuadPart * 1000 / (second.QuadPart / 1000); r.partner = partner; r.standIn = wantedGait != 0; r.event = event; r.playing = playing;
    r.ground = Argument(params, cs::kGround); r.shoe = Argument(params, cs::kShoe); r.gait = Argument(params, cs::kGait);
    const uintptr_t body = partner ? FullPlayerAudioPositionedCopy() : Own(); Read(body ? body + 0x70 : 0, r.at, 12); Read(body ? body + 0x184 : 0, &r.speed, 4);
    if (watchValues.load()) { const uintptr_t object = body ? Word(body + kComponent + kBodyObject) : 0; watched[partner] = object; r.flags = Word(object ? object + 4 : 0); for (unsigned i = 0; i < 4; ++i) r.values[i] = seen[partner][i].load(); }
    AcquireSRWLockExclusive(&lock);
    counts[partner].Add(event, r.gait, playing); if (partner) lastPartnerStep = GetTickCount() | 1;
    last[lastAt++ % 8] = r; if (tracing && trace.size() < kTraceRows) trace.push_back(r);
    ReleaseSRWLockExclusive(&lock);
}
void CopyStepsDropped(uint32_t event) { if (!On()) return; const int i = cs::StandInFor(event); if (i >= 0) dropped[i] = GetTickCount() | 1; }

const char* CopyStepsLoseBankCommand() { if (!installed.load()) return "step_bank_no_hook"; loseBank = true; return "step_bank_lost_queued"; }
const char* CopyStepsCrowdCommand() { if (!installed.load()) return "step_crowd_no_hook"; crowd = 2 * kKnownGrounds; return "step_crowd_queued"; }
void CopyStepsValue(uintptr_t pair, float value, uintptr_t object) {
    if (!watchValues.load(std::memory_order_relaxed)) return;
    const uint32_t id = Word(pair + 4);
    for (unsigned i = 0; i < 4; ++i) if (id == kValues[i]) for (unsigned who = 0; who < 2; ++who) if (!object || object == watched[who].load()) seen[who][i] = value;
}
std::string CopyStepsJson() {
    AcquireSRWLockShared(&lock); const cs::Count c[2] = {counts[0], counts[1]}; Row rows[8]; std::memcpy(rows, last, sizeof rows); const unsigned at = lastAt; ReleaseSRWLockShared(&lock);
    char t[512]; std::string out = "{\"on\":"; out += On() ? "true" : "false";
    for (unsigned i = 0; i < 2; ++i) {
        _snprintf_s(t, sizeof t, _TRUNCATE, ",\"%s\":{\"steps\":%u,\"run\":%u,\"walk\":%u,\"sneak\":%u,\"scuff\":%u,\"general\":%u,\"silent\":%u,\"askedAgain\":%u,\"reloaded\":%u}", i ? "partner" : "own",
            c[i].steps, c[i].run, c[i].walk, c[i].sneak, c[i].scuff, c[i].general, c[i].silent, askedAgain[i], reloaded[i]); out += t; }
    _snprintf_s(t, sizeof t, _TRUNCATE, ",\"standIns\":%u,\"standInSilent\":%u,\"standInSteps\":%u,\"otherThread\":%u,\"busy\":%u,\"lostByTwin\":%u,\"last\":[", standIns, standInSilent, standInSteps, otherThread, busy, lostByTwin); out += t;
    for (unsigned n = at < 8 ? at : 8, i = 0; i < n; ++i) { const Row& r = rows[(at - n + i) % 8];
        _snprintf_s(t, sizeof t, _TRUNCATE, "%s[\"%s\",\"%08X\",\"%08X\",\"%08X\",%u,%.2f]", i ? "," : "", r.partner ? "partner" : "own", r.event, r.ground, r.gait, r.playing ? 1u : 0u, r.speed); out += t; }
    return out + "]}";
}
const char* CopyStepsTraceCommand(const std::string& command) {
    const std::string what = command.substr(16);         // twin-step-trace:
    if (what == "start") { AcquireSRWLockExclusive(&lock); trace.clear(); trace.reserve(kTraceRows); tracing = true; for (auto& who : seen) for (auto& v : who) v = -1.f; watchValues = true; ReleaseSRWLockExclusive(&lock); return "step_trace_started"; }
    if (what.rfind("stop:", 0) != 0) return "step_trace_bad_command";
    const std::string label = what.substr(5); if (label.empty() || label.size() > 32) return "step_trace_bad_label";
    for (char c : label) if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return "step_trace_bad_label";
    AcquireSRWLockExclusive(&lock); tracing = false; watchValues = false; std::vector<Row> rows; rows.swap(trace); ReleaseSRWLockExclusive(&lock);
    FILE* f = nullptr; if (fopen_s(&f, (std::string(twin::ModuleDirectory()) + "\\aimp-agent\\step-trace-" + label + ".csv").c_str(), "w") || !f) return "step_trace_no_file";
    fprintf(f, "us,who,standIn,event,ground,shoe,gait,playing,x,y,z,speed,flags,obstruction,occlusion,distance,stealth\n");
    for (const Row& r : rows) fprintf(f, "%lld,%s,%u,%08X,%08X,%08X,%08X,%u,%.3f,%.3f,%.3f,%.3f,%X,%.2f,%.2f,%.2f,%.3f\n", static_cast<long long>(r.us), r.partner ? "partner" : "own", unsigned(r.standIn), r.event, r.ground, r.shoe,
        r.gait, r.playing, r.at[0], r.at[1], r.at[2], r.speed, r.flags, r.values[0], r.values[1], r.values[2], r.values[3]);
    fclose(f); return "step_trace_written";
}
}