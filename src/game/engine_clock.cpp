#include "game/engine_clock.h"
#include "core/crash_record.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp { namespace {
namespace ec = engine_clock;
constexpr uintptr_t kStep = 0x372FA0, kClock = 0x12410E0, kGame = 0x12410A8, kSum = 0x12410B0, kScale = 0x12410C8, kScaled = 0x12410D8,
    kController = 0x12F194C, kScaleOwner = 0x12ED2FC, kPhysicsRate = 0x1308850;
constexpr uint32_t kHalted = 0x179FF, kFilm = 0x10;
constexpr double kWindow = 5.0;             // seconds of play per speed reading
constexpr double kFilmFrame = 0.004;        // a film needs no more than 250 frames a second
uintptr_t base = 0;
bool installed = false;
using StepFn = double(__thiscall*)(void*, double, uint32_t);
StepFn original = nullptr;
std::atomic<bool> repair{true};
std::atomic<uint32_t> repairs{0};
std::atomic<int64_t> forgivenUs{0};         // all debt forgiven
std::atomic<float> lastSpeed{-1.f};
std::atomic<uint32_t> slowWindows{0}, scaleResets{0}, filmWaits{0};

template <class T> T At(uintptr_t at) { T v{}; __try { v = *reinterpret_cast<const volatile T*>(at); } __except (EXCEPTION_EXECUTE_HANDLER) {} return v; }
uint32_t Applied() { const auto c = At<uint32_t>(base + kController); return c ? At<uint32_t>(c + 4) : 0; }

// 372FA0 (thiscall clock, seconds, flag; ret 0C; the step in st0). Its clock is a static of AI.exe.
double __fastcall Step(void* self, void*, double seconds, uint32_t flag) {
    auto* c = static_cast<uint8_t*>(self);
    if (reinterpret_cast<uintptr_t>(self) == base + kClock && !c[2] && repair.load(std::memory_order_relaxed)) {
        ec::Clock k{*reinterpret_cast<double*>(c + 8), *reinterpret_cast<double*>(c + 0x10), *reinterpret_cast<double*>(c + 0x18)};
        double debt = 0;
        if (ec::Forgive(k, seconds, *reinterpret_cast<const double*>(base + kSum), debt)) {
            *reinterpret_cast<double*>(c + 0x10) = k.offset; *reinterpret_cast<double*>(c + 0x18) = k.base;
            ++repairs; forgivenUs += int64_t(debt * 1e6);
        }
    }
    return original(self, seconds, flag);
}

double Real() {
    static double unit = 0;
    LARGE_INTEGER v; if (!unit) { QueryPerformanceFrequency(&v); unit = 1.0 / double(v.QuadPart); }
    QueryPerformanceCounter(&v); return double(v.QuadPart) * unit;
}
// The one line that tells a debt, a scale and a halt apart.
void Line(const char* when, double speed, double frameMs) {
    AIMP_INFO("engine clock %s: the game runs at %.2f of real time, frames %.1f ms, step %.2f ms, physics %.0f Hz, scale %.2f (%s), clock rate %.2f, halt %05X; "
              "forgiven so far %.1f s in %u corrections", when, speed, frameMs, At<double>(base + 0x12410C0) * 1000, At<float>(base + kPhysicsRate),
              At<double>(base + kScale), At<uint8_t>(base + kScaled) ? "on" : "off", At<double>(base + kClock + 8), Applied() & kHalted,
              double(forgivenUs.load()) / 1e6, repairs.load());
}
}

void EngineClockInstall() {
    if (installed) return;
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // cmp byte [ecx+2],0; je; fld dword [ecx+20]; ret 0C; movsd xmm3,[esp+4]. The caller's clock: 3DDBCF mov ecx,12410E0 (relocated).
    const uint8_t entry[] = {0x80, 0x79, 0x02, 0x00, 0x74, 0x06, 0xD9, 0x41, 0x20, 0xC2, 0x0C, 0x00, 0xF2, 0x0F, 0x10, 0x5C, 0x24, 0x04};
    bool same = false;
    __try { same = !std::memcmp(reinterpret_cast<const void*>(base + kStep), entry, sizeof(entry)) && *reinterpret_cast<const uint8_t*>(base + 0x3DDBCF) == 0xB9 &&
                   *reinterpret_cast<const uint32_t*>(base + 0x3DDBD0) == uint32_t(base + kClock); }
    __except (EXCEPTION_EXECUTE_HANDLER) { same = false; }
    installed = same && HookFunction(reinterpret_cast<void*>(base + kStep), reinterpret_cast<void*>(&Step), reinterpret_cast<void**>(&original));
    if (installed) AIMP_INFO("engine clock: step hook (372FA0)=1; a clock ahead of the real time by more than %.0f ms is set right", ec::kDebt * 1000);
    else AIMP_WARN("engine clock: not recognised; the game may run slowly after a film drawn faster than 360 frames a second");
}

void EngineClockFrame() {
    if (!installed) return;
    static ec::Speed speed; static double lastFrame = 0, frames = 0, windowStart = 0, filmOver = 0, saidSlow = -1e9, scaleSince = 0; static bool film = false;
    double now = Real();
    const uint32_t halt = Applied();
    // A film: the world stands still and costs nothing. Without vsync it was drawn 3000 times a second.
    if ((halt & kFilm) && lastFrame && now - lastFrame < kFilmFrame) { Sleep(DWORD((kFilmFrame - (now - lastFrame)) * 1000) + 1); ++filmWaits; now = Real(); }
    lastFrame = now; ++frames;
    const double game = At<double>(base + kGame);
    double ratio = 0;
    const auto frameMs = [&] { return frames ? (now - windowStart) * 1000 / frames : 0.0; };
    if (((halt & kFilm) != 0) != film) {
        film = !film; if (film) crash_record::Note("a film starts"); else filmOver = now;
        Line(film ? "at the start of a film" : "at the end of a film", lastSpeed.load(), frameMs()); windowStart = now; frames = 0;
    }
    if (speed.Frame(now, game, (halt & kHalted) != 0, kWindow, ratio)) {
        lastSpeed = float(ratio);
        const double mean = frameMs();
        // Frames above 250 ms are cut by retail itself: that is a slow PC, not a slow clock.
        const bool slow = (ratio < 0.9 || ratio > 1.1) && mean < 200;
        if (slow) ++slowWindows;
        if (filmOver && now - filmOver > kWindow) { Line("after the film", ratio, mean); filmOver = 0; }
        else if (slow && now - saidSlow > 60) { Line("is wrong", ratio, mean); saidSlow = now; }
        windowStart = now; frames = 0;
    } else if (halt & kHalted) { windowStart = now; frames = 0; }
    // The engine's own scale. Its owner counts down in [12ED2FC]+44 and 3468D0 switches it off at the end; on without an owner for ten seconds of
    // real time it is switched off here with the same two writes.
    const uint32_t owner = At<uint32_t>(base + kScaleOwner);
    if (At<uint8_t>(base + kScaled) && !(owner && At<uint32_t>(owner + 0x44))) {
        if (!scaleSince) scaleSince = now;
        else if (now - scaleSince > 10) {
            Line("has a scale nobody owns", ratio, frameMs());
            __try { *reinterpret_cast<volatile uint8_t*>(base + kScaled) = 0; *reinterpret_cast<volatile double*>(base + kScale) = 1.0; ++scaleResets; } __except (EXCEPTION_EXECUTE_HANDLER) {}
            scaleSince = 0;
        }
    } else scaleSince = 0;
}

std::string EngineClockJson() {
    char out[420];
    const double seconds = installed ? At<double>(base + kSum) : 0;
    _snprintf_s(out, sizeof(out), _TRUNCATE,
        "{\"installed\":%s,\"repair\":%s,\"speed\":%.3f,\"slowWindows\":%u,\"repairs\":%u,\"forgivenS\":%.3f,\"clockS\":%.3f,\"gameS\":%.3f,\"stepMs\":%.3f,"
        "\"scaleOn\":%u,\"scale\":%.3f,\"scaleResets\":%u,\"filmWaits\":%u,\"halt\":%u}",
        installed ? "true" : "false", repair.load() ? "true" : "false", lastSpeed.load(), slowWindows.load(), repairs.load(), double(forgivenUs.load()) / 1e6, seconds,
        installed ? At<double>(base + kGame) : 0.0, installed ? At<double>(base + 0x12410C0) * 1000 : 0.0, installed ? At<uint8_t>(base + kScaled) : 0u,
        installed ? At<double>(base + kScale) : 1.0, scaleResets.load(), filmWaits.load(), installed ? Applied() & kHalted : 0u);
    return out;
}
const char* EngineClockTwinCommand(const std::string& command) {
    if (!installed) return "clock_hook_unavailable";
    if (command == "twin-clock-fix:0" || command == "twin-clock-fix:1") { repair = command.back() == '1'; return "clock_fix_set"; }
    // What a film at 3000 frames a second leaves behind.
    if (command.rfind("twin-clock-ahead:", 0) == 0) {
        const int ms = atoi(command.c_str() + 17); if (ms <= 0 || ms > 600000) return "clock_ahead_refused";
        __try { *reinterpret_cast<volatile double*>(base + kSum) = *reinterpret_cast<volatile double*>(base + kSum) + ms / 1000.0; } __except (EXCEPTION_EXECUTE_HANDLER) { return "clock_ahead_faulted"; }
        return "clock_ahead_set";
    }
    return "clock_command_unknown";
}
}