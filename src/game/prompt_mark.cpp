#include "game/prompt_mark.h"
#include "game/world_animation.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstring>

namespace aimp { namespace {
constexpr uint32_t kParts = 0x16B410;         // cdecl(entity handle*, list*): the entity and all under it, by itself again for every child
using PartsFn = void(__cdecl*)(void*, void*); PartsFn partsOriginal = nullptr;
std::atomic<unsigned> leftOut{0}; bool hooked = false;
bool Copy(uintptr_t at, void* out, size_t n) { if (at < 0x10000) return false; __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uintptr_t Word(uintptr_t at) { uintptr_t v = 0; return Copy(at, &v, sizeof(v)) ? v : 0; }
// A handle's block holds the entity at +C, the entity its own id (the leaf of its script pair) at +C.
void __cdecl Parts(void* entity, void* list) {
    const auto block = Word(reinterpret_cast<uintptr_t>(entity)), at = block ? Word(block + 0xC) : 0;
    if (at && world_animation::IsTool(uint32_t(Word(at + 0xC)))) { ++leftOut; return; }
    partsOriginal(entity, list);
}
}  // namespace

void PromptMarkInstall(uintptr_t base) {
    if (hooked || !base || !Config::Get().remoteProps) return;
    // mov eax,fs:[0]; push -1; push <handler>
    static const uint8_t prologue[] = {0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x6A, 0xFF, 0x68}; uint8_t bytes[sizeof(prologue)]{};
    hooked = Copy(base + kParts, bytes, sizeof(bytes)) && !std::memcmp(bytes, prologue, sizeof(bytes)) &&
        HookFunction(reinterpret_cast<void*>(base + kParts), reinterpret_cast<void*>(&Parts), reinterpret_cast<void**>(&partsOriginal));
    AIMP_INFO("prompt mark: the parts a prompt lights up (16B410) hook=%d", hooked);
}
unsigned PromptMarkLeftOut() { return leftOut.load(); }
}  // namespace aimp