#include "game/restore_wait.h"
#include "core/code_signature.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t kListed = 0x546710;      // bool thiscall(zone manager): every zone of the save's list is asked for or loaded; RET
using ListedFn = bool(__thiscall*)(void*); ListedFn original = nullptr;
RestoreWaitPolicy wait;                      // the restoring step's thread only
std::atomic<uint32_t> asked{0}, refused{0}, cuts{0}, longest{0}; bool attempted = false, installed = false;
bool __fastcall Listed(void* self, void*) {
    const bool native = original(self); ++asked; refused += !native;
    if (!Config::Get().restoreWait) return native;
    const bool answer = wait.Answer(native, GetTickCount64()); longest = wait.longestMs;      // real time: the session clock may stand still
    if (answer && !native) { ++cuts; AIMP_WARN("load: this save lists a zone that was loaded for the partner and that nobody asks for now; the load goes on without it after %u ms (retail: 40 s)", RestoreWaitPolicy::GraceMs); }
    return answer;
}
}
void RestoreWaitInstall(uintptr_t base) {
    if (attempted || !base) return; attempted = true;
    // push ebp; mov ebp,esp; push -1; push <seh>; ... sub esp,E4
    const uint8_t head[] = {0x55, 0x8B, 0xEC, 0x6A, 0xFF, 0x68}, frame[] = {0x64, 0xA1, 0, 0, 0, 0, 0x50, 0x81, 0xEC, 0xE4, 0, 0, 0}; uint8_t bytes[24]{};
    __try { std::memcpy(bytes, reinterpret_cast<const void*>(base + kListed), sizeof(bytes)); } __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    installed = !std::memcmp(bytes, head, sizeof(head)) && !std::memcmp(bytes + 10, frame, sizeof(frame)) &&
        HookFunction(reinterpret_cast<void*>(base + kListed), reinterpret_cast<void*>(&Listed), reinterpret_cast<void**>(&original));
    if (installed) AIMP_INFO("load: the zone list of a save (546710) hooked, [net] restore_wait=%d", Config::Get().restoreWait);
    else AIMP_WARN("load: the zone list check is not the retail code; a save made far from the partner loads 40 s longer");
}
std::string RestoreWaitJson() {
    char out[160]; _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"installed\":%s,\"asked\":%u,\"refused\":%u,\"cut\":%u,\"longestMs\":%u}", installed ? "true" : "false", asked.load(), refused.load(), cuts.load(), longest.load());
    return out;
}
}