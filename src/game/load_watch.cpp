#include "game/load_watch.h"
#include "game/load_watch_policy.h"
#include "game/character_spawn.h"
#include "core/code_signature.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
// The character manager M = [[12F0C88]+8]: +34 -> [..] +AC4 the number of players; +80/+84 the bodies; +230 the records, 1D0 bytes each (+0 state, +10 acknowledgements,
// +14 flag, +18 model set, +20 animation set, +70 the request, its type's name at +A4); +4370 how many are in use, +4374 (id, index) of each.
constexpr uint32_t kWorld = 0x12F0C88, kPause = 0x12F194C, kModelLoaded = 0x631580, kAnimationsLoaded = 0x62C350, kUsesShared = 0x62BC80, kSharedLoaded = 0x7D50, kShared = 0x12A6540;
struct Signature { uint32_t rva; uint8_t bytes[8]; };
constexpr Signature kSignatures[] = {{kModelLoaded, {0x56, 0x8B, 0x71, 0x10, 0x85, 0xF6, 0x74, 0x16}}, {kAnimationsLoaded, {0x55, 0x8B, 0xEC, 0x51, 0x53, 0x56, 0x8B, 0xD1}},
    {kUsesShared, {0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x83, 0xF8}}, {kSharedLoaded, {0x56, 0x8B, 0xF1, 0x8B, 0x4E, 0x08, 0x85, 0xC9}}};
load_watch::Watch watch; int known = -1; bool hold = false;                              // the main thread
std::atomic<unsigned> requests{0}, bodies{0}, stuckMs{0}; std::atomic<bool> now{false};
SRWLOCK lock = SRWLOCK_INIT; std::string said;                                           // under `lock`
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };

uint32_t W(uintptr_t at) { return at ? *reinterpret_cast<const uint32_t*>(at) : 0; }     // inside __try only
bool Known(uintptr_t base) {
    __try { for (const auto& s : kSignatures) if (!code_signature::MatchesHere(reinterpret_cast<const uint8_t*>(base + s.rva), s.bytes, sizeof(s.bytes), base + s.rva)) return false; return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Count(uintptr_t base, uintptr_t& manager, unsigned& asked, unsigned& there) {
    __try { manager = W(W(base + kWorld) ? W(base + kWorld) + 8 : 0); asked = manager ? W(manager + 0x4370) : 0; there = manager ? W(manager + 0x84) : 0; return manager && asked <= 64 && there <= 64; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
struct Row { uint32_t id = 0, state = 0, modelState = 0; load_watch::Waits waits = load_watch::Waits::Unread; load_watch::Record r; char type[24] = {}; bool body = false; };
bool Read(uintptr_t base, uintptr_t m, unsigned i, Row& row) {
    using Is = bool(__thiscall*)(void*); using Uses = bool(__thiscall*)(void*, uint32_t);
    __try {
        row.id = W(m + 0x4374 + i * 8); const uintptr_t at = m + 0x230 + uintptr_t(W(m + 0x4378 + i * 8)) * 0x1D0;
        const auto count = W(m + 0x84); for (uint32_t b = 0; b < count && b < 64; ++b) { const auto body = W(W(m + 0x80) + b * 4); if (body && W(body + 0x50) == row.id) row.body = true; }
        for (unsigned k = 0; k + 1 < sizeof(row.type); ++k) { const char c = reinterpret_cast<const char*>(at + 0x70 + 0xA4)[k]; if (c < 0x20 || c > 0x7E) break; row.type[k] = c; }
        row.state = W(at); auto& r = row.r; r.flag = *reinterpret_cast<const uint8_t*>(at + 0x14) != 0; r.acknowledged = W(at + 0x10); r.players = W(W(W(m + 0x34)) + 0xAC4);
        auto* model = reinterpret_cast<void*>(uintptr_t(W(at + 0x18))); auto* animations = reinterpret_cast<void*>(uintptr_t(W(at + 0x20))); r.named = model && animations;
        if (r.named && r.flag) {
            row.modelState = W(W(uintptr_t(model) + 0x10) ? W(uintptr_t(model) + 0x10) + 0x40 : 0);
            r.model = reinterpret_cast<Is>(base + kModelLoaded)(model);
            if (r.model) r.animations = reinterpret_cast<Is>(base + kAnimationsLoaded)(animations);
            if (r.animations) { auto* shared = reinterpret_cast<void*>(uintptr_t(W(base + kShared)));
                r.shared = !reinterpret_cast<Uses>(base + kUsesShared)(animations, 6) || !shared || !W(uintptr_t(shared) + 8) || reinterpret_cast<Is>(base + kSharedLoaded)(shared); } }
        row.waits = load_watch::Reason(r); return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
void Around(uintptr_t base, uint32_t& step, uint32_t& held, uint32_t& saves) {
    __try { const auto world = W(base + kWorld); step = W(W(world + 0x48) + 8); held = W(W(base + kPause) + 4); saves = W(W(world + 0x78) + 0x820); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
void Say(uintptr_t base, uintptr_t m, unsigned asked, unsigned there, uint64_t ms) {
    char line[1500], one[200]; int n = 0; unsigned missing = 0; line[0] = 0;
    for (unsigned i = 0; i < asked && i < 24; ++i) {
        Row row; const bool ok = Read(base, m, i, row); if (ok && row.body) continue; ++missing;
        _snprintf_s(one, sizeof(one), _TRUNCATE, "%s id %u %s waits for %s (model %u, state %u, acknowledged %u of %u)", missing > 1 ? ";" : "", row.id, *row.type ? row.type : "?",
            load_watch::Name(ok ? row.waits : load_watch::Waits::Unread), row.modelState, row.state, row.r.acknowledged, row.r.players);
        if (n + int(std::strlen(one)) + 1 < int(sizeof(line))) { std::strcpy(line + n, one); n += int(std::strlen(one)); } }
    uint32_t step = 0, held = 0, saves = 0; Around(base, step, held, saves);
    char head[260]; _snprintf_s(head, sizeof(head), _TRUNCATE, "load watch: the level is there, %u characters are asked for, %u are there after %.0f s (generation %u, session step %u, world held %05X, save manager %X);",
        asked, there, double(ms) / 1000.0, CharacterSpawnGeneration(), step, held, saves);
    AIMP_WARN("%s%s", head, *line ? line : " none is missing");
    Lock l; said = std::string(head) + line; }
// Twin only ([twin] hold_bodies): the records' flags are taken back before the engine's poller sees them, so nobody ever acknowledges them.
void Hold(uintptr_t m, unsigned asked) { __try { for (unsigned i = 0; i < asked; ++i) *reinterpret_cast<uint8_t*>(m + 0x230 + uintptr_t(W(m + 0x4378 + i * 8)) * 0x1D0 + 0x14) = 0; } __except (EXCEPTION_EXECUTE_HANDLER) {} }
}
void LoadWatchFrame(uintptr_t base) {
    if (!base || !known) return; if (known < 0) { known = Known(base); hold = twin::HoldsBodies(); AIMP_INFO("load watch: installed=%d%s", known, hold ? " (twin: no body is made)" : ""); if (!known) return; }
    uintptr_t m = 0; unsigned asked = 0, there = 0; if (!Count(base, m, asked, there)) return;
    if (hold && !there) Hold(m, asked);
    const uint64_t t = GetTickCount64(); const bool say = watch.Step(CharacterSpawnGeneration(), asked, there, t);      // real time: the mod's own clock may stand still
    requests = asked; bodies = there; stuckMs = watch.over ? 0u : unsigned(watch.Ms(t));
    if (say || now.exchange(false)) Say(base, m, asked, there, watch.Ms(t));
}
std::string LoadWatchJson() {
    std::string text; { Lock l; text = said; } for (auto& c : text) if (c == '"' || c == '\\') c = '\'';
    char head[120]; _snprintf_s(head, sizeof(head), _TRUNCATE, "{\"requests\":%u,\"bodies\":%u,\"stuckMs\":%u,\"said\":\"", requests.load(), bodies.load(), stuckMs.load());
    return head + text + "\"}"; }
const char* LoadWatchTwinCommand(const std::string& command) { if (!twin::Active() || command != "twin-load-watch:now") return "load_watch_bad_argument"; now = true; return "load_watch_asked"; }
}
