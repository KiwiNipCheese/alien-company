#include "game/ragdoll_pose.h"
#include "game/npc_pose_native.h"
#include "core/frame_cost.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>

namespace aimp { namespace {
namespace rp = ragdoll_pose;
constexpr uintptr_t kDrive = 0x299950, kBody = 0x1013974;
constexpr unsigned kSlots = 24, kIdleMs = 2000, kSnapEveryMs = 500, kSnapTries = 3, kSayEveryMs = 10000;
uintptr_t base = 0;
bool installed = false;
using DriveFn = void(__thiscall*)(void*);
DriveFn original = nullptr;
std::atomic<bool> on{true};
std::atomic<uint32_t> rounds{0}, held{0}, alienRounds{0}, alienHeld{0}, alienLongest{0}, set{0}, broken{0}, snaps{0}, faults{0}, longest{0}, breakKind{0};
std::atomic<uint32_t> saidAt{0};
char last[200] = "";            // written by the character update's thread, read by the status: a torn line at worst
SRWLOCK lastLock = SRWLOCK_INIT;

uint32_t& Word(uintptr_t at) { return *reinterpret_cast<uint32_t*>(at); }
uint8_t& Byte(uintptr_t at) { return *reinterpret_cast<uint8_t*>(at); }
float* Floats(uintptr_t at) { return reinterpret_cast<float*>(at); }
// A pose with all its arrays of one size. Every caller reads under __try.
bool View(uintptr_t pose, rp::Pose& out) {
    if (!pose || !Word(pose)) return false;
    out.count = Word(pose + 0x14);
    if (!out.count || out.count > bones::MaxBones || Word(pose + 8) != out.count || Word(pose + 0x20) != out.count) return false;
    out.local = reinterpret_cast<bones::Trs*>(Word(pose + 4)); out.model = reinterpret_cast<bones::Trs*>(Word(pose + 0x10));
    out.flags = &Word(pose + 0x1C); out.flags = reinterpret_cast<uint32_t*>(Word(pose + 0x1C)); out.sync = &Byte(pose + 0x28);
    return out.local && out.model && out.flags;
}

struct Slot { std::atomic<uintptr_t> animator{0}; std::atomic<uint32_t> at{0}; uintptr_t pose = 0; uint32_t run = 0; rp::Hold hold; };
Slot slots[kSlots];
// Different characters are worked out on different threads at the same time, one character never on two.
Slot* Find(uintptr_t animator, bool take) {
    for (auto& s : slots) if (s.animator.load(std::memory_order_acquire) == animator) return &s;
    if (!take) return nullptr;
    const uint32_t now = GetTickCount();
    for (auto& s : slots) {
        auto was = s.animator.load(std::memory_order_acquire);
        if (was && now - s.at.load(std::memory_order_relaxed) < kIdleMs) continue;
        s.at = now;
        if (s.animator.compare_exchange_strong(was, animator)) { s.hold.Forget(); return &s; }
    }
    return nullptr;
}
void Before(uintptr_t animator) {
    const uint32_t flags = Byte(animator + 0x3CC);
    if (!Word(animator + 0x324) || !(flags & 0x20) || (flags & 0x18)) return;       // no ragdoll, or its pose is not mapped back
    auto* s = Find(animator, true); if (!s) return;
    const uintptr_t pose = Word(animator + 0x24C); rp::Pose view;
    if (!View(pose, view)) { s->hold.Forget(); return; }
    const uint32_t run = Word(animator + 0x300);
    if (s->pose != pose || s->run != run) s->hold.Forget();
    s->pose = pose; s->run = run; s->at = GetTickCount();
    ++rounds;
    const bool back = s->hold.Before(view, on.load(std::memory_order_relaxed)); if (back) ++held;
    // The Alien by itself, for the tests: a wait much longer than a tenth of a second would be a pose that stands still.
    if (const uintptr_t owner = Word(animator + 0x730); owner && Word(Word(owner + 0x64) + 4) == 1) {
        ++alienRounds; if (back) ++alienHeld; if (s->hold.rounds > alienLongest) alienLongest = s->hold.rounds; }
    for (uint32_t was = longest; s->hold.rounds > was && !longest.compare_exchange_weak(was, s->hold.rounds);) {}
}
void After(uintptr_t animator) {
    auto* s = Find(animator, false); if (!s) return;
    const uint32_t run = Word(animator + 0x300); rp::Pose view;
    if (Word(animator + 0x24C) != s->pose || run != s->run + 1 || !View(s->pose, view)) { s->hold.Forget(); return; }
    s->hold.After(view); s->run = run;
}

struct Seen { rp::Healed healed; bool away = false, lost = false, snapped = false; uint32_t id = 0, kind = 0; char bone[32] = ""; };
bool Keyframed(uintptr_t body) { const auto t = Byte(body + 0xE8); return t == 4 || t == 5; }
void Check(uintptr_t rag, Seen& seen) {
    if (!Byte(rag + 0x13A) || !Byte(rag + 0x13B)) return;        // what 299950 asks itself
    const uintptr_t pose = Word(rag + 0xC), instance = Word(rag + 0x80), owner = Word(rag + 8); rp::Pose view;
    if (!instance || !owner || !View(pose, view)) return;
    const uintptr_t skeleton = Word(pose), bodies = Word(instance + 8), map = Word(instance + 0x20);
    const unsigned count = view.count, owned = Word(instance + 0xC);
    if (!bodies || !map || Word(skeleton + 0x1C) != count || Word(skeleton + 0x28) != count || Word(instance + 0x24) != count) return;
    const auto body = [&](unsigned i) -> uintptr_t {
        const auto n = int32_t(Word(map + 4 * i)); if (n < 0 || unsigned(n) >= owned) return 0;
        const uintptr_t b = Word(bodies + 4 * unsigned(n)); return b && Word(b) == base + kBody ? b : 0;
    };
    const auto* parents = reinterpret_cast<const int16_t*>(Word(skeleton + 0xC));
    const auto* reference = reinterpret_cast<const bones::Trs*>(Word(skeleton + 0x24));
    if (!parents || !reference) return;
    for (unsigned i = 0; i < count; ++i) if (parents[i] < -1 || parents[i] >= int(i)) return;
    seen.id = Word(owner + 0x50); seen.kind = Word(Word(owner + 0x64) + 4);
    if (seen.kind && breakKind.load() == seen.kind) {            // twin lever: as it was before
        breakKind = 0; unsigned n = 0;
        for (unsigned i = count; i-- > 0 && n < 6;) if (const auto b = body(i); b && Keyframed(b) && parents[i] >= 0) {
            view.local[i].t[0] = n < 2 ? NAN : 1e5f * float(n); view.flags[i] |= rp::ModelDirty; view.sync[0] = 0; ++n; }
    }
    if (!on.load(std::memory_order_relaxed)) return;
    seen.healed = rp::Heal(view, parents, reference, [&](unsigned i) { const auto b = body(i); return b && !Keyframed(b); });
    if (seen.healed.bone >= 0) {
        const uintptr_t name = Word(Word(skeleton + 0x18) + 8 * unsigned(seen.healed.bone)) & ~1u;
        if (name) strncpy_s(seen.bone, reinterpret_cast<const char*>(name), _TRUNCATE);
    }
    const float* root = Floats(rag + 0x20);
    if (!rp::Finite(root, 3)) return;
    for (unsigned i = 0; i < count && !seen.away; ++i) if (const auto b = body(i)) {
        const float* at = Floats(b + 0x120); const float d[3] = {at[0] - root[0], at[1] - root[1], at[2] - root[2]};
        seen.lost = !rp::Finite(at, 3) || !rp::Finite(Floats(b + 0x1B0), 3) || !rp::Finite(Floats(b + 0x1C0), 3);
        // Far away, but a number: only of NPCs. The partner's body is parked while it is down, and its ragdoll with it (tail_after_down_host).
        seen.away = seen.lost || (seen.kind && !(rp::Length(d) < rp::kFarM));
    }
    // Not on every frame, and not for ever: what lies far away after kSnapTries is where the game wants it. Sound for once, and the count begins anew.
    struct Try { uintptr_t rag = 0; uint32_t at = 0, times = 0; }; static Try tries[8]; const uint32_t now = GetTickCount();
    Try* mine = nullptr; for (auto& t : tries) if (t.rag == rag) mine = &t;
    if (!seen.healed.broken && !seen.away) { if (mine && now - mine->at > kSnapEveryMs) *mine = {}; return; }
    if (!mine) { mine = &tries[0]; for (auto& t : tries) if (!t.rag || now - t.at > now - mine->at) { mine = &t; if (!t.rag) break; } *mine = {rag, now - kSnapEveryMs, 0}; }
    if (now - mine->at < kSnapEveryMs || (mine->times >= kSnapTries && !seen.healed.broken)) return;
    mine->at = now; ++mine->times; seen.snapped = true;
    Byte(rag + 0x144) = 1;                                       // as 28D0F0: 293060 at the end of this very update
}
// The Alien's tail. Its attack EAE5D0 hears two animation events: RAGDOLL_TAIL_OFF (2769D0 -> 28D820: ragdoll+142,
// animator+3CC bit 20 off: the tail follows the clip) and RAGDOLL_TAIL_ON (-> 28D7F0). An attack that is cut short between the two never gives the tail back:
// its destructor 25B190 does not, those of the scripted animation EADB58 and of EADCE8 do. Retail always loads after a kill; a player that goes down instead
// cuts every kill short. So: off, and for a second nobody there who may hold it off -> 28D7F0.
constexpr uintptr_t kTailOn = 0x28D7F0, kTailHolders[] = {0xEAE5D0, 0xEADB58, 0xEADCE8};
constexpr uint32_t kTailMs = 1000;
std::atomic<uint32_t> tails{0};
struct Tail { uintptr_t rag = 0; uint32_t since = 0; } tailsOff[4];
bool TailHeld(uintptr_t body) {
    for (unsigned i = 0; i < 13; ++i) {                          // the action, and the two times six beside it
        const uintptr_t action = Word(body + 0x36C + 4 * i); if (!action) continue;
        for (const auto holder : kTailHolders) if (Word(action) == base + holder) return true;
    }
    return false;
}
bool TailBack(uintptr_t rag) {
    const uintptr_t owner = Word(rag + 8); if (!owner || Word(Word(owner + 0x64) + 4) != 1) return false;     // Alien only
    const uintptr_t animator = owner + 0x3F0; if (Word(animator + 0x324) != rag) return false;
    Tail* mine = nullptr; for (auto& t : tailsOff) if (t.rag == rag) mine = &t;
    if (Byte(rag + 0x142) != 1 || (Byte(animator + 0x3CC) & 0x20) || TailHeld(owner)) { if (mine) *mine = {}; return false; }
    const uint32_t now = GetTickCount();
    if (!mine) { mine = &tailsOff[0]; for (auto& t : tailsOff) if (!t.rag || now - t.since > now - mine->since) mine = &t; *mine = {rag, now}; return false; }
    if (now - mine->since < kTailMs) return false;
    *mine = {}; reinterpret_cast<void(__thiscall*)(uintptr_t)>(base + kTailOn)(animator); return true;
}
// Every part of a ragdoll collides with the world again: not stuck (+88 -> +18), layer 0xF, and Havok is told (743AD0), as 2A00B0 does it in this same update.
void Collide(uintptr_t rag) {
    const uintptr_t instance = Word(rag + 0x80), state = Word(rag + 0x88), world = Word(base + 0x130791C);
    if (!Byte(rag + 0x13A) || !instance || !state || !world) return;
    const uintptr_t bodies = Word(instance + 8), map = Word(instance + 0x20), skeleton = Word(instance + 0x2C), stuck = Word(state + 0x18);
    const unsigned count = skeleton ? Word(skeleton + 0x1C) : 0, owned = Word(instance + 0xC);
    if (!bodies || !map || !stuck || !count || count > bones::MaxBones || Word(state + 0x1C) != count) return;
    for (unsigned i = 0; i < count; ++i) {
        const auto n = int32_t(Word(map + 4 * i)); if (n < 0 || unsigned(n) >= owned) continue;
        const uintptr_t part = Word(bodies + 4 * unsigned(n)); if (!part || Word(part) != base + kBody) continue;
        Word(stuck + 4 * i) = 0;
        const uint32_t layer = Word(part + 0x2C); if ((layer & 0x1F) == 0xF) continue;
        Word(part + 0x2C) = (layer & 0xFFFF7FEF) | 0xF;
        if (Word(part + 8)) reinterpret_cast<void(__thiscall*)(uintptr_t, uintptr_t, uint32_t, uint32_t)>(base + 0x743AD0)(world, part, 0, 1);
    }
    Byte(rag + 0x145) = 1; Byte(rag + 0x13E) = 0;
}
// 299950 (thiscall ragdoll; ret): drives the keyframed bodies towards the ragdoll pose.
void __fastcall Drive(void* rag, void*) {
    Seen seen; bool fault = false, tail = false;
    {
        frame_cost::Scope cost(frame_cost::Part::NpcHooks);
        [&] { __try { Check(reinterpret_cast<uintptr_t>(rag), seen); if (on.load(std::memory_order_relaxed)) tail = TailBack(reinterpret_cast<uintptr_t>(rag)); } __except (EXCEPTION_EXECUTE_HANDLER) { fault = true; } }();
    }
    if (fault) ++faults;
    if (tail) { ++tails; AIMP_INFO("skeleton: the Alien's attack was cut short, its tail moves by itself again (%u times so far)", tails.load()); }
    set += seen.healed.set; if (seen.healed.broken) ++broken; if (seen.snapped) ++snaps;
    if (seen.snapped) {
        char line[200];
        if (seen.healed.broken) _snprintf_s(line, sizeof(line), _TRUNCATE, "NPC id %u kind %u: %u bones were out of place, first %s (%.3g m long instead of %.2f)", seen.id, seen.kind,
                                            seen.healed.broken, seen.bone, seen.healed.length, seen.healed.want);
        else _snprintf_s(line, sizeof(line), _TRUNCATE, "NPC id %u kind %u: a body of it lay more than %.0f m away", seen.id, seen.kind, rp::kFarM);
        AcquireSRWLockExclusive(&lastLock); strcpy_s(last, line); ReleaseSRWLockExclusive(&lastLock);
        const uint32_t now = GetTickCount(); uint32_t was = saidAt;
        if ((!was || now - was > kSayEveryMs) && saidAt.compare_exchange_strong(was, now ? now : 1))
            LogWrite(seen.healed.broken ? "WARN" : "INFO", "skeleton: %s; set right, its bodies are put back on it (%u times so far)", line, snaps.load());
    }
    original(rag);
    if (NpcPoseDropWantsCollision(reinterpret_cast<uintptr_t>(rag)))
        [&] { __try { Collide(reinterpret_cast<uintptr_t>(rag)); } __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; } }();
}
}

bool RagdollPoseInstall() {
    if (installed) return true;
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // push ebp; mov ebp,esp; and esp,-10; sub esp,44; push ebx; push esi; mov esi,ecx; cmp byte [esi+13B],0. And 2B35B8: the flag that sets the bodies on the pose.
    const uint8_t drive[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x83, 0xEC, 0x44, 0x53, 0x56, 0x8B, 0xF1, 0x80, 0xBE, 0x3B, 0x01, 0, 0, 0};
    const uint8_t caller[] = {0xE8, 0x98, 0x63, 0xFE, 0xFF, 0x80, 0xBE, 0x44, 0x01, 0, 0, 0, 0x74, 0x0E, 0x8B, 0xCE, 0xE8};
    bool same = false;
    __try { same = !std::memcmp(reinterpret_cast<const void*>(base + kDrive), drive, sizeof(drive)) && !std::memcmp(reinterpret_cast<const void*>(base + 0x2B35B3), caller, sizeof(caller)); }
    __except (EXCEPTION_EXECUTE_HANDLER) { same = false; }
    const uint8_t tailOn[] = {0x8B, 0x81, 0x24, 0x03, 0, 0, 0x85, 0xC0, 0x74, 0x18, 0xB2, 0x20};
    __try { same = same && !std::memcmp(reinterpret_cast<const void*>(base + kTailOn), tailOn, sizeof(tailOn)); } __except (EXCEPTION_EXECUTE_HANDLER) { same = false; }
    installed = same && HookFunction(reinterpret_cast<void*>(base + kDrive), reinterpret_cast<void*>(&Drive), reinterpret_cast<void**>(&original));
    if (installed) AIMP_INFO("skeletons: ragdoll hook (299950)=1, steady=%d", on.load());
    else AIMP_WARN("skeletons: not recognised; at more than 100 frames a second a far character's body can fly apart");
    return installed;
}
void RagdollPoseSetOn(bool value) { on = value; }
void RagdollPoseBefore(uintptr_t animator) {
    if (!installed || !animator) return;
    __try { Before(animator); } __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; }
}
void RagdollPoseAfter(uintptr_t animator) {
    if (!installed || !animator) return;
    __try { After(animator); } __except (EXCEPTION_EXECUTE_HANDLER) { ++faults; }
}
std::string RagdollPoseJson() {
    char line[200]; AcquireSRWLockShared(&lastLock); strcpy_s(line, last); ReleaseSRWLockShared(&lastLock);
    char out[520];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"installed\":%s,\"steady\":%s,\"rounds\":%u,\"held\":%u,\"longestWait\":%u,\"alien\":{\"rounds\":%u,\"held\":%u,\"longestWait\":%u},\"bonesSet\":%u,\"broken\":%u,\"snaps\":%u,\"tails\":%u,\"faults\":%u,\"last\":\"%s\"}",
        installed ? "true" : "false", on.load() ? "true" : "false", rounds.load(), held.load(), longest.load(), alienRounds.load(), alienHeld.load(), alienLongest.load(), set.load(), broken.load(), snaps.load(), tails.load(), faults.load(), line);
    return out;
}
const char* RagdollPoseTwinCommand(const std::string& command) {
    if (!installed) return "ragdoll_hook_unavailable";
    if (command == "twin-ragdoll-steady:0" || command == "twin-ragdoll-steady:1") { on = command.back() == '1'; return "ragdoll_set"; }
    if (command.rfind("twin-ragdoll-break:", 0) == 0) { const int kind = atoi(command.c_str() + 19); if (kind <= 0) return "ragdoll_break_refused"; breakKind = uint32_t(kind); return "ragdoll_break_set"; }
    return "ragdoll_command_unknown";
}
}
