#include "game/file_reader_note.h"
#include "core/crash_record.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t kDone = 0x5AB9D0;
using DoneFn = void(__thiscall*)(void*, uint32_t); DoneFn originalDone = nullptr;
struct Last { uint32_t object, owner, type, callback; char path[0x104]; } last{};      // twin only, for the lever
std::atomic<uint32_t> files{0}, unowned{0};
// 5AB9D0 (thiscall object, request; ret 4). Object +8 is the owner; the owner's +44 is the path, +150 what it wants called when the file is there.
void __fastcall Done(void* self, void*, uint32_t request) {
    int slot = -1;
    __try {
        const auto owner = *reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(self) + 8);
        if (!owner) ++unowned;
        else { ++files; if (twin::Active()) { last = {uint32_t(uintptr_t(self)), owner, *reinterpret_cast<const uint32_t*>(uintptr_t(owner)), *reinterpret_cast<const uint32_t*>(uintptr_t(owner) + 0x150), {}};
            std::memcpy(last.path, reinterpret_cast<const char*>(uintptr_t(owner) + 0x44), sizeof(last.path) - 1); } }
        if (owner) slot = crash_record::FileBegin(uint32_t(uintptr_t(self)), owner, *reinterpret_cast<const uint32_t*>(uintptr_t(owner)),
                                                  *reinterpret_cast<const uint32_t*>(uintptr_t(owner) + 0x150), reinterpret_cast<const char*>(uintptr_t(owner) + 0x44), 0x104);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    originalDone(self, request);
    crash_record::FileEnd(slot);
}
}
void FileReaderNoteInstall() {
    static bool tried = false; if (tried) return; tried = true;
    const auto base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t want[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x0C, 0x57, 0x8B, 0x7C, 0x24, 0x0C};       // push esi; mov esi,ecx; mov eax,[esi+0C]; push edi; mov edi,[esp+0C]
    bool same = false; __try { same = !std::memcmp(reinterpret_cast<const void*>(base + kDone), want, sizeof(want)); } __except (EXCEPTION_EXECUTE_HANDLER) {}
    if (!same || !HookFunction(reinterpret_cast<void*>(base + kDone), reinterpret_cast<void*>(&Done), reinterpret_cast<void**>(&originalDone)))
        AIMP_WARN("file reader: not the code that was expected; a crash record will not name its file");
}
// The engine reads files this way while it starts (none in 94 s of play and a level load), so the lever takes the last one it finished.
const char* FileReaderNoteCrash() {
    AIMP_WARN("twin: crash asked for, at a file; %u finished so far, %u without an owner", files.load(), unowned.load());
    if (!originalDone) return "file_reader_unavailable";
    if (!files) return "no_file_finished_yet";
    crash_record::FileBegin(last.object, last.owner, last.type, last.callback, last.path, sizeof(last.path));
    return *reinterpret_cast<const char* const volatile*>(4);
}
}
