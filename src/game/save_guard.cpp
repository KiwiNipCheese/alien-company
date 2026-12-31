#include "game/save_guard.h"
#include "game/checkpoint_slot.h"
#include "game/progress_guard.h"
#include "core/log.h"

#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace aimp::save_guard {
std::string Holds(const void* data, int size);
namespace {

using FileWrite_t = bool(__fastcall*)(void*, void*, const char*, const void*, int32_t);
using FileName_t  = bool(__fastcall*)(void*, void*, const char*);
using StreamOpen_t = uint64_t(__fastcall*)(void*, void*, const char*);
using StreamEnd_t = bool(__fastcall*)(void*, void*, uint64_t);

std::atomic<bool> g_installed{false}, g_failed{false}, g_blocked{false};
std::atomic<unsigned> g_writes{0}, g_deletes{0}, g_streams{0}, g_passed{0};
std::atomic<unsigned> g_captured{0}, g_capturedReads{0};
std::atomic<int> g_capturedNewest{-1};   // newest kept CHSV slot (index file cache)
SRWLOCK g_captureLock = SRWLOCK_INIT;
std::string g_captureDir;          // twin save capture; empty = off (g_captureLock)
std::atomic<unsigned> g_inFlight{0};
std::atomic<unsigned long long> g_lastWrite{0};
std::atomic<void*> g_storage{nullptr};
SRWLOCK g_progressLock = SRWLOCK_INIT; progress_guard::Guard g_progress; std::string g_twinProfile;     // g_progressLock
std::atomic<bool> g_twinHold{false}; std::atomic<unsigned> g_allowed{0};   // SetTwinHold
std::atomic<bool> g_foreign{false};                  // SetBlocked
std::atomic<unsigned long long> g_notSavedAt{0};     // GetTickCount64 of the last CHSV write that is kept nowhere
SRWLOCK g_lock = SRWLOCK_INIT;
char g_last[64] = {};
uint64_t g_open[8] = {};          // pass-through stream handles not yet closed (g_lock)
FileWrite_t  o_FileWrite = nullptr;
FileName_t   o_FileForget = nullptr, o_FileDelete = nullptr;
StreamOpen_t o_StreamOpen = nullptr;
StreamEnd_t  o_StreamClose = nullptr, o_StreamCancel = nullptr;
constexpr uint64_t kInvalidStream = ~0ull;   // k_UGCFileStreamHandleInvalid

void Remember(const char* name)
{
    AcquireSRWLockExclusive(&g_lock);
    strncpy_s(g_last, name ? name : "?", _TRUNCATE);
    ReleaseSRWLockExclusive(&g_lock);
}

// Brackets one pass-through call that changes the Cloud: it is in flight from
// entry to return, and "just written" until the quiet period after it.
struct InFlight
{
    InFlight() { g_inFlight.fetch_add(1); }
    ~InFlight() { g_lastWrite.store(GetTickCount64()); g_inFlight.fetch_sub(1); }
};

void TrackStream(uint64_t handle, bool open)
{
    if (handle == kInvalidStream || !handle) return;
    AcquireSRWLockExclusive(&g_lock);
    for (auto& slot : g_open)
    {
        if (open && !slot) { slot = handle; break; }
        if (!open && slot == handle) { slot = 0; break; }
    }
    ReleaseSRWLockExclusive(&g_lock);
}

// --- twin save capture ------------------------------------------------------
constexpr int32_t kCaptureMaxBytes = 8 * 1024 * 1024;
const char kNewestIndex[] = "newest-checkpoint.txt";
// A plain save file name: "CHSV01.ais", "PROGRESSION.ais". Never a path.
bool CaptureName(const char* name)
{
    if (!name) return false;
    const size_t n = strnlen_s(name, 64);
    if (n < 5 || n >= 64 || _stricmp(name + n - 4, ".ais")) return false;
    for (size_t i = 0; i < n; ++i)
    {
        const char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
    }
    return true;
}
int CheckpointSlotOf(const char* name)
{
    if (!_stricmp(name, "CHSV00.ais")) return 0;
    if (!_stricmp(name, "CHSV01.ais")) return 1;
    return -1;
}
std::string CaptureDir()
{
    AcquireSRWLockShared(&g_captureLock);
    std::string dir = g_captureDir;
    ReleaseSRWLockShared(&g_captureLock);
    return dir;
}
bool WriteWhole(const std::string& path, const void* data, DWORD size)
{
    const std::string temporary = path + ".tmp";
    const HANDLE f = CreateFileA(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const bool ok = (!size || WriteFile(f, data, size, &written, nullptr)) && written == size;
    CloseHandle(f);
    return ok && MoveFileExA(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
void Capture(const char* name, const void* data, int32_t size)
{
    const std::string dir = CaptureDir();
    if (dir.empty() || !CaptureName(name) || !data || size <= 0 || size > kCaptureMaxBytes) return;
    if (!WriteWhole(dir + "\\" + name, data, static_cast<DWORD>(size)))
    {
        AIMP_WARN("save guard: twin capture of %s (%d bytes) failed (%lu)", name, size, GetLastError());
        return;
    }
    ++g_captured;
    checkpoint_slot::Wrote(name);
    const int slot = CheckpointSlotOf(name);
    if (slot >= 0)
    {
        const char digit = static_cast<char>('0' + slot);
        if (WriteWhole(dir + "\\" + kNewestIndex, &digit, 1)) g_capturedNewest = slot;
    }
    AIMP_INFO("save guard: twin capture kept %s (%d bytes)%s", name, size, slot >= 0 ? "; newest checkpoint slot recorded" : "");
}

// --- the session's own newest save (SessionBegin) ----------------------------
SRWLOCK g_sessionLock = SRWLOCK_INIT;
std::vector<uint8_t> g_session;    // g_sessionLock; empty: no such session
std::atomic<unsigned> g_sessionWrites{0}, g_sessionReads{0};
void SessionWrite(const char* name, const void* data, int32_t size)
{
    if (!CaptureName(name) || CheckpointSlotOf(name) < 0 || !data || size <= 0 || size > kCaptureMaxBytes) return;
    AcquireSRWLockExclusive(&g_sessionLock);
    const bool on = !g_session.empty();
    if (on) g_session.assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    ReleaseSRWLockExclusive(&g_sessionLock);
    if (!on) return;
    ++g_sessionWrites;
    AIMP_INFO("save guard: %s (%d bytes) is this session's newest save now; kept: %s", name, size, Holds(data, size).c_str());
}

// thiscall methods reached through __fastcall (ecx = this, edx unused).
bool __fastcall Hk_FileWrite(void* self, void* edx, const char* name, const void* data, int32_t size)
{
    if (HoldsProgress(self, name)) return true;
    if (!g_blocked.load() && g_twinHold.load())
    {
        ++g_allowed; Remember(name);
        AIMP_INFO("save guard: this write goes to the Steam Cloud on a player's PC: %s (%d bytes); kept aside here, it holds: %s", name ? name : "?", size, Holds(data, size).c_str());
        Capture(name, data, size);
        return true;
    }
    if (!g_blocked.load()) { ++g_passed; InFlight busy; return o_FileWrite(self, edx, name, data, size); }
    ++g_writes; Remember(name);
    AIMP_INFO("save guard: Steam Cloud write dropped: %s (%d bytes)", name ? name : "?", size);
    Capture(name, data, size);
    SessionWrite(name, data, size);
    if (g_foreign.load() && CaptureName(name) && CheckpointSlotOf(name) >= 0) g_notSavedAt = GetTickCount64();
    return true;
}
bool __fastcall Hk_FileForget(void* self, void* edx, const char* name)
{
    if (!g_blocked.load() && !g_twinHold.load()) { ++g_passed; InFlight busy; return o_FileForget(self, edx, name); }
    ++g_deletes; Remember(name);
    AIMP_INFO("save guard: Steam Cloud forget dropped: %s", name ? name : "?");
    return true;
}
bool __fastcall Hk_FileDelete(void* self, void* edx, const char* name)
{
    if (!g_blocked.load() && !g_twinHold.load()) { ++g_passed; InFlight busy; return o_FileDelete(self, edx, name); }
    ++g_deletes; Remember(name);
    AIMP_INFO("save guard: Steam Cloud delete dropped: %s", name ? name : "?");
    return true;
}
uint64_t __fastcall Hk_StreamOpen(void* self, void* edx, const char* name)
{
    if (!g_blocked.load() && !g_twinHold.load())
    {
        ++g_passed;
        uint64_t handle = kInvalidStream;
        { InFlight busy; handle = o_StreamOpen(self, edx, name); }
        TrackStream(handle, true);
        return handle;
    }
    ++g_streams; Remember(name);
    AIMP_WARN("save guard: Steam Cloud stream write refused: %s", name ? name : "?");
    return kInvalidStream;
}
// UGCFileWriteStreamHandle_t is 8 bytes on the stack after `this` (thiscall).
bool __fastcall Hk_StreamClose(void* self, void* edx, uint64_t handle)
{
    if (handle == kInvalidStream) return false;   // a refused (blocked) stream: what Steam answers
    bool ok = false;
    { InFlight busy; ok = o_StreamClose(self, edx, handle); }
    TrackStream(handle, false);
    return ok;
}
bool __fastcall Hk_StreamCancel(void* self, void* edx, uint64_t handle)
{
    if (handle == kInvalidStream) return false;
    bool ok = false;
    { InFlight busy; ok = o_StreamCancel(self, edx, handle); }
    TrackStream(handle, false);
    return ok;
}

} // namespace

bool Install(void* storage)
{
    if (g_installed.load()) return true;
    if (g_failed.load()) return false;
    if (!storage)
    {
        HMODULE api = GetModuleHandleA("steam_api.dll");
        if (!api) return false;
        using Accessor = void*(__cdecl*)();
        auto accessor = reinterpret_cast<Accessor>(GetProcAddress(api, "SteamRemoteStorage"));
        storage = accessor ? accessor() : nullptr;
        if (!storage) return false;   // SteamAPI_Init has not run yet: try again later
    }
    g_storage = storage;
    void** table = *reinterpret_cast<void***>(storage);
    DWORD prot = 0;
    if (!VirtualProtect(table, 10 * sizeof(void*), PAGE_READWRITE, &prot))
    {
        AIMP_ERR("save guard: cannot unprotect ISteamRemoteStorage vtable (%lu); saves are NOT guarded", GetLastError());
        g_failed = true;
        return false;
    }
    o_FileWrite  = reinterpret_cast<FileWrite_t>(table[0]);
    o_FileForget = reinterpret_cast<FileName_t>(table[2]);
    o_FileDelete = reinterpret_cast<FileName_t>(table[3]);
    o_StreamOpen = reinterpret_cast<StreamOpen_t>(table[6]);
    o_StreamClose  = reinterpret_cast<StreamEnd_t>(table[8]);
    o_StreamCancel = reinterpret_cast<StreamEnd_t>(table[9]);
    table[0] = reinterpret_cast<void*>(&Hk_FileWrite);
    table[2] = reinterpret_cast<void*>(&Hk_FileForget);
    table[3] = reinterpret_cast<void*>(&Hk_FileDelete);
    table[6] = reinterpret_cast<void*>(&Hk_StreamOpen);
    table[8] = reinterpret_cast<void*>(&Hk_StreamClose);
    table[9] = reinterpret_cast<void*>(&Hk_StreamCancel);
    VirtualProtect(table, 10 * sizeof(void*), prot, &prot);
    g_installed = true;
    AIMP_INFO("save guard: installed on ISteamRemoteStorage %p (writes %s)", storage,
              g_blocked.load() ? "BLOCKED" : "pass through");
    return true;
}

bool NotSavedNow()
{
    const auto at = g_notSavedAt.load();
    return at && GetTickCount64() - at < 10000;
}
// ISteamRemoteStorage012 slot 10, FileExists. `otherwise`: Steam cannot be asked.
static bool Asks(void* storage, const char* file, bool otherwise)
{
    __try { return reinterpret_cast<FileName_t>((*reinterpret_cast<void***>(storage))[10])(storage, nullptr, file); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return otherwise; }
}
bool HoldsProgress(void* storage, const char* file)
{
    if (!progress_guard::IsProgress(file)) return false;
    AcquireSRWLockShared(&g_progressLock); const bool none = g_twinProfile == "none"; ReleaseSRWLockShared(&g_progressLock);
    bool exists = true;          // not to be told: as if it were there
    if (none) exists = GetFileAttributesA((CaptureDir() + "\\PROGRESSION.ais").c_str()) != INVALID_FILE_ATTRIBUTES;      // there once it has been written
    else exists = Asks(storage, file, true);
    AcquireSRWLockExclusive(&g_progressLock);
    const bool read = g_progress.read, go = g_progress.Write(file, exists); const unsigned held = g_progress.held;
    ReleaseSRWLockExclusive(&g_progressLock);
    if (!go) AIMP_WARN("save guard: a write of %s is held back: this game has not read the player's own file (%u so far); the file stays as it is", file, held);
    else if (!read) AIMP_INFO("save guard: %s is written for the first time: this account has none", file);
    return !go;
}
void NoteRead(const char* file, int bytes)
{
    if (!progress_guard::IsProgress(file)) return;
    AcquireSRWLockExclusive(&g_progressLock); g_progress.Read(file, bytes); ReleaseSRWLockExclusive(&g_progressLock);
}
void SetTwinProfile(const std::string& path)
{
    AcquireSRWLockExclusive(&g_progressLock); g_twinProfile = path; ReleaseSRWLockExclusive(&g_progressLock);
    if (!path.empty()) AIMP_INFO("save guard: twin: PROGRESSION.ais is %s", path == "none" ? "not there" : "a file of the test");
}
bool TwinProfileNone() { AcquireSRWLockShared(&g_progressLock); const bool none = g_twinProfile == "none"; ReleaseSRWLockShared(&g_progressLock); return none; }
int TwinProfileRead(const char* file, void* data, int capacity, int original)
{
    if (!progress_guard::IsProgress(file)) return original;
    AcquireSRWLockShared(&g_progressLock); std::string path = g_twinProfile; ReleaseSRWLockShared(&g_progressLock);
    if (path.empty()) return original;
    const bool damaged = path.rfind("damaged:", 0) == 0; if (damaged) path = path.substr(8);
    if (path == "none" || !data || capacity <= 0) return 0;
    const HANDLE f = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD read = 0; const bool ok = ReadFile(f, data, static_cast<DWORD>(capacity), &read, nullptr) != 0; CloseHandle(f);
    if (damaged && read > 0x300) static_cast<uint8_t*>(data)[0x300] ^= 0xFF;
    return ok ? static_cast<int>(read) : 0;
}
void SetTwinHold() { g_twinHold = true; }
void TwinForgetCaptured() { const std::string dir = CaptureDir(); if (g_twinHold.load() && !dir.empty()) SetCaptureDirectory(dir, true); }
void SetBlocked(bool blocked, bool foreign)
{
    g_foreign = blocked && (foreign || g_foreign.load());
    if (!blocked) g_notSavedAt = 0;
    if (blocked && !g_installed.load()) Install();
    if (g_blocked.exchange(blocked) != blocked)
        AIMP_INFO("save guard: Steam Cloud writes %s", blocked ? "blocked for this session" : "allowed");
}

void SetCaptureDirectory(const std::string& directory, bool fresh)
{
    if (!directory.empty())
    {
        CreateDirectoryA(directory.c_str(), nullptr);
        if (fresh)
        {
            WIN32_FIND_DATAA found{};
            const HANDLE h = FindFirstFileA((directory + "\\*").c_str(), &found);
            if (h != INVALID_HANDLE_VALUE)
            {
                do
                {
                    if (!(found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
                        DeleteFileA((directory + "\\" + found.cFileName).c_str());
                } while (FindNextFileA(h, &found));
                FindClose(h);
            }
        }
    }
    AcquireSRWLockExclusive(&g_captureLock);
    g_captureDir = directory;
    ReleaseSRWLockExclusive(&g_captureLock);
    int newest = -1;
    if (!directory.empty())
    {
        const HANDLE f = CreateFileA((directory + "\\" + kNewestIndex).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                     OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE)
        {
            char digit = 0;
            DWORD read = 0;
            if (ReadFile(f, &digit, 1, &read, nullptr) && read == 1 && (digit == '0' || digit == '1')) newest = digit - '0';
            CloseHandle(f);
        }
    }
    g_capturedNewest = newest;
    if (!directory.empty())
        AIMP_INFO("save guard: twin save capture into %s (%s; newest kept checkpoint slot %d)", directory.c_str(),
                  fresh ? "fresh" : "kept from the parent process", newest);
}

int CapturedRead(const char* file, void* data, int capacity, int original)
{
    const std::string dir = CaptureDir();
    if (dir.empty() || !CaptureName(file) || !data || capacity <= 0) return original;
    const HANDLE f = CreateFileA((dir + "\\" + file).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return original;
    LARGE_INTEGER size{};
    DWORD read = 0;
    const bool ok = GetFileSizeEx(f, &size) && size.QuadPart > 0 && size.QuadPart <= kCaptureMaxBytes &&
                    ReadFile(f, data, static_cast<DWORD>((std::min)(size.QuadPart, static_cast<LONGLONG>(capacity))), &read, nullptr);
    CloseHandle(f);
    if (!ok || !read) return original;
    ++g_capturedReads;
    return static_cast<int>(read);
}

void SessionBegin(const void* source, size_t size)
{
    if (!source || !size || size > static_cast<size_t>(kCaptureMaxBytes)) return;
    SetBlocked(true);
    AcquireSRWLockExclusive(&g_sessionLock);
    g_session.assign(static_cast<const uint8_t*>(source), static_cast<const uint8_t*>(source) + size);
    ReleaseSRWLockExclusive(&g_sessionLock);
    AIMP_INFO("save guard: this session has its own saves from now on (it began with %u bytes); the campaign's CHSV files are not read; kept: %s", static_cast<unsigned>(size), Holds(source, static_cast<int>(size)).c_str());
}
bool SessionKept()
{
    AcquireSRWLockShared(&g_sessionLock);
    const bool on = !g_session.empty();
    ReleaseSRWLockShared(&g_sessionLock);
    return on;
}
// What a save holds, for the log: its level (the name at +32, as the game's own serializer writes it) and a sum over all its bytes.
std::string Holds(const void* data, int size)
{
    if (!data || size < 96) return "nothing";
    const auto* p = static_cast<const uint8_t*>(data);
    std::string level;
    for (int i = 32; i < 96 && p[i] >= 0x20 && p[i] < 0x7F; ++i) level += static_cast<char>(p[i]);
    uint32_t sum = 2166136261u;
    for (int i = 0; i < size; ++i) sum = (sum ^ p[i]) * 16777619u;
    char text[96];
    snprintf(text, sizeof text, "%.64s sum %08X", level.empty() ? "?" : level.c_str(), sum);
    return text;
}
int SessionRead(const char* file, void* data, int capacity, int original)
{
    // Only while writes are blocked: read as the campaign's and then written into it, another world would take the campaign's place.
    if (!g_blocked.load() || !CaptureName(file) || CheckpointSlotOf(file) < 0 || !data || capacity <= 0) return original;
    static std::atomic<DWORD> said{0};      // a load asks once, a menu many times in a row: one line for each, or nobody can tell which save a load after a game over got
    const DWORD now = GetTickCount();
    const bool say = SessionKept() && (g_sessionReads.load() == 0 || now - said.exchange(now) > 2000);
    const std::string campaign = say ? Holds(data, (std::min)(original, capacity)) : std::string();      // Steam's own answer, before it is replaced
    int size = 0;
    AcquireSRWLockShared(&g_sessionLock);
    if (!g_session.empty())
    {
        size = static_cast<int>((std::min)(g_session.size(), static_cast<size_t>(capacity)));
        memcpy(data, g_session.data(), static_cast<size_t>(size));
    }
    ReleaseSRWLockShared(&g_sessionLock);
    if (!size) return original;
    ++g_sessionReads;
    if (say)
        AIMP_INFO("save guard: a read of %s is answered with this session's newest save (%d bytes, %u newer than its beginning), not with the campaign's; given: %s; the campaign's file: %s",
                  file, size, g_sessionWrites.load(), Holds(data, size).c_str(), campaign.c_str());
    return size;
}

int CapturedNewestCheckpointSlot() { return g_capturedNewest.load(); }
bool Blocked() { return g_blocked.load(); }
void NoteStorage(void* storage) { if (storage) g_storage = storage; }
bool Exists(const char* file)
{
    if (progress_guard::IsProgress(file)) { AcquireSRWLockShared(&g_progressLock); const bool none = g_twinProfile == "none"; ReleaseSRWLockShared(&g_progressLock); if (none) return false; }
    void* storage = g_storage.load();
    if (!storage || !file) return false;
    return Asks(storage, file, false);
}

Stats Read()
{
    Stats s;
    s.installed = g_installed.load(); s.failed = g_failed.load(); s.blocked = g_blocked.load();
    s.writes = g_writes.load(); s.deletes = g_deletes.load(); s.streams = g_streams.load(); s.passed = g_passed.load();
    s.inFlight = g_inFlight.load(); s.lastWriteTick = g_lastWrite.load();
    s.allowed = g_allowed.load();
    AcquireSRWLockShared(&g_progressLock); s.progressHeld = g_progress.held; s.progressPassed = g_progress.passed; s.progressRead = g_progress.read; ReleaseSRWLockShared(&g_progressLock);
    s.captured = g_captured.load(); s.capturedReads = g_capturedReads.load();
    AcquireSRWLockShared(&g_lock);
    memcpy(s.last, g_last, sizeof(s.last));
    for (uint64_t handle : g_open) s.openStreams += handle ? 1u : 0u;
    ReleaseSRWLockShared(&g_lock);
    s.capturedNewestSlot = CapturedNewestCheckpointSlot();
    AcquireSRWLockShared(&g_sessionLock);
    s.sessionBytes = static_cast<unsigned>(g_session.size());
    ReleaseSRWLockShared(&g_sessionLock);
    s.sessionWrites = g_sessionWrites.load(); s.sessionReads = g_sessionReads.load();
    return s;
}

std::string Json()
{
    const Stats s = Read();
    char out[520];
    _snprintf_s(out, sizeof(out), _TRUNCATE,
                "{\"installed\":%s,\"failed\":%s,\"blocked\":%s,\"writes\":%u,\"deletes\":%u,\"streams\":%u,\"passed\":%u,"
                "\"inFlight\":%u,\"openStreams\":%u,\"lastWriteTick\":%llu,\"last\":\"%s\","
                "\"captured\":%u,\"capturedReads\":%u,\"capturedNewestSlot\":%d,"
                "\"sessionBytes\":%u,\"sessionWrites\":%u,\"sessionReads\":%u}",
                s.installed ? "true" : "false", s.failed ? "true" : "false", s.blocked ? "true" : "false",
                s.writes, s.deletes, s.streams, s.passed, s.inFlight, s.openStreams, s.lastWriteTick, s.last,
                s.captured, s.capturedReads, s.capturedNewestSlot, s.sessionBytes, s.sessionWrites, s.sessionReads);
    return out;
}

} // namespace aimp::save_guard
