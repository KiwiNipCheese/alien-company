#include "game/copy_shape.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "game/full_player_copy.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
namespace aimp { namespace {
constexpr uintptr_t kPick = 0x3ECA30;
using PickFn = int(__thiscall*)(void*);          // [this] = the body; no arguments, the shape in eax
PickFn original = nullptr; bool installed = false; std::atomic<uint32_t> narrowed{0}; std::atomic<int> last{-1};
uint32_t Word(uintptr_t at) { uint32_t v = 0; __try { v = *reinterpret_cast<const uint32_t*>(at); } __except (EXCEPTION_EXECUTE_HANDLER) { v = 0; } return v; }
int __fastcall Pick(void* self, void*) {
    const int native = original(self);
    if (native != copy_shape::kRemoteCrouched) return native;      // most calls: standing, or no player at all
    const int shape = copy_shape::For(native, FullPlayerCopyOwnsBody(Word(reinterpret_cast<uintptr_t>(self))), Config::Get().remoteCrouchShape);
    if (shape != native) { ++narrowed; last = shape; }
    return shape;
}
}
void CopyShapeInstall(uintptr_t base) {
    if (installed) return;
    // mov edx,[ecx]; xor eax,eax; cmp [edx+267],al
    const uint8_t enter[] = {0x8B, 0x11, 0x33, 0xC0, 0x38, 0x82, 0x67, 0x02, 0x00, 0x00};
    bool same = false; __try { same = !std::memcmp(reinterpret_cast<const void*>(base + kPick), enter, sizeof(enter)); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    installed = same && HookFunction(reinterpret_cast<void*>(base + kPick), reinterpret_cast<void*>(&Pick), reinterpret_cast<void**>(&original));
    if (!installed) AIMP_WARN("copy shape: native signature mismatch at 3ECA30; the partner's crouched body stays wider than its owner's");
    else AIMP_INFO("copy shape: the partner's crouched body is as narrow as its owner's: %d", int(Config::Get().remoteCrouchShape));
}
std::string CopyShapeJson() {
    char row[120]; _snprintf_s(row, sizeof(row), _TRUNCATE, "{\"installed\":%s,\"on\":%s,\"narrowed\":%u,\"last\":%d}", installed ? "true" : "false",
        Config::Get().remoteCrouchShape ? "true" : "false", narrowed.load(), last.load()); return row;
}
}
