#include "game/npc_held.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/full_player_copy.h"
#include "game/full_player_traversal.h"
#include "game/npc_ownership.h"
#include "game/npc_position_native.h"
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uint32_t kResolve = 0x5236A0, kAssignHandle = 0x673C0, kManager = 0x134EF40, kCritical = 0x134EF48;
constexpr uint32_t kEnded = 4;      // a command request's +2C: it is over
// npc: the Character; hold: his endless animation; scene: what plays on him at his release; gate: the LogicOnce that begins the release, fired once and
// kept by the save (entity E62738, fired byte +20). loose: the endless idle he ends up in when nothing holds him (loose, he takes the job at the
// warehouse door by himself: TASK_use_door_keypad_1.task_finished): it gives way.
struct Row { uint32_t npc[2], hold[2], scene[2], gate[2], loose[2]; const char* name; };
constexpr Row kRows[] = {{{0xB360341Cu, 0x46A05760u}, {0x1F0E926Bu, 0xB7E10908u}, {0x4602CD90u, 0xB7E10908u}, {0xD12FD0DAu, 0xB7E10908u}, {0x949B5C48u, 0xB7E10908u}, "M11_Pt01/Android_NPC_1"}};
uintptr_t image = 0;
bool Copy(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }
struct Seen { uintptr_t body = 0; uint32_t action = 0, request[2]{}, pairs[2][4]{}, ended[2]{}; float at[3]{}, logged[3]{}; uint32_t bornAt = 0, saidAt = 0, lines = 0, id = 0; };
Seen seen[_countof(kRows)]; npc_held::Policy policies[_countof(kRows)]; npc_held::Look looks[_countof(kRows)];
std::atomic<uint32_t> again{0}; const char* lastSaid = ""; uint32_t nextAt = 0;
uintptr_t BodyOf(void* manager, const uint32_t (&pair)[2]) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*); using Body = uintptr_t(__cdecl*)(void*);
    uintptr_t handle = 0, empty = 0, body = 0;
    reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, pair);
    if (handle) { body = reinterpret_cast<Body>(image + 0x4B4810)(&handle); reinterpret_cast<Assign>(image + kAssignHandle)(&handle, &empty); }
    return body;
}
// 1: the gate has fired, 0: not yet, -1: not loaded or another entity.
int Fired(void* manager, const uint32_t (&pair)[2]) {
    using Resolve = uintptr_t*(__thiscall*)(void*, uintptr_t*, const void*); using Assign = void*(__thiscall*)(void*, const void*);
    uintptr_t handle = 0, empty = 0; int out = -1; reinterpret_cast<Resolve>(image + kResolve)(manager, &handle, pair); if (!handle) return out;
    const auto e = Word(handle + 12); if (e && Word(e) == image + 0xE62738 && Word(e + 12) == pair[0]) out = (Word(e + 0x20) & 0xFF) != 0;
    reinterpret_cast<Assign>(image + kAssignHandle)(&handle, &empty); return out;
}
const Row* CommandOf(uintptr_t entity, const char** what) {
    const auto leaf = Word(entity + 12);
    for (const auto& r : kRows) if (r.hold[0] == leaf) { *what = "hold"; return &r; } else if (r.scene[0] == leaf) { *what = "scene"; return &r; }
    return nullptr;
}
using StartFn = bool(__thiscall*)(void*, uintptr_t*, uintptr_t*); StartFn stopOriginal = nullptr;
void Say(const char* verb, void* self, bool result, uintptr_t caller) {
    const char* what = nullptr; const auto* r = CommandOf(uintptr_t(self) - 0x20, &what); if (!r) return;
    AIMP_INFO("npc held: %s of the %s of %s: %d, from %X", verb, what, r->name, result, unsigned(caller - image));
}
bool __fastcall Stop(void* self, void*, uintptr_t* command, uintptr_t* trigger) { const auto from = uintptr_t(_ReturnAddress()); const bool r = stopOriginal(self, command, trigger); Say("stop", self, r, from); return r; }
bool tracing = false;
// The commands a body is in and is about to begin: +3570, +3574, the script pair of the command at +3C of the request.
void HeldStep(void* manager, unsigned i, uintptr_t body, uint32_t now) {
    const auto& r = kRows[i]; npc_held::Look l; l.there = body && (Word(body + 0x33C) & 0xffff) && !(Word(body + 0x294) >> 24);
    if (l.there) {
        int mine = -1; bool other = false;
        for (int k = 0; k < 2; ++k) {
            const uintptr_t request = Word(body + 0x3570 + 4 * k); if (!request || Word(request + 0x2C) == kEnded) continue;
            const uint32_t pair[2] = {Word(request + 0x3C), Word(request + 0x40)};
            if (pair[0] == r.hold[0] && pair[1] == r.hold[1]) mine = k; else other = other || pair[0] != r.loose[0] || pair[1] != r.loose[1];
        }
        const auto mode = Word(body + 0x2CF0); const int fired = Fired(manager, r.gate);
        l.holds = mine >= 0; l.busy = !l.holds && (other || mode == 9 || (mode == 5 && !Word(body + 0x3570))); l.released = fired != 0; l.own = !NpcOwnershipHeld(body);
        float at[3]{}; Copy(body + 0x70, at, 12); FullPlayerNativeContext c;
        const uintptr_t who[2] = {npc_position_native::NativePlayer(image, [](uintptr_t a, uint32_t* w) { return Copy(a, w, 4); }), FullPlayerCopyContext(c, false) ? uintptr_t(c.body) : 0};
        for (const auto b : who) { float p[3]{}; if (b && Copy(b + 0x70, p, 12)) l.playerM = (std::min)(l.playerM, std::hypot(p[0] - at[0], p[1] - at[1], p[2] - at[2])); }
    }
    looks[i] = l; if (!policies[i].Tick(l, now) || !Config::Get().npcHeldAgain) return;
    float at[3]{}; Copy(body + 0x70, at, 12);
    const char* why = FullPlayerTraversalStartOn(manager, body, r.hold[0], r.hold[1]); lastSaid = why ? why : "started"; if (!why) ++again;
    AIMP_WARN("npc held: %s stood loose at %.2f,%.2f,%.2f though nobody has released him yet: %s (%u so far, nearest player %.1f m)", r.name, at[0], at[1], at[2], why ? why : "he is given his animation again", again.load(), l.playerM);
}
void Trace(unsigned i, uintptr_t body) {
    auto& s = seen[i]; const auto now = GetTickCount();
    if (body != s.body) { if (s.body || body) AIMP_INFO("npc held: %s body %08X -> %08X", kRows[i].name, unsigned(s.body), unsigned(body)); s = {}; s.body = body; s.bornAt = now; }
    if (!body) return;
    Seen n = s; n.id = Word(body + 0x50); n.action = Word(Word(body + 0x36C)) - uint32_t(image); Copy(body + 0x70, n.at, 12);
    for (unsigned k = 0; k < 2; ++k) { n.request[k] = Word(body + 0x3570 + 4 * k); std::memset(n.pairs[k], 0, 16); n.ended[k] = 0; if (n.request[k]) { Copy(n.request[k] + 0x34, n.pairs[k], 16); n.ended[k] = Word(n.request[k] + 0x2C); } }
    const bool change = n.action != s.action || std::memcmp(n.request, s.request, 8) || std::memcmp(n.pairs, s.pairs, 32) || std::memcmp(n.ended, s.ended, 8);
    const float dx = n.at[0] - s.logged[0], dz = n.at[2] - s.logged[2], dy = n.at[1] - s.logged[1]; const bool moved = dx * dx + dy * dy + dz * dz > .25f;
    s = n; if (!(change || moved || now - s.saidAt > 15000) || s.lines > 400) return;
    ++s.lines; s.saidAt = now; std::memcpy(s.logged, s.at, 12);
    AIMP_INFO("npc held: %s id %u +%u ms at %.2f,%.2f,%.2f action %X | request %08X %08X:%08X %08X:%08X state %X | next %08X %08X:%08X state %X | flags %08X %08X",
        kRows[i].name, s.id, now - s.bornAt, s.at[0], s.at[1], s.at[2], s.action, s.request[0], s.pairs[0][0], s.pairs[0][1], s.pairs[0][2], s.pairs[0][3], s.ended[0],
        s.request[1], s.pairs[1][0], s.pairs[1][1], s.ended[1], Word(body + 0x2D8), Word(body + 0x42A8));
}
}
void NpcHeldInstall(uintptr_t base) {
    if (image || !base) return; image = base; if (Config::Get().npcHeldAgain) AIMP_INFO("npc held: characters who wait for their release get their place back"); tracing = twin::Active() && Config::Get().debugHeldTrace; if (!tracing) return;
    const bool b = HookFunction(reinterpret_cast<void*>(base + 0x12C9A0), reinterpret_cast<void*>(&Stop), reinterpret_cast<void**>(&stopOriginal));
    AIMP_INFO("npc held: trace on, stop hook %d", b);
}
void NpcHeldPhase(uintptr_t base, void* manager, unsigned mode) {
    if (!image || base != image || mode == 1 || mode == 2 || Word(base + kManager) != uintptr_t(manager)) return;
    const auto now = GetTickCount(); const bool look = int32_t(now - nextAt) >= 0; if (look) nextAt = now + 250; if (!look && !tracing) return;
    auto* c = reinterpret_cast<CRITICAL_SECTION*>(base + kCritical); EnterCriticalSection(c);
    for (unsigned i = 0; i < _countof(kRows); ++i) { uintptr_t body = 0; __try { body = BodyOf(manager, kRows[i].npc); if (tracing) Trace(i, body); if (look) HeldStep(manager, i, body, now); } __except (EXCEPTION_EXECUTE_HANDLER) {} }
    LeaveCriticalSection(c);
}
std::string NpcHeldJson() {
    char out[640]; const auto& s = seen[0]; const auto& l = looks[0];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"tracing\":%s,\"again\":%u,\"asked\":%u,\"said\":\"%s\",\"rows\":[{\"name\":\"%s\",\"id\":%u,\"body\":%u,\"root\":[%.3f,%.3f,%.3f],\"action\":\"%X\",\"command\":\"%08X:%08X\",\"there\":%s,\"own\":%s,\"released\":%s,\"holds\":%s,\"busy\":%s}]}",
        tracing ? "true" : "false", again.load(), policies[0].asked, lastSaid, kRows[0].name, s.id, unsigned(s.body), s.at[0], s.at[1], s.at[2], s.action, s.pairs[0][2], s.pairs[0][3],
        l.there ? "true" : "false", l.own ? "true" : "false", l.released ? "true" : "false", l.holds ? "true" : "false", l.busy ? "true" : "false");
    return out;
}
}