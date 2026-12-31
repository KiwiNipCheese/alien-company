#include "game/ui_thread.h"
#include "core/config.h"
#include "core/crash_record.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t kLoop = 0x43AF70, kClear = 0x41F750, kRest = 0x404F50, kDestroy = 0x40F900;
constexpr uintptr_t kState = 0x134A4C8, kInterface = 0x134A78C, kEnded = 0x1242074;
constexpr uintptr_t kStart = 0x43B2D0, kGive = 0x4038D0, kThread = 0x43AF50, kMark = 0x134A795, kWorkers = 0x134A7E8;
uintptr_t base = 0;
bool installed = false;
ui_thread::Gate gate;
uintptr_t loopResume = 0;
using ClearFn = void(__thiscall*)(void*); ClearFn originalClear = nullptr;
using PlainFn = void(__cdecl*)(); PlainFn originalRest = nullptr, originalDestroy = nullptr, originalStart = nullptr; void* originalLoop = nullptr;
std::atomic<uint32_t> stops{0}, waits{0}, longestMs{0}, late{0}, overwritten{0}, held{0}, started{0}, startHeldMs{0};

volatile uint32_t& Word(uintptr_t rva) { return *reinterpret_cast<volatile uint32_t*>(base + rva); }
bool Ended() { return *reinterpret_cast<const volatile uint8_t*>(base + kEnded) != 0; }
bool On() { return !(twin::Active() && !Config::Get().debugEngineGuards); }   // [debug] engine_guards = 0: retail, for the comparison run

uint32_t __cdecl Turn() {
    return On() ? gate.Turn([] { return uint32_t(Word(kState)); }, [] { return Word(kInterface) != 0; }) : uint32_t(Word(kState));
}
// 43AF70 mov eax,[134A4C8]: the top of the loop, reached only from 43AF6E and 43B2A6. ebx, ebp, esi, edi live on.
__declspec(naked) void LoopGate() {
    __asm {
        push ecx
        push edx
        call Turn
        pop edx
        pop ecx
        jmp dword ptr [loopResume]
    }
}
// 41F750 is called by that thread alone, in state 4; after it the thread only waits.
void __fastcall Clear(void* self, void*) {
    if (twin::Active() && Config::Get().debugUiThreadHoldMs > 0) { ++held; Sleep(DWORD(Config::Get().debugUiThreadHoldMs)); }   // a full CPU
    originalClear(self);
    gate.Out();
}
void Stop(const char* where) {
    if (!On()) return;
    const auto r = gate.Stop([] { Word(kState) = 0; }, [] { return uint32_t(Word(kState)); }, Ended, [] { return uint32_t(GetTickCount64()); }, [] { ::Sleep(1); });
    ++stops; if (r.overwritten) ++overwritten;
    if (!r.rests && r.inTime) return;
    ++waits; if (r.waitedMs > longestMs) longestMs = r.waitedMs;
    if (r.inTime) AIMP_INFO("loading screen: its thread was still at the user interface; waited %u ms before that goes (%s)", r.waitedMs, where);
    else { ++late; crash_record::Note("the loading screen's thread did not leave the user interface", r.waitedMs, Word(kInterface));
        AIMP_WARN("loading screen: its thread did not leave the user interface in %u ms; the game goes on as it would have (%s)", r.waitedMs, where); }
}
void __cdecl Rest() { originalRest(); Stop("404F50"); }
void __cdecl Destroy() { if (Word(kInterface)) Stop("40F900"); originalDestroy(); }
// 43B2D0, called once by the main thread before its first picture (3820A7).
void __cdecl Begin() {
    auto& mark = *reinterpret_cast<volatile uint8_t*>(base + kMark);
    const bool runs = mark != 0;
    Word(kState) = 0;
    if (runs) return;
    ui_thread::Start(On(), [] { reinterpret_cast<void(__thiscall*)(uint32_t, uintptr_t, uint32_t)>(base + kGive)(Word(kWorkers), base + kThread, 0); }, [&] { mark = 1; }, [] {
        const int ms = twin::Active() ? Config::Get().debugUiThreadStartMs : 0; if (ms <= 0) return;
        const auto from = GetTickCount64(); ::Sleep(DWORD(ms)); startHeldMs += uint32_t(GetTickCount64() - from); });
    ++started;
}
bool Same(uintptr_t rva, const uint8_t* want, size_t n) {
    __try { return !std::memcmp(reinterpret_cast<const void*>(base + rva), want, n); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
template <size_t N> void Put(uint8_t (&code)[N], size_t at, uintptr_t rva) { const uint32_t v = uint32_t(base + rva); std::memcpy(code + at, &v, 4); }
}

void UiThreadInstall() {
    static bool tried = false; if (tried) return; tried = true;
    base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 43AF70 mov eax,[state]; mov [1242074],bl; cmp eax,4. 404F50 mov [state],0; ret. 40F900 mov ecx,[interface]; test ecx,ecx; je.
    // 41F750 push -1; push <seh>; mov eax,fs:[0]. 43B25A mov ecx,[interface]; call 41F750: the one call.
    uint8_t loop[] = {0xA1, 0, 0, 0, 0, 0x88, 0x1D, 0, 0, 0, 0, 0x83, 0xF8, 0x04}; Put(loop, 1, kState); Put(loop, 7, kEnded);
    uint8_t rest[] = {0xC7, 0x05, 0, 0, 0, 0, 0, 0, 0, 0, 0xC3}; Put(rest, 2, kState);
    uint8_t destroy[] = {0x8B, 0x0D, 0, 0, 0, 0, 0x85, 0xC9, 0x74, 0x39}; Put(destroy, 2, kInterface);
    const uint8_t clear[] = {0x6A, 0xFF, 0x68}, frame[] = {0x64, 0xA1, 0, 0, 0, 0};
    uint8_t call[] = {0x8B, 0x0D, 0, 0, 0, 0, 0xE8, 0xEB, 0x44, 0xFE, 0xFF}; Put(call, 2, kInterface);
    if (!Same(kLoop, loop, sizeof(loop)) || !Same(kRest, rest, sizeof(rest)) || !Same(kDestroy, destroy, sizeof(destroy)) || !Same(kClear, clear, sizeof(clear)) ||
        !Same(kClear + 7, frame, sizeof(frame)) || !Same(0x43B25A, call, sizeof(call))) {
        AIMP_WARN("loading screen: its thread is not the code that was expected; nothing waits for it, as in retail"); return; }
    // 43B2D0 cmp byte [mark],0; mov [state],0; jne; mov ecx,[workers]; push 0; push 43AF50; call 4038D0; mov byte [mark],1; ret
    uint8_t start[] = {0x80, 0x3D, 0, 0, 0, 0, 0, 0xC7, 0x05, 0, 0, 0, 0, 0, 0, 0, 0, 0x75, 0x19, 0x8B, 0x0D, 0, 0, 0, 0, 0x6A, 0, 0x68, 0, 0, 0, 0, 0xE8, 0xDB, 0x85, 0xFC, 0xFF, 0xC6, 0x05, 0, 0, 0, 0, 1, 0xC3};
    Put(start, 2, kMark); Put(start, 9, kState); Put(start, 21, kWorkers); Put(start, 28, kThread); Put(start, 39, kMark);
    if (!Same(kStart, start, sizeof(start))) AIMP_WARN("loading screen: the start of its thread is not the code that was expected; it stays as in retail");
    else if (HookFunction(reinterpret_cast<void*>(base + kStart), reinterpret_cast<void*>(&Begin), reinterpret_cast<void**>(&originalStart)))
        AIMP_INFO("loading screen: its thread is marked as running before it is started (43B2D0)");
    else AIMP_WARN("loading screen: the hook on the start of its thread failed; it stays as in retail");
    loopResume = base + kLoop + 5;
    const FunctionHook hooks[] = {{reinterpret_cast<void*>(base + kClear), reinterpret_cast<void*>(&Clear), reinterpret_cast<void**>(&originalClear)},
        {reinterpret_cast<void*>(base + kLoop), reinterpret_cast<void*>(&LoopGate), &originalLoop},
        {reinterpret_cast<void*>(base + kRest), reinterpret_cast<void*>(&Rest), reinterpret_cast<void**>(&originalRest)},
        {reinterpret_cast<void*>(base + kDestroy), reinterpret_cast<void*>(&Destroy), reinterpret_cast<void**>(&originalDestroy)}};
    installed = HookFunctionBatch(hooks, 4);
    if (installed) AIMP_INFO("loading screen: the game waits for its thread before it destroys the user interface (404F50, 40F900)");
    else AIMP_WARN("loading screen: the hooks failed; nothing waits for its thread, as in retail");
}
std::string UiThreadJson() {
    char out[280];
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"installed\":%s,\"stops\":%u,\"waits\":%u,\"longestMs\":%u,\"late\":%u,\"overwritten\":%u,\"held\":%u,\"started\":%u,\"startHeldMs\":%u}",
        installed ? "true" : "false", stops.load(), waits.load(), longestMs.load(), late.load(), overwritten.load(), held.load(), started.load(), startHeldMs.load());
    return out;
}
}