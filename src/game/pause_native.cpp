#include "game/pause_native.h"
#include "game/running_screens.h"
#include "core/code_signature.h"
#include "core/log.h"

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {

// Retail AI.exe dde66521..., RVAs (pause_native.h).
constexpr uintptr_t kEventQueueRva = 0x1358298;     // VA 1758298
constexpr uintptr_t kQueuePostRva = 0x58FB90;
constexpr uintptr_t kControllerRva = 0x12F194C;     // pointer to the pause controller
constexpr uintptr_t kRegistryRva = 0x134A78C;       // pointer to the UI screen registry
constexpr uintptr_t kFindScreenRva = 0x410420;
constexpr uintptr_t kPauseRequestRva = 0x3821C0;    // verified only: reached through event 1
constexpr uintptr_t kMenuCloseRva = 0x405FE0;
constexpr uintptr_t kPauseNameRva = 0xEF3228;       // "pause_menu"
constexpr uint32_t kWorldPausedMask = 0x179FF;      // [12F3014]
constexpr uint32_t kOverlayShownEvent = 1;
constexpr ULONGLONG kFallbackMs = 500;              // no game-thread pass this long: run from Present
constexpr ULONGLONG kLookupMs = 1000;

struct Prologue { uintptr_t rva; uint8_t bytes[8]; };
constexpr Prologue kPrologues[] = {
    {kQueuePostRva, {0x53, 0x56, 0x57, 0x8B, 0xF1, 0x8D, 0x7E, 0x18}},
    {kFindScreenRva, {0x83, 0xEC, 0x08, 0x53, 0x55, 0x56, 0x8B, 0xF1}},
    {kPauseRequestRva, {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x04, 0xA9, 0xFF}},
    // mov eax,[1759B44]; cmp [eax+4A6C],0: the operand is relocated with the image (filled in by Verify).
    {kMenuCloseRva, {0xA1, 0, 0, 0, 0, 0x83, 0xB8, 0x6C}},
};
constexpr uint32_t kMenuCloseOperandRva = 0x1359B44;   // [1759B44] at the preferred base

struct AppEvent { int32_t type; int32_t arg; };
using Post = void(__fastcall*)(void* queue, void*, const AppEvent* event);
using FindScreen = void*(__fastcall*)(void* registry, void*, const char* name);
using MenuClose = void(__fastcall*)(void* screen, void*);

bool Copy(uintptr_t at, void* out, size_t n)
{
    if (!at) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Copy(at, &v, 4) ? v : 0; }

std::atomic<int> g_available{-1};          // -1 unchecked, 0 refused, 1 verified
std::atomic<bool> g_wanted{false};         // set by the first poll ([net] pause_sync or a twin): until then nothing runs
std::atomic<uint8_t> g_queued{0};
volatile LONG g_running = 0;
std::atomic<ULONGLONG> g_lastGamePass{0}, g_queuedAt{0};
std::atomic<uint32_t> g_screen{0};
std::atomic<uint32_t> g_lookups{0};
ULONGLONG g_lookupAt = 0;                  // game thread only
SRWLOCK g_lock = SRWLOCK_INIT;
PauseNativeSnapshot g_snap;                // guarded by g_lock

bool Verify(uintptr_t base)
{
    int state = g_available.load();
    if (state >= 0) return state == 1;
    // Verify runs on the first poll, possibly after full_player_held hooked 410420: the mod's own detour
    // passes (core/code_signature.h); the AI.exe base is relocated, so is 405FE0's operand.
    bool ok = true;
    for (const auto& p : kPrologues)
    {
        uint8_t expected[8] = {}, bytes[8] = {};
        if (p.rva == kMenuCloseRva) code_signature::Relocate(expected, p.bytes, sizeof(expected), 1, base, kMenuCloseOperandRva);
        else std::memcpy(expected, p.bytes, sizeof(expected));
        if (!Copy(base + p.rva, bytes, sizeof(bytes)) || !code_signature::MatchesHere(bytes, expected, sizeof(bytes), base + p.rva)) { ok = false; break; }
    }
    char name[11] = {};
    ok = ok && Copy(base + kPauseNameRva, name, sizeof(name)) && !std::memcmp(name, "pause_menu", 11);
    g_available.store(ok ? 1 : 0);
    if (!ok) AIMP_ERR("pause: retail pause menu code not recognised; co-op pause stays off (pause_native.cpp)");
    return ok;
}

// The registry's own lookup (410420, under the registry lock).
uint32_t LookupScreen(uintptr_t base)
{
    const uint32_t registry = Word(base + kRegistryRva);
    if (!registry) return 0;
    void* screen = nullptr;
    __try { screen = reinterpret_cast<FindScreen>(base + kFindScreenRva)(reinterpret_cast<void*>(registry), nullptr,
                                                                        reinterpret_cast<const char*>(base + kPauseNameRva)); }
    __except (EXCEPTION_EXECUTE_HANDLER) { screen = nullptr; }
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(screen));
}

// A cached screen is still the pause menu: its name pointer (+34) names "pause_menu".
bool StillPauseMenu(uint32_t screen)
{
    const uint32_t name = Word(screen + 0x34);
    char text[11] = {};
    return name && Copy(name, text, sizeof(text)) && !std::memcmp(text, "pause_menu", 11);
}

const char* OpName(uint8_t op) { return op == 1 ? "open" : op == 2 ? "close" : "none"; }

void Run(uintptr_t base, bool fromPresent)
{
    if (InterlockedCompareExchange(&g_running, 1, 0) != 0) return;
    const uint8_t op = g_queued.exchange(0);
    if (op && Verify(base))
    {
        const char* result = "none";
        bool fault = false;
        if (op == static_cast<uint8_t>(PauseNativeOp::Open))
        {
            // The Steam overlay's own path: event 1 -> 3867B0 -> 3821C0, which opens the
            // menu when the controller allows a pause right now.
            const AppEvent event{static_cast<int32_t>(kOverlayShownEvent), 0};
            __try { reinterpret_cast<Post>(base + kQueuePostRva)(reinterpret_cast<void*>(base + kEventQueueRva), nullptr, &event); result = "event_1_posted"; }
            __except (EXCEPTION_EXECUTE_HANDLER) { fault = true; result = "post_faulted"; }
        }
        else
        {
            // The registry lookup takes the game's UI lock: only on the game thread.
            uint32_t screen = g_screen.load();
            if ((!screen || !StillPauseMenu(screen)) && !fromPresent) { screen = LookupScreen(base); g_lookups.fetch_add(1); }
            uint8_t active = 0, open = 0;
            if (RunningScreensResume(base)) result = "map_runs_on";   // the pause was the map's own halt
            else if (!screen || !Copy(screen + 0x0C, &active, 1) || !Copy(screen + 0x30, &open, 1)) result = "no_pause_menu";
            else if (!active) result = "menu_not_active";
            else
            {
                // The menu's own resume (406F50 -> 405FE0).
                __try { reinterpret_cast<MenuClose>(base + kMenuCloseRva)(reinterpret_cast<void*>(static_cast<uintptr_t>(screen)), nullptr); result = "resume_called"; }
                __except (EXCEPTION_EXECUTE_HANDLER) { fault = true; result = "resume_faulted"; }
            }
        }
        AcquireSRWLockExclusive(&g_lock);
        if (op == 1) ++g_snap.opens; else if (!std::strcmp(result, "resume_called")) ++g_snap.closes; else ++g_snap.closeSkipped;
        if (fault) ++g_snap.faults;
        if (fromPresent) ++g_snap.presentRuns;
        g_snap.lastOp = OpName(op); g_snap.lastResult = result;
        ReleaseSRWLockExclusive(&g_lock);
        AIMP_INFO("pause: native %s from %s: %s", OpName(op), fromPresent ? "Present (no game pass)" : "the game's trigger pass", result);
    }
    else if (op)
    {
        AcquireSRWLockExclusive(&g_lock); g_snap.lastOp = OpName(op); g_snap.lastResult = "unavailable"; ReleaseSRWLockExclusive(&g_lock);
    }
    InterlockedExchange(&g_running, 0);
}

} // namespace

bool PauseNativeQueue(PauseNativeOp op)
{
    uint8_t none = 0;
    if (op == PauseNativeOp::None || !g_queued.compare_exchange_strong(none, static_cast<uint8_t>(op))) return false;
    g_queuedAt.store(GetTickCount64());
    return true;
}

void PauseNativeTriggerPhase(uintptr_t base)
{
    if (!g_wanted.load() || g_available.load() != 1) return;
    const ULONGLONG now = GetTickCount64();   // real time: the session clock may stand still
    g_lastGamePass.store(now);
    AcquireSRWLockExclusive(&g_lock); ++g_snap.gamePasses; ReleaseSRWLockExclusive(&g_lock);
    // Find the pause_menu screen (410420, under the registry lock) on the game thread; Present
    // only reads the cached pointer, after proving it still names "pause_menu".
    const uint32_t cached = g_screen.load();
    if ((!cached || !StillPauseMenu(cached)) && now - g_lookupAt >= kLookupMs)
    {
        g_lookupAt = now;
        g_screen.store(LookupScreen(base));
        g_lookups.fetch_add(1);
    }
    if (g_queued.load()) Run(base, false);
}

void PauseNativePoll(uintptr_t base)
{
    if (!base) return;
    g_wanted.store(true);
    if (!Verify(base)) return;
    const ULONGLONG now = GetTickCount64();   // real time: the session clock may stand still
    uint32_t screen = g_screen.load();
    if (screen && !StillPauseMenu(screen)) screen = 0;
    PauseNativeSnapshot s;
    uint8_t active = 0, open = 0;
    s.menuKnown = screen && Copy(screen + 0x0C, &active, 1) && Copy(screen + 0x30, &open, 1);
    s.screen = screen; s.active = active; s.open = open;
    s.menuOpen = s.menuKnown && active && open;
    const uint32_t controller = Word(base + kControllerRva);
    if (controller)
    {
        s.requested = Word(controller); s.applied = Word(controller + 4);
        Copy(controller + 0x0D, &s.flags, 1);
        s.halted = (s.applied & kWorldPausedMask) != 0;
    }
    AcquireSRWLockExclusive(&g_lock);
    s.available = true;
    s.opens = g_snap.opens; s.closes = g_snap.closes; s.closeSkipped = g_snap.closeSkipped; s.gamePasses = g_snap.gamePasses;
    s.presentRuns = g_snap.presentRuns; s.faults = g_snap.faults; s.lookups = g_lookups.load();
    s.lastOp = g_snap.lastOp; s.lastResult = g_snap.lastResult;
    g_snap = s;
    ReleaseSRWLockExclusive(&g_lock);
    // A queued operation the game's passes have not picked up (a halted world).
    if (g_queued.load() && now - g_queuedAt.load() >= kFallbackMs && now - g_lastGamePass.load() >= kFallbackMs) Run(base, true);
}

uint32_t PauseNativeApplied(uintptr_t base)
{
    const uint32_t controller = base ? Word(base + kControllerRva) : 0;
    return controller ? Word(controller + 4) : 0;
}

namespace
{
bool SetHalt(uintptr_t base, uint32_t bit, bool on)
{
    constexpr uintptr_t kRequestRva = 0x374760, kReleaseRva = 0x374830;
    using Request = bool(__fastcall*)(void*, void*, uint32_t, uint32_t);
    using Release = bool(__fastcall*)(void*, void*, uint32_t);
    static int known = -1;
    if (!base) return false;
    if (known < 0)
    {
        const uint8_t request[] = {0x8B, 0x11, 0x8B, 0x44, 0x24, 0x04, 0x56, 0x8B}, release[] = {0x8B, 0x11, 0x8B, 0x44, 0x24, 0x04, 0x85, 0xD0};
        uint8_t a[8] = {}, b[8] = {};
        known = Copy(base + kRequestRva, a, 8) && Copy(base + kReleaseRva, b, 8) && code_signature::MatchesHere(a, request, 8, base + kRequestRva) &&
            code_signature::MatchesHere(b, release, 8, base + kReleaseRva);   // the request may carry this module's own hook (running_screens.cpp)
        if (!known) AIMP_ERR("pause: retail world halt (374760/374830) not recognised; [net] wait_for_friend stays off");
    }
    const uint32_t controller = Word(base + kControllerRva);
    if (!known || !controller) return false;
    if (((Word(controller) & bit) != 0) == on) return true;
    void* self = reinterpret_cast<void*>(static_cast<uintptr_t>(controller));
    __try
    {
        if (on) reinterpret_cast<Request>(base + kRequestRva)(self, nullptr, bit, 0);
        else reinterpret_cast<Release>(base + kReleaseRva)(self, nullptr, bit);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
}
bool PauseNativeHalt(uintptr_t base, bool on) { return SetHalt(base, 0x100, on); }
bool PauseNativeCreditsLetGo(uintptr_t base) { const uint32_t c = base ? Word(base + kControllerRva) : 0; return c && (Word(c) & 2) && SetHalt(base, 2, false); }

PauseNativeSnapshot PauseNativeRead()
{
    AcquireSRWLockShared(&g_lock);
    PauseNativeSnapshot s = g_snap;
    ReleaseSRWLockShared(&g_lock);
    s.available = g_available.load() == 1;
    s.queued = OpName(g_queued.load());
    return s;
}

std::string PauseNativeJson()
{
    const auto s = PauseNativeRead();
    char text[640];
    _snprintf_s(text, sizeof(text), _TRUNCATE,
        "{\"available\":%s,\"menuKnown\":%s,\"menuOpen\":%s,\"screen\":\"%08X\",\"active\":%u,\"open\":%u,"
        "\"requested\":\"%08X\",\"applied\":\"%08X\",\"flags\":%u,\"halted\":%s,\"opens\":%u,\"closes\":%u,\"closeSkipped\":%u,"
        "\"gamePasses\":%u,\"presentRuns\":%u,\"faults\":%u,\"lookups\":%u,\"queued\":\"%s\",\"lastOp\":\"%s\",\"lastResult\":\"%s\"}",
        s.available ? "true" : "false", s.menuKnown ? "true" : "false", s.menuOpen ? "true" : "false", s.screen, s.active, s.open,
        s.requested, s.applied, s.flags, s.halted ? "true" : "false", s.opens, s.closes, s.closeSkipped,
        s.gamePasses, s.presentRuns, s.faults, s.lookups, s.queued, s.lastOp, s.lastResult);
    return text;
}

} // namespace aimp
