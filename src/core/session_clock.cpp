#include "core/session_clock.h"
#include "core/log.h"
#include "net/pause_sync.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>

namespace aimp::session_clock {
namespace {

using TickFn = DWORD(WINAPI*)();
std::atomic<TickFn> g_base{nullptr};
std::atomic<bool> g_installed{false};
SRWLOCK g_installLock = SRWLOCK_INIT;

// Seqlock over the pause_sync::Clock fields: one writer (Session::Tick), any reader.
std::atomic<uint32_t> g_seq{0};
std::atomic<uint32_t> g_offset{0}, g_frozenAt{0};
std::atomic<bool> g_frozen{false};
// Writer-side bookkeeping (Session tick thread only).
pause_sync::Clock g_writer;
std::atomic<uint32_t> g_freezes{0}, g_total{0}, g_longest{0};

uint32_t Base()
{
    const TickFn base = g_base.load();
    return base ? static_cast<uint32_t>(base()) : static_cast<uint32_t>(GetTickCount64());
}

DWORD WINAPI MappedTickCount()
{
    const uint32_t base = Base();
    for (;;)
    {
        const uint32_t before = g_seq.load();
        if (before & 1) { YieldProcessor(); continue; }
        const uint32_t offset = g_offset.load(), frozenAt = g_frozenAt.load();
        const bool frozen = g_frozen.load();
        if (g_seq.load() != before) continue;
        return (frozen ? frozenAt : base) - offset;
    }
}

void Publish()
{
    g_seq.fetch_add(1);                       // odd: readers wait
    g_offset.store(g_writer.offset);
    g_frozenAt.store(g_writer.frozenAt);
    g_frozen.store(g_writer.frozen);
    g_seq.fetch_add(1);                       // even: consistent
}

void** FindImportSlot(HMODULE module, const char* dll, const char* name)
{
    auto* base = reinterpret_cast<uint8_t*>(module);
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return nullptr;
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return nullptr;
    for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp)
    {
        if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), dll) || !imp->OriginalFirstThunk) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots)
        {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal)) continue;
            auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (!strcmp(reinterpret_cast<const char*>(ibn->Name), name)) return reinterpret_cast<void**>(&slots->u1.Function);
        }
    }
    return nullptr;
}

} // namespace

bool Install()
{
    if (g_installed.load()) return true;
    AcquireSRWLockExclusive(&g_installLock);
    bool ok = g_installed.load();
    if (!ok)
    {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&MappedTickCount), &self);
        void** slot = self ? FindImportSlot(self, "KERNEL32.dll", "GetTickCount") : nullptr;
        DWORD protect = 0;
        if (slot && *slot != reinterpret_cast<void*>(&MappedTickCount) &&
            VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protect))
        {
            // Chain to what the slot holds now (kernel32, or the twin's skewed clock); the
            // mapped clock equals it until the first freeze, so nothing jumps here.
            g_base.store(reinterpret_cast<TickFn>(*slot));
            *slot = reinterpret_cast<void*>(&MappedTickCount);
            VirtualProtect(slot, sizeof(void*), protect, &protect);
            g_installed.store(ok = true);
        }
        if (ok) AIMP_INFO("session clock: the mod's GetTickCount import now excludes paused spans ([net] pause_sync)");
        else AIMP_ERR("session clock: the mod's GetTickCount import was not found; pauses are NOT excluded from session deadlines");
    }
    ReleaseSRWLockExclusive(&g_installLock);
    return ok;
}

bool Installed() { return g_installed.load(); }

void SetFrozen(bool frozen)
{
    if (!g_installed.load() || frozen == g_writer.frozen) return;
    const uint32_t base = Base();
    if (frozen)
    {
        g_writer.Freeze(base);
        g_freezes.fetch_add(1);
    }
    else
    {
        const uint32_t span = g_writer.Thaw(base);
        g_total.fetch_add(span);
        if (span > g_longest.load()) g_longest.store(span);
    }
    Publish();
}

uint32_t OffsetMs()
{
    if (!g_installed.load()) return 0;
    const uint32_t base = Base();
    return base - MappedTickCount();
}

Snapshot Read()
{
    Snapshot s;
    s.installed = g_installed.load();
    s.frozen = g_frozen.load();
    if (s.frozen) s.frozenForMs = Base() - g_frozenAt.load();
    s.totalFrozenMs = g_total.load();
    s.freezes = g_freezes.load();
    s.longestMs = (std::max)(g_longest.load(), s.frozenForMs);
    return s;
}

} // namespace aimp::session_clock
