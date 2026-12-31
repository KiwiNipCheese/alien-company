#include "game/alien_steps.h"
#include "game/npc_walk_ahead.h"
#include "game/evaluated_pose_rig.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
constexpr uintptr_t kStep = 0x3918E0, kRegistry = 0x1307A48, kEntry = 0xB0, kCharacter = 0xEF5D80, kComponent = 0x11A0;
constexpr unsigned kEntries = 18, kAliens = 2;
using StepFn = void(__thiscall*)(void*, uint32_t);
StepFn original = nullptr;
struct Heard { uintptr_t body = 0; npc_walk_ahead::Gaps gaps; uint32_t stops = 0, action = 0, told = 0; } heard[kAliens];      // lock
uint32_t minuteAt = 0;
uintptr_t base = 0;
std::atomic<bool> tracing{false};
std::atomic<uintptr_t> aliens[kAliens]{};
SRWLOCK lock = SRWLOCK_INIT; FILE* file = nullptr; uint32_t flushed = 0;
struct Drawn { uintptr_t body = 0; evaluated_pose::Rig rig; uint32_t tried = 0; bool told = false; } drawn[kAliens];

bool Read(uintptr_t at, void* out, size_t n) { if (!at) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uint32_t Word(uintptr_t at) { uint32_t v = 0; Read(at, &v, 4); return v; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; Read(at, &v, 1); return v; }
float Float(uintptr_t at) { float v = 0; Read(at, &v, 4); return v; }
bool IsAlien(uintptr_t body) { return body && Word(body) == uint32_t(base + kCharacter) && Word(Word(body + 0x64) + 4) == 1; }
long long Now() { static LARGE_INTEGER second{}; if (!second.QuadPart) QueryPerformanceFrequency(&second); LARGE_INTEGER n; QueryPerformanceCounter(&n); return n.QuadPart * 1000 / (second.QuadPart / 1000); }

// What a row says of the body: owned by this machine, place, speed, the four plant times (28D670), the foot expected next and the two that are down (3C71B0's record),
// the action, the movement mode, hidden, paired, the steering speed.
void Body(char* out, size_t n, uintptr_t b) {
    const uintptr_t s = Word(b + 0x42A8), a = b + 0x3F0, action = Word(b + 0x36C);
    _snprintf_s(out, n, _TRUNCATE, "%08X,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%d,%u,%u,%u,%u,%u,%u,%u,%u,%.2f,%.2f", uint32_t(b), Byte(Word(b + 0x64) + 0x1F),
        Float(b + 0x70), Float(b + 0x74), Float(b + 0x78), Float(b + 0x174), Float(b + 0x184), Float(b + 0x1F4), Float(a + 0x37C), Float(a + 0x380), Float(a + 0x384), Float(a + 0x388),
        int(Word(b + 0x1340)), Byte(b + 0x1348), Byte(b + 0x1349), action ? Byte(action + 0x1A) : 255u, Word(b + 0x2CF0), Byte(b + 0x2D9), Byte(b + 0x297), Word(s + 8), Word(s + 0x194), Float(s + 4), std::hypot(Float(s + 0x1AC), Float(s + 0x1B4)));
}
void Line(const char* kind, const char* rest, uintptr_t body) {
    char b[512] = ""; Body(b, sizeof b, body);
    AcquireSRWLockExclusive(&lock); if (file) fprintf(file, "%s,%lld,%s,%s\n", kind, Now(), b, rest); ReleaseSRWLockExclusive(&lock);
}
void __fastcall StepHook(void* self, void*, uint32_t foot) {
    const uintptr_t body = Word(reinterpret_cast<uintptr_t>(self));
    if (tracing.load(std::memory_order_relaxed) && body) { char t[64]; _snprintf_s(t, sizeof t, _TRUNCATE, "%u,%lu", foot, GetCurrentThreadId()); Line("step", t, body); }
    if (body && !Byte(body + 0x2D9)) {
        uint32_t gap = 0; bool twice = false, tell = false; const uint32_t now = GetTickCount();
        AcquireSRWLockExclusive(&lock);
        for (auto& h : heard) if (h.body == body) { gap = now - h.gaps.last; twice = h.gaps.Step(now); tell = twice && h.told < 3; h.told += tell; break; }
        ReleaseSRWLockExclusive(&lock);
        if (tell) { const uintptr_t s = Word(body + 0x42A8), a = Word(body + 0x36C);
            AIMP_INFO("Alien step doubled: %u ms after the one before; %s, action %u, at %.1f m/s, asked for %.1f, %.2f m left to walk", gap, Byte(Word(body + 0x64) + 0x1F) ? "own" : "the host's",
                a ? Byte(a + 0x1A) : 255u, Float(body + 0x184), std::hypot(Float(s + 0x1AC), Float(s + 0x1B4)), Float(s + 4)); }
    }
    original(self, foot);
}
}

void AlienStepsPosted(uint32_t event, uintptr_t object, uint32_t playing, uintptr_t caller) {
    if (!tracing.load(std::memory_order_relaxed) || !object) return;
    for (auto& slot : aliens) {
        const uintptr_t body = slot.load(); if (!body) continue;
        for (unsigned i = 0; i < 4; ++i) if (Word(body + kComponent + 0x180 + 4 * i) == object) {
            char t[96]; _snprintf_s(t, sizeof t, _TRUNCATE, "%08X,%u,%u,%06X", event, i, playing ? 1u : 0u, uint32_t(caller - base)); Line("post", t, body); return;
        }
    }
}
// For the log: how many footfalls the Aliens here made and how many of them came twice.
static void Minute(const uintptr_t (&found)[kAliens]) {
    struct { uint32_t steps, doubled, stops; bool owned; } out[kAliens]{}; const uint32_t now = GetTickCount(); bool due = false;
    AcquireSRWLockExclusive(&lock);
    if (!minuteAt) minuteAt = now | 1;
    due = now - minuteAt >= 60000; if (due) minuteAt = now | 1;
    for (unsigned i = 0; i < kAliens; ++i) {
        auto& h = heard[i]; if (h.body != found[i]) { h = {}; h.body = found[i]; }
        if (!h.body) continue;
        const uintptr_t at = Word(h.body + 0x36C); const uint32_t action = at ? Byte(at + 0x1A) : 255u; h.stops += action == 59 && h.action != 59; h.action = action;
        if (due) { out[i] = {h.gaps.steps, h.gaps.doubled, h.stops, Byte(Word(h.body + 0x64) + 0x1F) != 0}; h.gaps.Minute(); h.stops = h.told = 0; }
    }
    ReleaseSRWLockExclusive(&lock);
    for (const auto& o : out) if (o.steps || o.stops) AIMP_INFO("Alien steps, last minute: %s, %u footfalls, %u of them within %u ms of the one before; it came to a stop %u times", o.owned ? "own" : "the host's", o.steps, o.doubled, npc_walk_ahead::kDoubledMs, o.stops);
}
void AlienStepsFrame() {
    if (!original) return;
    uintptr_t found[kAliens]{}; unsigned n = 0;
    for (unsigned i = 0; i < kEntries && n < kAliens; ++i) { const uintptr_t body = Word(base + kRegistry + i * kEntry); if (IsAlien(body)) found[n++] = body; }
    Minute(found);
    if (!tracing.load(std::memory_order_relaxed)) return;
    for (unsigned i = 0; i < kAliens; ++i) {
        aliens[i] = found[i]; auto& d = drawn[i]; const uintptr_t body = found[i]; if (!body) { d.body = 0; continue; }
        const uint32_t now = GetTickCount();
        if ((d.body != body || !evaluated_pose::Still(body, d.rig, Word)) && now - d.tried > 1000) { d.tried = now; d.body = evaluated_pose::Read(base, body, d.rig, Word, Read) ? body : 0; }
        std::string rest;
        if (d.body == body && evaluated_pose::Still(body, d.rig, Word)) {
            if (!d.told) { d.told = true; for (unsigned k = 0; k < d.rig.count; ++k) { bones::Trs t; if (Read(d.rig.model + k * sizeof t, &t, sizeof t)) { char r[128]; _snprintf_s(r, sizeof r, _TRUNCATE, "%u,%08X,%d,%.3f,%.3f,%.3f", k, d.rig.hashes[k], d.rig.parents[k], t.t[0], t.t[1], t.t[2]); Line("bone", r, body); } } }
            // The four lowest bones tell which are the feet; both feet by the names the people's skeleton has as well.
            for (unsigned k = 0; k < d.rig.count; ++k) if (d.rig.hashes[k] == 0x316AC3F4 || d.rig.hashes[k] == 0x110B8659) {
                bones::Trs t; if (Read(d.rig.model + k * sizeof t, &t, sizeof t)) { char r[96]; _snprintf_s(r, sizeof r, _TRUNCATE, "%s%u,%.3f,%.3f,%.3f", rest.empty() ? "" : ",", d.rig.hashes[k] == 0x110B8659 ? 1u : 0u, t.t[0], t.t[1], t.t[2]); rest += r; } }
        }
        Line("frame", rest.c_str(), body);
    }
    const uint32_t now = GetTickCount();
    if (now - flushed > 1000) { flushed = now; AcquireSRWLockExclusive(&lock); if (file) fflush(file); ReleaseSRWLockExclusive(&lock); }
}
void AlienStepsInstall(uintptr_t image) {
    if (base) return; base = image;
    const uint8_t want[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0, 0x81, 0xEC, 0xE4, 0x00, 0x00, 0x00}; uint8_t got[sizeof want]{};
    if (!Read(base + kStep, got, sizeof got) || std::memcmp(got, want, sizeof want)) { AIMP_WARN("alien steps: retail signature differs; not watched"); return; }
    if (!HookFunction(reinterpret_cast<void*>(base + kStep), reinterpret_cast<void*>(&StepHook), reinterpret_cast<void**>(&original))) { AIMP_WARN("alien steps: no hook"); return; }
    if (Config::Get().debugAlienStepTrace && twin::Active()) {
        const std::string path = std::string(twin::ModuleDirectory()) + "\\aimp-agent\\step-trace-alien.csv";
        file = _fsopen(path.c_str(), "w", _SH_DENYNO);
        if (file) { fprintf(file, "kind,us,body,owned,x,y,z,yaw,speed,vz,t0a,t0b,t1a,t1b,next,down0,down1,action,mode,hidden,paired,steer,gait,left,asked,extra\n"); tracing = true; }
    }
    AIMP_INFO("alien steps: watched, trace=%d", tracing.load());
}
}
