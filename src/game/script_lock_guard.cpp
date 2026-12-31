#include "game/script_lock_guard.h"
#include "game/script_lock_policy.h"
#include "game/load_watch.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t kLockRva = 0x134EF48, kEnterRva = 0x51E1B0, kFrameRva = 0x3A8460;
constexpr unsigned kLooks = 3, kWords = 1024, kHandlers = 14, kTold = 28;
struct Tally { std::atomic<uint32_t> tid{0}, faults{0}; };
Tally tally[16];
struct Look { std::atomic<unsigned> state{0}; uint32_t tid, eip, esp, held, handlers, words, record[kHandlers], handler[kHandlers], word[kWords]; };
Look looks[kLooks]; std::atomic<unsigned> looked{0}; unsigned told = 0;
std::atomic<uintptr_t> image{0}; std::atomic<unsigned> lever{0};
SRWLOCK lock = SRWLOCK_INIT; script_lock::Guard guard;
using FrameFn = uint32_t(__thiscall*)(void*); FrameFn originalFrame = nullptr;

CRITICAL_SECTION* ScriptLock() { const auto b = image.load(); return b ? reinterpret_cast<CRITICAL_SECTION*>(b + kLockRva) : nullptr; }
// 51E1B0 enters it: push esi; push <the lock>. Another build of the game: the guard stays off.
uintptr_t Known() {
    const auto b = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    __try { const auto* p = reinterpret_cast<const uint8_t*>(b + kEnterRva); return p[0] == 0x56 && p[1] == 0x68 && *reinterpret_cast<const uint32_t*>(p + 2) == uint32_t(b + kLockRva) ? b : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; } }
// How often the calling thread holds it. Only its own: another one's count is never read as ours, and never touched.
unsigned HeldByMe() {
    const auto* cs = ScriptLock(); if (!cs || !cs->DebugInfo) return 0;
    return reinterpret_cast<uintptr_t>(cs->OwningThread) == GetCurrentThreadId() && cs->RecursionCount > 0 ? unsigned(cs->RecursionCount) : 0u; }
uint32_t FaultsOf(uint32_t tid) { for (auto& t : tally) if (t.tid.load() == tid) return t.faults.load(); return 0; }

bool CodeAfterCall(uint32_t at) {      // the word is a return address: code, and a call right before it
    __try {
        MEMORY_BASIC_INFORMATION m{}; if (!VirtualQuery(reinterpret_cast<void*>(uintptr_t(at)), &m, sizeof(m)) || m.Type != MEM_IMAGE || !(m.Protect & 0xF0)) return false;
        const auto* p = reinterpret_cast<const uint8_t*>(uintptr_t(at));
        return p[-5] == 0xE8 || (p[-2] == 0xFF && (p[-1] & 0x38) == 0x10) || (p[-3] == 0xFF && (p[-2] & 0x38) == 0x10) || (p[-6] == 0xFF && (p[-5] & 0x38) == 0x10);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
void Name(uint32_t at, char* out, size_t size) {
    HMODULE m = nullptr; char path[MAX_PATH] = "?"; const char* name = path;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCSTR>(uintptr_t(at)), &m) && m &&
        GetModuleFileNameA(m, path, MAX_PATH)) if (const char* s = strrchr(path, '\\')) name = s + 1;
    _snprintf_s(out, size, _TRUNCATE, "%s+%X", name, m ? at - unsigned(reinterpret_cast<uintptr_t>(m)) : at); }
void Tell(const Look& k) {
    char line[1400], one[MAX_PATH + 16]; int n = 0;
    for (unsigned i = 0, shown = 0; i < k.words && shown < kTold; ++i) if (CodeAfterCall(k.word[i])) {
        Name(k.word[i], one, sizeof(one)); n += (std::max)(0, _snprintf_s(line + n, sizeof(line) - n, _TRUNCATE, " %X:%s", i * 4, one)); ++shown; if (n > int(sizeof(line)) - 80) break; }
    AIMP_WARN("engine fault: way in (stack offset:return address), script lock held %u time(s) by thread %u:%s", k.held, k.tid, n ? line : " none"); n = 0;
    for (unsigned i = 0; i < k.handlers; ++i) { Name(k.handler[i], one, sizeof(one));
        n += (std::max)(0, _snprintf_s(line + n, sizeof(line) - n, _TRUNCATE, " %X:%s", k.record[i] - k.esp, one)); }
    AIMP_WARN("engine fault: handlers above it (stack offset:handler):%s", n ? line : " none"); }
bool Break(uintptr_t base) {      // the twin's lever: a fault with the lock held, caught as the real ones are
    __try {
        uint32_t nobody[4] = {}, out[4] = {}; EnterCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base + kLockRva));
        reinterpret_cast<void*(__thiscall*)(void*, void*, uint32_t, uint32_t)>(base + 0x4C3580)(nobody, out, 0, 0);      // "where is it?" of an object without a body
        LeaveCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base + kLockRva)); return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return true; } }
}

unsigned ScriptLockHeld() { return HeldByMe(); }
void ScriptLockGiveBack(unsigned before) { for (unsigned n = HeldByMe(); n > before; --n) LeaveCriticalSection(ScriptLock()); }

void ScriptLockFault(uintptr_t, const _CONTEXT& c) {
    const uint32_t me = GetCurrentThreadId();
    for (auto& t : tally) { uint32_t free = 0; if (t.tid.load() == me || t.tid.compare_exchange_strong(free, me)) { ++t.faults; break; } }
    const unsigned n = looked.fetch_add(1); if (n >= kLooks) return;
    auto& k = looks[n]; k.tid = me; k.eip = c.Eip; k.esp = c.Esp; k.held = HeldByMe(); k.handlers = k.words = 0;
    const uint32_t top = __readfsdword(4);
    for (uint32_t r = __readfsdword(0); r != 0xFFFFFFFF && r && r < top && k.handlers < kHandlers; r = *reinterpret_cast<uint32_t*>(uintptr_t(r)))
        if (r >= c.Esp) { k.record[k.handlers] = r; k.handler[k.handlers++] = *reinterpret_cast<uint32_t*>(uintptr_t(r) + 4); }
    for (uint32_t a = c.Esp & ~3u; a + 4 <= top && k.words < kWords; a += 4) k.word[k.words++] = *reinterpret_cast<uint32_t*>(uintptr_t(a));
    k.state.store(1); }
// From the first frame on: what is usual here has to be known before the first fault.
static void Boundary() {
    while (told < kLooks && looks[told].state.load() == 1) Tell(looks[told++]);
    const uint32_t me = GetCurrentThreadId(); const unsigned held = HeldByMe();
    AcquireSRWLockExclusive(&lock); const unsigned over = guard.Boundary(me, held, FaultsOf(me)); ReleaseSRWLockExclusive(&lock);
    if (!over) return;
    if (!Config::Get().ownershipScriptLockGuard) { AIMP_WARN("script lock: this thread holds it %u time(s) more than usual after a fault; left alone (script_lock_guard = 0)", over); return; }
    for (unsigned i = 0; i < over; ++i) LeaveCriticalSection(ScriptLock());
    AIMP_WARN("script lock: a fault left it held %u time(s) by this thread; given back, now %u", over, HeldByMe()); }
// 3DB220, the game's main loop, calls it once a frame, with no lock of the scripts held; it ends in the batches that wait for the workers (3902C2). Not at the
// picture: on a player's PC another thread presents than the one that runs the scripts.
static uint32_t __fastcall Frame(void* self, void*) {
    Boundary(); LoadWatchFrame(image.load()); const auto result = originalFrame(self);
    if (lever.load()) for (unsigned n = lever.exchange(0); n; --n) Break(image.load());      // the twin's faults: late in this frame, as a level's teardown
    return result; }
void ScriptLockInstall() {
    const auto base = Known(); const uint8_t entry[] = {0x51, 0x53, 0x55, 0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x4C, 0xFF, 0x57, 0x0F, 0x84}; bool same = false;
    __try { same = base && !std::memcmp(reinterpret_cast<const void*>(base + kFrameRva), entry, sizeof(entry)); } __except (EXCEPTION_EXECUTE_HANDLER) { same = false; }
    if (same) image.store(base);
    const bool on = same && HookFunction(reinterpret_cast<void*>(base + kFrameRva), reinterpret_cast<void*>(&Frame), reinterpret_cast<void**>(&originalFrame));
    if (!on) image.store(0);
    AIMP_INFO("script lock: frame hook (3A8460)=%d, script_lock_guard=%d", on, Config::Get().ownershipScriptLockGuard); }
const char* ScriptLockTwinFault(const std::string& count) {
    const int n = std::atoi(count.c_str()); if (!twin::Active() || n < 1 || n > 9) return "engine_fault_bad_argument"; lever = unsigned(n); return "engine_fault_queued"; }
std::string ScriptLockJson() {
    char out[200]; AcquireSRWLockShared(&lock); _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"on\":%s,\"faults\":%u,\"givenBack\":%u,\"times\":%u,\"threads\":%u}",
        Config::Get().ownershipScriptLockGuard ? "true" : "false", looked.load(), guard.given, guard.times, guard.count); ReleaseSRWLockShared(&lock); return out; }
}  // namespace aimp
