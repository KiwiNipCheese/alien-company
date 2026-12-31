#include "game/ending.h"
#include "game/beat_relay.h"
#include "game/character_spawn.h"
#include "game/ending_policy.h"
#include "game/entity_path.h"
#include "game/full_player_copy.h"
#include "game/spectate.h"
#include "game/trigger_policy.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace en = ending;
SRWLOCK lock = SRWLOCK_INIT;
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
uintptr_t image = 0;
bool Copy(uintptr_t at, void* out, size_t n) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }

// Under the lock.
en::Policy policy; uint32_t generation = 0; en::State sent; bool sentAny = false;
uint64_t peer = 0; bool live = false, host = false;
struct { uint32_t told = 0, heard = 0, rejected = 0, sendFailed = 0, presses = 0, overs = 0, refused = 0; const char* last = "none"; } stats;
std::atomic<bool> credits{false};
uintptr_t undrawn = 0; uint32_t overAt = 0;               // frame pass: the partner's body that is not drawn while the scene runs; when both were too late (host)
// The Alien's own mind may take the two before the script's kill is over (twin end_both_miss): both are down then, and that is a game over as well. Whatever
// becomes of it, nobody is left standing in this scene: after this long the host makes the game over.
constexpr uint32_t kOverMs = 15000;
thread_local bool passing = false;                        // the kill's own output, fired from here

bool On() { return Config::Get().endingTogether; }
void NewLoad() { const auto g = CharacterSpawnGeneration(); if (g == generation) return; generation = g; policy.NewLoad(); sentAny = false; credits = false; }
bool PairOf(uintptr_t entity, uint32_t (&pair)[2]) { entity_path::Path path; return entity_path::Capture(entity, Read, path) && trigger_policy::PathPair(path.ids.data(), path.count, pair); }
// 291B00: the meshes of a body and nothing else (spectate.cpp CallHide): both players play this scene at the same place, and each would look at the other's back.
bool Draw(uintptr_t body, bool shown) {
    __try { reinterpret_cast<void(__thiscall*)(void*, uint32_t)>(image + 0x291B00)(reinterpret_cast<void*>(body + 0x3F0), shown ? 0 : 1); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
void Press(void* manager, en::Hand hand) {
    const char* why = nullptr;
    if (hand == en::Hand::Use) { for (const auto controller : en::kControllers) if (const char* w = BeatRelayCallPin(manager, en::kAll, controller, en::kPin2)) why = w; }
    else why = BeatRelayCallPin(manager, en::SwitchOf(hand), en::kControllers[0], en::kSetTrue);
    Lock l; ++stats.presses; if (why) { ++stats.refused; stats.last = why; }
}
}  // namespace

bool EndingCredits() { return credits.load(std::memory_order_acquire) && generation == CharacterSpawnGeneration(); }

bool EndingOutput(uintptr_t entity, uint32_t key) {
    const auto leaf = Word(entity + 0xC); if (!en::Candidate(leaf, key)) return false;
    uint32_t pair[2]{}; if (!PairOf(entity, pair)) return false;
    if (leaf == en::kResume) { if (pair[1] != en::kControllers[0] && pair[1] != en::kControllers[1]) return false; }
    else if (pair[1] != en::kParent) return false;
    if (leaf == en::kFilm) { { Lock l; NewLoad(); policy.credits = true; } credits = true; AIMP_INFO("ending: the end film is over; the credits begin"); return false; }
    if (leaf == en::kKill) {
        bool dies, isHost; { Lock l; NewLoad(); dies = policy.Dies(live && On()); isHost = host; }
        if (dies) return false;
        if (isHost && !SpectateLevelOver("both were too late in the last scene")) { AIMP_WARN("ending: no game over of both is possible now; the scene's own way"); return false; }
        AIMP_INFO("ending: the Alien has had this player; no black screen and no death of its own, it is the game over of both");
        return true; }
    Lock l; NewLoad(); const bool together = live && On();
    switch (leaf) {
    case en::kScene:
        if (key == en::kStarted) { policy.Begin(); AIMP_INFO("ending: the last scene begins here (%s)", together ? "for two" : "alone"); }
        else { policy.Open(en::HandOf(key), GetTickCount()); AIMP_INFO("ending: prompt %u of %u is open", policy.own.opened, en::kCount); }
        return false;
    case en::kResume: { const auto before = policy.own.passed; policy.Passed(GetTickCount()); if (policy.own.passed != before) AIMP_INFO("ending: prompt %u is passed%s", policy.own.passed, policy.pressedAt ? ", by the partner's press" : ""); return false; }
    case en::kBehind: case en::kButtonLate: {
        if (passing) return false;
        const bool was = policy.own.late, runs = policy.Late(together, leaf == en::kButtonLate, GetTickCount());
        if (!runs && !was && policy.own.late) AIMP_INFO("ending: this player is late at prompt %u; the partner has the word now", policy.own.opened);
        return !runs; }
    default: return false; }
}
void EndingReset() { Lock l; live = false; peer = 0; sentAny = false; policy.mate = {}; }
void EndingTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay) {
    const auto self = SteamTransport::Get().SelfSteamId(); en::State now; uint64_t to = 0;
    {
        Lock l; NewLoad(); peer = 0; host = authority && authority == self;
        if (authority && self && gameplay && On()) {
            if (!host) peer = authority; else for (unsigned i = 0; i < count && !peer; ++i) if (admitted && admitted[i] && admitted[i] != self) peer = admitted[i]; }
        live = peer != 0; if (!live) { sentAny = false; policy.mate = {}; return; }
        now = policy.own; if (sentAny ? now == sent : now == en::State{}) return;
        to = peer; sent = now; sentAny = true;
    }
    uint8_t bytes[en::Bytes]; const auto size = en::Encode(now, bytes, sizeof(bytes));
    const bool ok = size && SteamTransport::Get().Send(to, bytes, size, P2PSend::Reliable);
    Lock l; ++(ok ? stats.told : stats.sendFailed); if (!ok) sentAny = false;
}
bool EndingReceive(uint64_t, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false; std::memcpy(&magic, data, 4); if (magic != en::Magic) return false;
    en::State s; const bool ok = en::Decode(data, size, s); Lock l;
    if (!ok || !On()) { ++stats.rejected; return true; }
    NewLoad(); ++stats.heard; policy.Hear(s, host); return true;
}
void EndingPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base || !manager) return;
    { Lock l; if (!policy.own.running && policy.held == en::Hand::None && !undrawn) return; NewLoad(); }
    image = base; auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + 0x134EF48); EnterCriticalSection(section);
    if (Word(base + 0x134EF40) == reinterpret_cast<uintptr_t>(manager)) {
        en::Hand hand; en::Policy::Do act; bool together, isHost;
        { Lock l; together = live && On(); isHost = host; act = policy.Step(together, isHost, GetTickCount(), hand); if (!policy.own.over) overAt = 0; if (act == en::Policy::Do::Over) ++stats.overs; }
        switch (act) {
        case en::Policy::Do::Press: Press(manager, hand); break;
        case en::Policy::Do::LetGo: BeatRelayCallPin(manager, en::SwitchOf(hand), en::kControllers[0], en::kSetFalse); break;
        case en::Policy::Do::Over: {      // the script's own way to the Alien's kill: both bodies' animations, the prompt goes, the scene stops
            if (together && isHost) overAt = GetTickCount() | 1;
            passing = true; const char* why = BeatRelayFireOutput(manager, en::kButtonLate, en::kParent, en::kDelayed); passing = false;
            AIMP_WARN("ending: %s: the Alien takes %s: %s", together ? "both players are too late" : "the partner is gone and this player is late", together ? "both" : "it", why ? why : "begun"); break; }
        default: break; }
        if (overAt && (!together || !isHost || SpectateWhoIsDown().gameOver)) overAt = 0;
        if (overAt && uint32_t(GetTickCount() - overAt) >= kOverMs) { overAt = 0; AIMP_WARN("ending: the Alien has not ended it: %s", SpectateLevelOver("both were too late in the last scene") ? "the game over of both" : "no game over is possible now"); }
        FullPlayerNativeContext c; const bool scene = together && [] { Lock l; return policy.own.running && !policy.credits; }();
        const uintptr_t copy = FullPlayerCopyContext(c, true) && c.base == base ? c.body : 0;
        if (undrawn && (undrawn != copy || !scene)) { if (undrawn == copy) Draw(copy, true); undrawn = 0; }
        if (scene && copy && !undrawn) { undrawn = copy; const bool ok = Draw(copy, false); AIMP_INFO("ending: the partner's body is not drawn in this scene%s", ok ? "" : ": FAULTED"); }
    }
    LeaveCriticalSection(section);
}
std::string EndingJson() {
    Lock l; const auto& p = policy; char out[420];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"on\":%s,\"live\":%s,\"scene\":%s,\"opened\":%u,\"passed\":%u,\"late\":%s,\"over\":%s,\"mate\":{\"scene\":%s,\"opened\":%u,\"passed\":%u,\"late\":%s},\"helped\":%u,\"waited\":%u,"
        "\"credits\":%s,\"told\":%u,\"heard\":%u,\"presses\":%u,\"overs\":%u,\"refused\":%u,\"last\":\"%s\"}", On() ? "true" : "false", live ? "true" : "false", p.own.running ? "true" : "false", p.own.opened, p.own.passed,
        p.own.late ? "true" : "false", p.own.over ? "true" : "false", p.mate.running ? "true" : "false", p.mate.opened, p.mate.passed, p.mate.late ? "true" : "false", p.helped, p.waited, credits.load() ? "true" : "false",
        stats.told, stats.heard, stats.presses, stats.overs, stats.refused, stats.last);
    return out;
}
}  // namespace aimp