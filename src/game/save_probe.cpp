#include "game/save_probe.h"

#include "core/hooks.h"
#include "core/log.h"
#include "game/checkpoint_identity.h"
#include "game/checkpoint_slot.h"
#include "game/save_guard.h"
#include "net/share_channel.h"

#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {

// ISteamRemoteStorage is a COM-style C++ object, so on 32-bit Windows its
// methods are __thiscall: `this` arrives in ECX. __fastcall is the only way to
// spell that for a free function, which is why every detour below carries an
// unused EDX parameter.
using PFN_FileWrite = bool (__fastcall*)(void* self, void* edx,
                                         const char* file, const void* data, int32_t size);
using PFN_FileRead  = int32_t (__fastcall*)(void* self, void* edx,
                                            const char* file, void* data, int32_t toRead);

PFN_FileWrite g_origFileWrite = nullptr;
PFN_FileRead  g_origFileRead  = nullptr;
void* g_iface = nullptr;
// Twin only ([twin] profile_file = none): GetFileNameAndSize, slot 16, names that one file otherwise, so the game does not list it.
using PFN_FileName = const char* (__fastcall*)(void* self, void* edx, int index, int32_t* size);
PFN_FileName g_origFileName = nullptr;
const char* __fastcall FileName_hook(void* self, void* edx, int index, int32_t* size)
{
    const char* name = g_origFileName(self, edx, index, size);
    return name && !_stricmp(name, "PROGRESSION.ais") ? "nothing.txt" : name;
}

uintptr_t g_imgBase = 0;
uintptr_t g_imgEnd  = 0;

// Slot 0 is FileWrite and slot 1 is FileRead in every published layout of this
// interface -- the v013 revision inserted FileWriteAsync/FileReadAsync at slot
// 2, which shifts everything after them but leaves these two alone. Only these
// two are touched, so the v012/v013 ambiguity cannot bite us.
constexpr int kSlotFileWrite = 0;
constexpr int kSlotFileRead  = 1;

struct SiteRecord
{
    char      file[64];
    uintptr_t site;      // return address, as an RVA into AI.exe
    int       count;
    int32_t   lastSize;
    bool      write;
};

SiteRecord g_sites[32];
int        g_siteCount = 0;
bool       g_sawWrite  = false;
CRITICAL_SECTION g_lock;
bool       g_lockReady = false;

bool InModule(uintptr_t a) { return a > g_imgBase && a < g_imgEnd; }

// Is `ret` plausibly the address right after a call instruction? Cheap x86
// decode of the handful of call encodings MSVC emits. Used to filter a raw
// stack scan down to something worth reading -- without it the scan reports
// every stale pointer that happens to land inside the image.
bool LooksLikeCallSite(uintptr_t ret)
{
    if (!InModule(ret) || ret < g_imgBase + 8) return false;
    const uint8_t* p = reinterpret_cast<const uint8_t*>(ret);
    if (p[-5] == 0xE8) return true;                            // call rel32
    if (p[-6] == 0xFF && p[-5] == 0x15) return true;           // call [disp32]
    if (p[-2] == 0xFF && (p[-1] & 0xF8) == 0xD0) return true;  // call reg
    if (p[-3] == 0xFF && (p[-2] & 0xF8) == 0x50) return true;  // call [reg+disp8]
    if (p[-6] == 0xFF && (p[-5] & 0xF8) == 0x90) return true;  // call [reg+disp32]
    return false;
}

// Walk up the stack reporting anything that looks like a return address into
// AI.exe. A real unwind is not available to us -- the game is built with frame
// pointers omitted, so there is no chain to follow -- but a conservative scan
// is enough to name the routines involved, which is all this needs to do.
void LogCallers(const char* what, const char* file, int32_t size, uintptr_t immediate)
{
    AIMP_INFO("save probe: %s(\"%s\", %d bytes)  <- AI.exe+0x%06X",
              what, file ? file : "(null)", size,
              static_cast<unsigned>(immediate - g_imgBase));

    uintptr_t frame = reinterpret_cast<uintptr_t>(&what);
    char line[256] = {};
    int  used = 0, found = 0;
    for (uintptr_t p = frame; p < frame + 1024 && found < 8; p += 4)
    {
        const uintptr_t v = *reinterpret_cast<const uintptr_t*>(p);
        if (!LooksLikeCallSite(v)) continue;
        used += _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE,
                            "+0x%06X ", static_cast<unsigned>(v - g_imgBase));
        ++found;
    }
    if (found)
        AIMP_INFO("  callers up the stack: AI.exe %s", line);
}

void Record(const char* file, uintptr_t site, int32_t size, bool write)
{
    if (!g_lockReady) return;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_siteCount; ++i)
    {
        if (g_sites[i].site == site && g_sites[i].write == write &&
            _stricmp(g_sites[i].file, file) == 0)
        {
            ++g_sites[i].count;
            g_sites[i].lastSize = size;
            LeaveCriticalSection(&g_lock);
            return;
        }
    }
    if (g_siteCount < 32)
    {
        SiteRecord& r = g_sites[g_siteCount++];
        strncpy_s(r.file, file, _TRUNCATE);
        r.site = site; r.count = 1; r.lastSize = size; r.write = write;
    }
    LeaveCriticalSection(&g_lock);
}

// Steam's cloud folder holds the game's settings alongside its saves, so the
// interesting traffic has to be separated from routine config churn.
bool IsSaveSlot(const char* file)
{
    if (!file) return false;
    const size_t n = strlen(file);
    return n > 4 && _stricmp(file + n - 4, ".ais") == 0;
}

bool __fastcall FileWrite_hook(void* self, void* edx,
                               const char* file, const void* data, int32_t size)
{
    // The argument check doubles as vtable validation: if slot 0 were not
    // FileWrite, `file` would not be a readable C string and we would say so
    // once rather than scribbling nonsense into the log on every call.
    const bool sane = file && !IsBadReadPtr(file, 1) && strnlen_s(file, 260) < 260;
    if (!sane)
    {
        static bool warned = false;
        if (!warned)
        {
            warned = true;
            AIMP_WARN("save probe: slot %d does not look like FileWrite "
                      "(first arg is not a string) -- interface layout differs, ignoring",
                      kSlotFileWrite);
        }
        return g_origFileWrite(self, edx, file, data, size);
    }

    if (IsSaveSlot(file))
    {
        const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
        g_sawWrite = true;
        LogCallers("FileWrite", file, size, ret);
        Record(file, ret, size, true);
    }
    if (save_guard::HoldsProgress(self, file)) return true;
    const bool written = g_origFileWrite(self, edx, file, data, size);
    if (written) { checkpoint_slot::Wrote(file); ShareSaveWritten(file, data, size); }
    return written;
}

int32_t __fastcall FileRead_hook(void* self, void* edx,
                                 const char* file, void* data, int32_t toRead)
{
    if (file && !IsBadReadPtr(file, 1) && IsSaveSlot(file))
    {
        const uintptr_t ret = reinterpret_cast<uintptr_t>(_ReturnAddress());
        LogCallers("FileRead", file, toRead, ret);
        Record(file, ret, toRead, false);
    }
    auto result=g_origFileRead(self, edx, file, data, toRead);
    // Twin save capture only (game/save_guard.h): a kept save answers its own
    // file in this instance. Off (no directory) in production.
    result=save_guard::TwinProfileRead(file,data,toRead,result);
    result=save_guard::CapturedRead(file,data,toRead,result);
    save_guard::NoteRead(file,result);
    result=save_guard::SessionRead(file,data,toRead,result);   // before a transferred image, which answers its own armed read
    return CheckpointReplayReadResult(reinterpret_cast<uintptr_t>(_ReturnAddress()),file,data,toRead,result);
}

} // namespace

int SaveProbeReadOwn(const char* file, void* data, int capacity)
{
    if (!g_iface || !g_origFileRead) return 0;
    return save_guard::TwinProfileRead(file, data, capacity, g_origFileRead(g_iface, nullptr, file, data, capacity));
}

bool SaveProbeInstall()
{
    HMODULE exe = GetModuleHandleA(nullptr);
    auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    auto nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(
                   reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
    g_imgBase = reinterpret_cast<uintptr_t>(exe);
    g_imgEnd  = g_imgBase + nt->OptionalHeader.SizeOfImage;

    HMODULE steamApi = GetModuleHandleA("steam_api.dll");
    if (!steamApi)
    {
        AIMP_WARN("save probe: steam_api.dll not loaded yet");
        return false;
    }

    using Accessor_t = void* (*)();
    auto accessor = reinterpret_cast<Accessor_t>(GetProcAddress(steamApi, "SteamRemoteStorage"));
    if (!accessor)
    {
        AIMP_ERR("save probe: steam_api.dll does not export SteamRemoteStorage");
        return false;
    }

    void* iface = accessor();
    if (!iface)
    {
        AIMP_WARN("save probe: SteamRemoteStorage() returned null -- too early");
        return false;
    }

    void** vtbl = *reinterpret_cast<void***>(iface);
    if (IsBadReadPtr(vtbl, sizeof(void*) * 8))
    {
        AIMP_ERR("save probe: ISteamRemoteStorage vtable at %p unreadable", vtbl);
        return false;
    }

    InitializeCriticalSection(&g_lock);
    g_lockReady = true;

    bool ok = HookVTable(vtbl, kSlotFileWrite, &FileWrite_hook,
                         reinterpret_cast<void**>(&g_origFileWrite));
    ok &= HookVTable(vtbl, kSlotFileRead, &FileRead_hook,
                     reinterpret_cast<void**>(&g_origFileRead));
    g_iface = iface; save_guard::NoteStorage(iface);
    if (save_guard::TwinProfileNone()) HookVTable(vtbl, 16, &FileName_hook, reinterpret_cast<void**>(&g_origFileName));
    CheckpointReplaySetReadHook(ok);

    AIMP_INFO("save probe: %s (ISteamRemoteStorage=%p, AI.exe base=%p size=0x%X)",
              ok ? "watching FileWrite/FileRead" : "FAILED to hook",
              iface, reinterpret_cast<void*>(g_imgBase),
              static_cast<unsigned>(g_imgEnd - g_imgBase));
    return ok;
}

bool SaveProbeSawWrite() { return g_sawWrite; }

void SaveProbeReport()
{
    if (!g_lockReady) { AIMP_WARN("save probe: not installed"); return; }
    EnterCriticalSection(&g_lock);
    AIMP_INFO("=== save probe: %d distinct call sites ===", g_siteCount);
    if (g_siteCount == 0)
        AIMP_INFO("  nothing yet. Trigger a save (an emergency phone / save station) "
                  "or load a save, then press this again.");
    for (int i = 0; i < g_siteCount; ++i)
    {
        const SiteRecord& r = g_sites[i];
        AIMP_INFO("  %-5s %-16s AI.exe+0x%06X  x%d  last %d bytes",
                  r.write ? "write" : "read", r.file,
                  static_cast<unsigned>(r.site - g_imgBase), r.count, r.lastSize);
    }
    LeaveCriticalSection(&g_lock);
}

} // namespace aimp
