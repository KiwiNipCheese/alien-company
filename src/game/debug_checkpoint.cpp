#include "game/debug_checkpoint.h"
#include "core/log.h"

#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace aimp::debug_checkpoint {
namespace {

// Retail AI.exe RVAs (preferred VA - 0x400000).
constexpr uintptr_t kControllerRva     = 0x0174EF40 - 0x00400000;   // level controller pointer
constexpr uintptr_t kControllerLockRva = 0x0174EF48 - 0x00400000;   // its CRITICAL_SECTION (00932040)
constexpr uintptr_t kCheckpointNameRva = 0x00922220 - 0x00400000;   // thiscall(ctl, index) -> const char*
constexpr uintptr_t kDebugNameRva      = 0x009223B0 - 0x00400000;   // thiscall(ctl, index) -> const char*
constexpr uintptr_t kCheckpointPickRva = 0x00922330 - 0x00400000;   // thiscall(ctl, const char*) -> bool
constexpr uintptr_t kDebugPickRva      = 0x009224C0 - 0x00400000;   // thiscall(ctl, index)
constexpr uint32_t  kCheckpointList = 0x3C, kDebugList = 0x40, kRequest = 0xA4, kState = 0xB8;
constexpr uint32_t  kMaxEntries = 256;

using Name_t = const char*(__thiscall*)(void*, uint32_t);
using PickName_t = bool(__thiscall*)(void*, const char*);
using PickIndex_t = void(__thiscall*)(void*, uint32_t);

struct LastRequest
{
    char kind[12] = "none";
    char name[64] = {};
    int index = -1;
    uint32_t requestAfter = 0, stateAt = 0, count = 0;
    ULONGLONG at = 0;
    const char* result = "none";
};
LastRequest g_last;
SRWLOCK g_lastLock = SRWLOCK_INIT;

uintptr_t Base() { return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); }

bool ReadU32(uintptr_t va, uint32_t& out)
{
    __try { out = *reinterpret_cast<const volatile uint32_t*>(va); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

uintptr_t Controller()
{
    uint32_t ctl = 0;
    return ReadU32(Base() + kControllerRva, ctl) ? ctl : 0;
}

// Entry count of list `offset` (0 when absent).
uint32_t Count(uintptr_t ctl, uint32_t offset)
{
    uint32_t list = 0, count = 0;
    if (!ReadU32(ctl + offset, list) || !list || !ReadU32(list + 8, count) || count > kMaxEntries) return 0;
    return count;
}

// The retail name getter; copies into `out` ("" on any fault).
void EntryName(uintptr_t ctl, uint32_t offset, uint32_t index, char* out, size_t cap)
{
    out[0] = 0;
    const auto getter = reinterpret_cast<Name_t>(Base() + (offset == kDebugList ? kDebugNameRva : kCheckpointNameRva));
    __try
    {
        const char* name = getter(reinterpret_cast<void*>(ctl), index);
        if (name) strncpy_s(out, cap, name, _TRUNCATE);
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { out[0] = 0; }
}

struct Locked
{
    CRITICAL_SECTION* cs;
    bool held;
    Locked() : cs(reinterpret_cast<CRITICAL_SECTION*>(Base() + kControllerLockRva)), held(false)
    {
        __try { held = TryEnterCriticalSection(cs) != FALSE; }
        __except (EXCEPTION_EXECUTE_HANDLER) { held = false; }
    }
    ~Locked() { if (held) LeaveCriticalSection(cs); }
};

bool CallPickIndex(uintptr_t ctl, uint32_t index)
{
    __try { reinterpret_cast<PickIndex_t>(Base() + kDebugPickRva)(reinterpret_cast<void*>(ctl), index); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int CallPickName(uintptr_t ctl, const char* name)
{
    __try { return reinterpret_cast<PickName_t>(Base() + kCheckpointPickRva)(reinterpret_cast<void*>(ctl), name) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

void Remember(const char* kind, const char* name, int index, uintptr_t ctl, uint32_t count, const char* result)
{
    AcquireSRWLockExclusive(&g_lastLock);
    strncpy_s(g_last.kind, kind, _TRUNCATE);
    strncpy_s(g_last.name, name ? name : "", _TRUNCATE);
    g_last.index = index;
    g_last.count = count;
    g_last.requestAfter = 0; g_last.stateAt = 0;
    if (ctl) { ReadU32(ctl + kRequest, g_last.requestAfter); ReadU32(ctl + kState, g_last.stateAt); }
    g_last.at = GetTickCount64();
    g_last.result = result;
    ReleaseSRWLockExclusive(&g_lastLock);
}

bool ValidName(const char* name)
{
    if (!name || !*name) return false;
    const size_t n = strnlen_s(name, 64);
    if (n >= 64) return false;
    for (size_t i = 0; i < n; ++i)
    {
        const char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == ' ')) return false;
    }
    return true;
}

} // namespace

const char* Jump(const char* section)
{
    if (!ValidName(section)) return "debug_checkpoint_bad_name";
    const uintptr_t ctl = Controller();
    if (!ctl) return "debug_checkpoint_no_level_controller";
    Locked lock;
    if (!lock.held) return "debug_checkpoint_busy";
    const uint32_t count = Count(ctl, kDebugList);
    if (!count) { Remember("debug", section, -1, ctl, 0, "debug_checkpoint_list_empty"); return "debug_checkpoint_list_empty"; }
    int found = -1;
    char name[96];
    for (uint32_t i = 0; i < count && found < 0; ++i)
    {
        EntryName(ctl, kDebugList, i, name, sizeof(name));
        if (name[0] && !_stricmp(name, section)) found = static_cast<int>(i);
    }
    if (found < 0)
    {
        Remember("debug", section, -1, ctl, count, "debug_checkpoint_not_found");
        AIMP_WARN("debug checkpoint: '%s' is not one of this level's %u debug checkpoints (twin-debug-checkpoints lists them)",
                  section, count);
        return "debug_checkpoint_not_found";
    }
    uint32_t before = 0;
    ReadU32(ctl + kRequest, before);
    if (!CallPickIndex(ctl, static_cast<uint32_t>(found)))
    {
        Remember("debug", section, found, ctl, count, "debug_checkpoint_call_faulted");
        return "debug_checkpoint_call_faulted";
    }
    Remember("debug", section, found, ctl, count, "debug_checkpoint_requested");
    AIMP_WARN("debug checkpoint: TWIN jump to '%s' (debug entry %d of %u) requested through 009224C0; controller request %u -> %u, "
              "state %u (the controller fires it on its next update)", section, found, count, before, g_last.requestAfter, g_last.stateAt);
    return "debug_checkpoint_requested";
}

const char* Fire(const char* name)
{
    if (!ValidName(name)) return "checkpoint_bad_name";
    const uintptr_t ctl = Controller();
    if (!ctl) return "checkpoint_no_level_controller";
    Locked lock;
    if (!lock.held) return "checkpoint_busy";
    const uint32_t count = Count(ctl, kCheckpointList);
    uint32_t before = 0;
    ReadU32(ctl + kRequest, before);
    int picked = CallPickName(ctl, name);
    // Mailbox commands carry no spaces: "M07_Inside_Comms" also finds "M07 Inside Comms".
    char spaced[64];
    if (picked == 0 && strchr(name, '_'))
    {
        strncpy_s(spaced, name, _TRUNCATE);
        for (char* c = spaced; *c; ++c) if (*c == '_') *c = ' ';
        picked = CallPickName(ctl, spaced);
    }
    const char* result = picked < 0 ? "checkpoint_call_faulted" : picked ? "checkpoint_requested" : "checkpoint_not_found";
    Remember("checkpoint", name, picked, ctl, count, result);
    AIMP_WARN("debug checkpoint: TWIN fire of checkpoint '%s' through 00922330: %s (controller request %u -> %u, state %u, %u checkpoints)",
              name, result, before, g_last.requestAfter, g_last.stateAt, count);
    return result;
}

const char* LogLists()
{
    const uintptr_t ctl = Controller();
    if (!ctl) return "debug_checkpoint_no_level_controller";
    Locked lock;
    if (!lock.held) return "debug_checkpoint_busy";
    char name[96];
    for (const uint32_t offset : {kDebugList, kCheckpointList})
    {
        const uint32_t count = Count(ctl, offset);
        AIMP_INFO("debug checkpoint: level controller list +%02X (%s): %u entries", offset,
                  offset == kDebugList ? "DebugCheckpoint" : "Checkpoint", count);
        for (uint32_t i = 0; i < count; ++i)
        {
            EntryName(ctl, offset, i, name, sizeof(name));
            AIMP_INFO("debug checkpoint:   [%u] %s", i, name[0] ? name : "(unreadable)");
        }
    }
    return "debug_checkpoints_logged";
}

std::string StatusJson()
{
    const uintptr_t ctl = Controller();
    uint32_t request = 0, state = 0;
    if (ctl) { ReadU32(ctl + kRequest, request); ReadU32(ctl + kState, state); }
    AcquireSRWLockShared(&g_lastLock);
    const LastRequest last = g_last;
    ReleaseSRWLockShared(&g_lastLock);
    char out[512];
    _snprintf_s(out, sizeof(out), _TRUNCATE,
                "{\"controller\":%s,\"request\":%u,\"state\":%u,\"debugCount\":%u,\"checkpointCount\":%u,"
                "\"last\":{\"kind\":\"%s\",\"name\":\"%s\",\"index\":%d,\"result\":\"%s\",\"agoMs\":%lld}}",
                ctl ? "true" : "false", request, state, ctl ? Count(ctl, kDebugList) : 0u, ctl ? Count(ctl, kCheckpointList) : 0u,
                last.kind, last.name, last.index, last.result,
                last.at ? static_cast<long long>(GetTickCount64() - last.at) : -1LL);
    return out;
}

} // namespace aimp::debug_checkpoint
