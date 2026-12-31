#include "game/script_lock_guard.h"
#include "game/crowd_test.h"
#include "core/twin.h"
#include "core/twin_fault.h"
#include "game/engine_clock.h"
#include "game/ragdoll_pose.h"
#include "game/grab_partner.h"
#include "game/file_reader_note.h"
#include "game/alien_paired_native.h"
#include "game/full_player_explosion.h"
#include "game/native_event_relay.h"
#include "core/log.h"
#include "core/session_clock.h"
#include "net/feature_recovery.h"
#include "game/npc_paired_native.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/game_state.h"
#include "game/native_health_sync.h"
#include "game/npc_death_fall.h"
#include "game/native_net_capture.h"
#include "game/npc_position_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/player_teleport.h"
#include "game/save_guard.h"
#include "game/stats_guard.h"
#include "game/own_profile.h"
#include "game/load_watch.h"
#include "game/debug_checkpoint.h"
#include "game/tech_comms_scope.h"
#include "game/active_level.h"
#include "net/link_profile.h"
#include "net/transport.h"
#include "game/session_guards.h"
#include "game/character_spawn.h"
#include "net/load_channel.h"
#include "net/session.h"
#include "game/level_registry.h"

#include <windows.h>
#include <xinput.h>
#include <d3d11.h>
#include <dxgi.h>
#include <mmdeviceapi.h>
#include <audiopolicy.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "game/access_native.h"
#include "game/tool_native.h"
#include "game/rewire_relay.h"
#include "game/spectate.h"
#include "game/full_player_traversal.h"
#include "game/copy_camera_gate.h"
#include "game/own_effects.h"
#include "game/own_acts.h"
#include "game/view_trace.h"
#include "net/load_wait.h"
#include "game/twin_items.h"
#include "game/loot_seed.h"
#include "game/give_item.h"
#include "game/copy_steps.h"
#include "core/audio_tap.h"
#include "game/move_trace.h"
#include "game/copy_drive.h"
#include "game/pickup_native.h"
#include "game/npc_replica_native.h"
#include "game/npc_target.h"
#include "game/npc_pose_native.h"
#include "core/config.h"
#include "game/objective_mirror.h"
#include "game/copy_smooth.h"
#include "game/copy_wound.h"
#include "game/copy_sight.h"
#include "game/tracker_partner.h"
#include "game/story_triggers.h"
#include "net/ping.h"
#include "game/player_keys.h"
#include "game/copy_pose.h"
#include "game/beat_relay.h"
#include "game/twin_items_model.h"
#include "game/player_hiding_native.h"

// Twin testbed runtime. See twin.h. Only reached when the launcher set
// AIMP_TWIN; production installs never set it, so nothing below runs there.
//
// Everything here redirects the game's own import-table entries (window,
// focus, cursor, keyboard, gamepad, Steam save writes) so a developer's copy of
// the game runs hidden, silent and isolated from the physical keyboard, mouse
// and pads, and never writes the Steam Cloud saves.

extern "C" void* g_proxyTargets[];  // src/loader/xinput1_3_stubs.cpp: [3] GetCapabilities, [6] GetState, [7] SetState

namespace aimp::twin {
namespace {

// --- retail AI.exe (sha256 DDE66521...) -------------------------------------
constexpr DWORD     kExeTimeDateStamp = 0x54E3199D;
constexpr DWORD     kExeSizeOfImage   = 0x01F81000;
// Focus byte written by the main WndProc (00A12850): WM_SETFOCUS sets it,
// WM_KILLFOCUS clears it. Keyboard/mouse device updates (00A0E5B0) discard
// input while it is zero, and an idle-click path calls SetFocus (00A12DC9).
constexpr uintptr_t kFocusByteRva     = 0x01651298 - 0x00400000;

// --- settings resolved at DllMain time --------------------------------------
struct Settings
{
    bool active = false, headless = false, blockSaves = true, mute = true;
    bool nativeNetCapture = false;   // [twin] native_net_capture (game/native_net_capture.h)
    bool nativeNetInject = false;    // [twin] native_net_inject (same)
    bool holdBodies = false;         // [twin] hold_bodies (game/load_watch.h): a first load that never ends
    bool captureSaves = false;       // [twin] capture_saves (game/save_guard.h twin save capture)
    bool keepFriendItems = false;    // [twin] keep_friend_items
    char checkpointFile[MAX_PATH] = {};  // [twin] checkpoint_file (twin.h CheckpointFile)
    int  frameCap = 30;
    char instance[32] = {};
    char moduleDir[MAX_PATH] = {};
    bool identityOk = false;
    unsigned patched = 0, patchFailed = 0;
};
Settings g;
// Follow bot (see BotTick); declared early because the ini reader sets it.
std::atomic<int> g_botMode{0};              // 0 off, 1 follow, 2 aim (twin-aim:<id>), 3 approach (twin-approach:<id>)
std::atomic<uint32_t> g_approachTarget{0};  // twin-approach:<id>: walk up to this character (scenario alien_kill)
constexpr float kApproachStopM = 0.8f;
float            g_botFollowM = 2.5f;
XINPUT_GAMEPAD   g_botPad{};                // guarded by g_padLock
// Arrival placement ([twin] arrival = x,y,z, or the name of one of the active level's generated
// arrival points, e.g. Spawn_FromTechHub: game/level_manifest.h ArrivalRef), see ArrivalReady().
bool  g_arrivalSet = false;
float g_arrivalPoint[3] = {};
char  g_arrivalName[64] = {};
// [twin] start_health = N: this instance's own player starts the session at N
// HP (one native commit before the load barrier reports loaded), so a client
// can begin damaged at a value the host's player does not share (scenario
// admission_hp). See StartHealthReady().
unsigned g_startHealth = 0;
bool g_qteHold = false;          // [twin] qte_response = hold (QteHold)
// NPC ownership experiment ([twin] npc_remote_owned, npc_ownership_census_s),
// see NpcRemoteOwned() and game/npc_ownership.h.
int   g_npcRemoteOwned = 0;
int   g_npcCensusS = 0;
// [twin] equipment_nested_trigger_probe = 1: deterministic trigger for the
// immediate-trigger pass a remote equipment restore must not run in
// (game/trigger_phase.h, FullPlayerEquipmentSetNestedTriggerProbe).
bool  g_equipmentNestedProbe = false;
// Two-PC conditions (twin.h): [twin] link_* (net/link_profile.h; g_linkIni keeps
// the ini's values for twin-link:reset).
link_profile::Profile g_link, g_linkIni;
HMODULE  g_self = nullptr;
uintptr_t g_exe = 0;

std::atomic<HWND>     g_gameWindow{nullptr};
WNDPROC               g_gameProc = nullptr;
std::atomic<unsigned> g_activationPosts{0}, g_focusWrites{0}, g_swallowed{0}, g_showsHidden{0};
std::atomic<unsigned> g_mutedSessions{0}, g_muteScans{0};
std::atomic<unsigned> g_padPolls{0};
// Screenshots of the hidden window: on request (twin-shot:<label>) and, with
// [twin] recorder_s > 0, a flight recorder keeping the last 8 frames.
SRWLOCK               g_shotLock = SRWLOCK_INIT;
std::string           g_shotLabel;
std::atomic<bool>     g_shotRequested{false};
std::atomic<unsigned> g_shots{0}, g_shotFailures{0};
int                   g_recorderS = 0;
std::atomic<unsigned> g_videoFrames{0};
bool                  g_videoFull = false;  // its frames in the size of the window instead of half of it
int                   g_videoMs = 0;      // [twin] video_ms: one frame every N ms into aimp-agent\video (a film of the run)
std::vector<std::string> g_recorderFiles;
ULONGLONG             g_windowCreatedAt = 0;
double                g_fps = 0.0;
std::atomic<uint64_t> g_presents{0};   // Presents seen (frames), for frame-count waits

// --- deferred logging: buffer until BootThread opens aimp.log ---------------
SRWLOCK  g_logLock = SRWLOCK_INIT;
char     g_early[16384];
size_t   g_earlyUsed = 0;
std::atomic<bool> g_logReady{false};

void Log(char level, const char* fmt, ...)
{
    const DWORD saved = GetLastError();
    char body[600];
    va_list args; va_start(args, fmt);
    _vsnprintf_s(body, sizeof(body), _TRUNCATE, fmt, args);
    va_end(args);
    if (g_logReady.load(std::memory_order_acquire))
    {
        LogWrite(level == 'E' ? "ERR " : level == 'W' ? "WARN" : "INFO", "twin: %s", body);
    }
    else
    {
        AcquireSRWLockExclusive(&g_logLock);
        const int n = _snprintf_s(g_early + g_earlyUsed, sizeof(g_early) - g_earlyUsed,
                                  _TRUNCATE, "%c|%s\n", level, body);
        if (n > 0) g_earlyUsed += static_cast<size_t>(n);
        ReleaseSRWLockExclusive(&g_logLock);
    }
    SetLastError(saved);
}

// ---------------------------------------------------------------------------
// ini [twin] reader, kernel32 only (DllMain-safe).
// ---------------------------------------------------------------------------
constexpr const char* kFaults[] = {"station_load", "station_timer", "copy_still", "npc_still", "copy_trigger"};
static_assert(sizeof(kFaults) / sizeof(*kFaults) == size_t(Fault::Count));
void ReadFaults(const char* v)
{
    faultClock = GetTickCount();
    while (*v)
    {
        while (*v == ',' || *v == ' ') ++v;
        const size_t n = strcspn(v, ",@ ");
        if (!n) break;
        bool known = false; const char* name = v; v += n;
        const uint32_t from = *v == '@' ? static_cast<uint32_t>((std::max)(0, atoi(v + 1))) : 0;
        const char* dash = *v == '@' ? strpbrk(v, "-,") : nullptr;
        const uint32_t to = dash && *dash == '-' ? static_cast<uint32_t>((std::max)(0, atoi(dash + 1))) : 0;
        for (size_t i = 0; i < size_t(Fault::Count); ++i)
            if (strlen(kFaults[i]) == n && !_strnicmp(kFaults[i], name, n)) { faultFrom[i] = from + 1; faultTo[i] = to; known = true; Log('W', "[twin] fault %s is back on purpose, from %u s on, until %u s (0: to the end)", kFaults[i], from, to); }
        if (!known) Log('E', "[twin] fault %.*s: no such fault", static_cast<int>(n), name);
        v += strcspn(v, ",");
    }
}
bool ParseBool(const char* v)
{ return !_stricmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "yes") || !_stricmp(v, "on"); }

void ReadIni()
{
    char path[MAX_PATH];
    if (_snprintf_s(path, sizeof(path), _TRUNCATE, "%s\\aimp.ini", g.moduleDir) < 0) return;
    const HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                 OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    static char text[32768];
    DWORD size = 0;
    const BOOL ok = ReadFile(f, text, sizeof(text) - 1, &size, nullptr);
    CloseHandle(f);
    if (!ok) return;
    text[size] = 0;
    bool inTwin = false;
    for (char* cursor = text; *cursor; )
    {
        char* line = cursor;
        char* nl = line;
        while (*nl && *nl != '\n' && *nl != '\r') ++nl;
        cursor = *nl ? nl + 1 : nl;
        *nl = 0;
        while (*line == ' ' || *line == '\t') ++line;
        if (!*line || *line == ';' || *line == '#') continue;
        if (*line == '[') { if (char* c = strchr(line, ']')) *c = 0; inTwin = !_stricmp(line + 1, "twin"); continue; }
        if (!inTwin) continue;
        char* eq = strchr(line, '='); if (!eq) continue; *eq = 0;
        char* key = line; char* val = eq + 1;
        for (char* e = key + strlen(key); e > key && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        while (*val == ' ' || *val == '\t') ++val;
        if (char* c = strchr(val, ';')) *c = 0;
        for (char* e = val + strlen(val); e > val && (e[-1] == ' ' || e[-1] == '\t'); ) *--e = 0;
        if      (!_stricmp(key, "headless"))    g.headless   = ParseBool(val);
        else if (!_stricmp(key, "frame_cap"))   g.frameCap   = atoi(val);
        else if (!_stricmp(key, "block_saves")) g.blockSaves = ParseBool(val);
        else if (!_stricmp(key, "mute"))        g.mute       = ParseBool(val);
        else if (!_stricmp(key, "bot"))         g_botMode    = !_stricmp(val, "follow") ? 1 : 0;
        else if (!_stricmp(key, "follow_m"))    g_botFollowM = static_cast<float>(atof(val));
        else if (!_stricmp(key, "recorder_s"))  g_recorderS  = atoi(val);
        else if (!_stricmp(key, "video_ms"))    g_videoMs    = (std::max)(0, atoi(val));
        else if (!_stricmp(key, "native_net_capture")) g.nativeNetCapture = ParseBool(val);
        else if (!_stricmp(key, "native_net_inject"))  g.nativeNetInject  = ParseBool(val);
        else if (!_stricmp(key, "capture_saves"))      g.captureSaves     = ParseBool(val);
        else if (!_stricmp(key, "keep_friend_items"))  g.keepFriendItems  = ParseBool(val);
        else if (!_stricmp(key, "hold_bodies"))        g.holdBodies       = ParseBool(val);
        else if (!_stricmp(key, "profile_file"))       save_guard::SetTwinProfile(val);
        else if (!_stricmp(key, "checkpoint_file"))    strncpy_s(g.checkpointFile, val, _TRUNCATE);
        else if (!_stricmp(key, "npc_remote_owned"))       g_npcRemoteOwned = (std::max)(0, (std::min)(2, atoi(val)));
        else if (!_stricmp(key, "npc_ownership_census_s")) g_npcCensusS = (std::max)(0, (std::min)(90, atoi(val)));
        else if (!_stricmp(key, "equipment_nested_trigger_probe")) g_equipmentNestedProbe = ParseBool(val);
        else if (!_stricmp(key, "fault")) ReadFaults(val);
        else if (!_stricmp(key, "qte_response")) g_qteHold = !_stricmp(val, "hold");
        else if (!_stricmp(key, "start_health")) g_startHealth = static_cast<unsigned>((std::max)(0, (std::min)(65535, atoi(val))));
        else if (!_strnicmp(key, "link_", 5))
        {
            bool known = false;
            if (!link_profile::ParseKey(key, val, g_link, &known))
                Log('W', "[twin] %s = %s ignored: %s", key, val, known ? "not a valid value" : "no such link knob");
        }
        else if (!_stricmp(key, "loot_seed_offset"))
            // One loot-seed knob only: the barrier's agreed
            // seed is written after every coordinated pool restore (game/loot_seed.h),
            // which would overwrite a time()+N ctor seed anyway.
            Log('W', "[twin] loot_seed_offset = %s ignored: use [debug] loot_seed_offset (the agreed loot seed + N, "
                     "written after the coordinated pool restore; game/loot_seed.h)", val);
        else if (!_stricmp(key, "arrival") && val[0] && (isalpha(static_cast<unsigned char>(val[0])) || val[0] == '_'))
        {
            strncpy_s(g_arrivalName, val, _TRUNCATE);
            g_arrivalSet = true;    // the point is resolved per load from the active level's manifest
        }
        else if (!_stricmp(key, "arrival"))
        {
            g_arrivalName[0] = 0;
            float p[3] = {};
            g_arrivalSet = sscanf_s(val, "%f%*[ ,]%f%*[ ,]%f", &p[0], &p[1], &p[2]) == 3 &&
                           std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]) &&
                           fabsf(p[0]) < 100000 && fabsf(p[1]) < 100000 && fabsf(p[2]) < 100000;
            if (g_arrivalSet) memcpy(g_arrivalPoint, p, sizeof(p));
        }
    }
}

// ---------------------------------------------------------------------------
// Import-table redirection, by name or ordinal, with the original kept.
// ---------------------------------------------------------------------------
void** FindImportSlot(HMODULE module, const char* dll, const char* name, WORD ordinal)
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
        if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), dll)) continue;
        if (!imp->OriginalFirstThunk) continue;   // no name table: cannot match safely
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->OriginalFirstThunk);
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA32*>(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots)
        {
            if (IMAGE_SNAP_BY_ORDINAL32(names->u1.Ordinal))
            {
                if (ordinal && IMAGE_ORDINAL32(names->u1.Ordinal) == ordinal)
                    return reinterpret_cast<void**>(&slots->u1.Function);
            }
            else if (name)
            {
                auto* ibn = reinterpret_cast<IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
                if (!strcmp(reinterpret_cast<const char*>(ibn->Name), name))
                    return reinterpret_cast<void**>(&slots->u1.Function);
            }
        }
    }
    return nullptr;
}

bool WritePointer(void** slot, void* value, void** original)
{
    DWORD prot = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &prot)) return false;
    if (original && !*original) *original = *slot;
    *slot = value;
    VirtualProtect(slot, sizeof(void*), prot, &prot);
    return true;
}

bool Redirect(HMODULE module, const char* tag, const char* dll, const char* name, WORD ordinal,
              void* fn, void** original)
{
    void** slot = FindImportSlot(module, dll, name, ordinal);
    if (!slot)
    {
        ++g.patchFailed;
        Log('W', "%s import %s!%s%s not found; left alone", tag, dll, name ? name : "#",
            name ? "" : std::to_string(ordinal).c_str());
        return false;
    }
    if (!WritePointer(slot, fn, original))
    {
        ++g.patchFailed;
        Log('E', "%s import %s!%s write failed (%lu)", tag, dll, name ? name : "#", GetLastError());
        return false;
    }
    ++g.patched;
    return true;
}

bool IsOurTopLevel(HWND h)
{
    if (!h) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId() && !(GetWindowLongW(h, GWL_STYLE) & WS_CHILD);
}

// ---------------------------------------------------------------------------
// Single instance + Steam relaunch.
// ---------------------------------------------------------------------------
// Every named kernel object the game creates is renamed per instance. The
// single-instance guard is a named semaphore ('Alien: Isolation'), but the
// engine's worker pools also use named semaphores/events/mutexes
// ('CAStreamer:WorkToDo-0', ...). Two instances sharing those steal each
// other's wake-ups and stall level streaming.
std::atomic<unsigned> g_renamed{0};

void Renamed(char* out, size_t cap, const char* name)
{
    _snprintf_s(out, cap, _TRUNCATE, "%s.aimp-twin-%s", name, g.instance);
    if (++g_renamed <= 6) Log('I', "named object '%s' -> '%s'", name, out);
}
void RenamedW(wchar_t* out, size_t cap, const wchar_t* name)
{
    wchar_t suffix[48];
    _snwprintf_s(suffix, _countof(suffix), _TRUNCATE, L".aimp-twin-%S", g.instance);
    _snwprintf_s(out, cap, _TRUNCATE, L"%s%s", name, suffix);
    if (++g_renamed <= 6) Log('I', "named object '%S' -> '%S'", name, out);
}

using CreateSemaphoreA_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCSTR);
using CreateSemaphoreW_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, LONG, LONG, LPCWSTR);
using CreateEventA_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCSTR);
using CreateEventW_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, BOOL, LPCWSTR);
using CreateMutexA_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR);
using CreateMutexW_t = HANDLE(WINAPI*)(LPSECURITY_ATTRIBUTES, BOOL, LPCWSTR);
CreateSemaphoreA_t o_CreateSemaphoreA = nullptr;
CreateSemaphoreW_t o_CreateSemaphoreW = nullptr;
CreateEventA_t     o_CreateEventA = nullptr;
CreateEventW_t     o_CreateEventW = nullptr;
CreateMutexA_t     o_CreateMutexA = nullptr;
CreateMutexW_t     o_CreateMutexW = nullptr;

HANDLE WINAPI Hk_CreateSemaphoreA(LPSECURITY_ATTRIBUTES a, LONG initial, LONG maximum, LPCSTR name)
{
    if (!name || !*name) return o_CreateSemaphoreA(a, initial, maximum, name);
    char renamed[MAX_PATH]; Renamed(renamed, sizeof(renamed), name);
    return o_CreateSemaphoreA(a, initial, maximum, renamed);
}
HANDLE WINAPI Hk_CreateSemaphoreW(LPSECURITY_ATTRIBUTES a, LONG initial, LONG maximum, LPCWSTR name)
{
    if (!name || !*name) return o_CreateSemaphoreW(a, initial, maximum, name);
    wchar_t renamed[MAX_PATH]; RenamedW(renamed, _countof(renamed), name);
    return o_CreateSemaphoreW(a, initial, maximum, renamed);
}
HANDLE WINAPI Hk_CreateEventA(LPSECURITY_ATTRIBUTES a, BOOL manual, BOOL initial, LPCSTR name)
{
    if (!name || !*name) return o_CreateEventA(a, manual, initial, name);
    char renamed[MAX_PATH]; Renamed(renamed, sizeof(renamed), name);
    return o_CreateEventA(a, manual, initial, renamed);
}
HANDLE WINAPI Hk_CreateEventW(LPSECURITY_ATTRIBUTES a, BOOL manual, BOOL initial, LPCWSTR name)
{
    if (!name || !*name) return o_CreateEventW(a, manual, initial, name);
    wchar_t renamed[MAX_PATH]; RenamedW(renamed, _countof(renamed), name);
    return o_CreateEventW(a, manual, initial, renamed);
}
HANDLE WINAPI Hk_CreateMutexA(LPSECURITY_ATTRIBUTES a, BOOL owner, LPCSTR name)
{
    if (!name || !*name) return o_CreateMutexA(a, owner, name);
    char renamed[MAX_PATH]; Renamed(renamed, sizeof(renamed), name);
    return o_CreateMutexA(a, owner, renamed);
}
HANDLE WINAPI Hk_CreateMutexW(LPSECURITY_ATTRIBUTES a, BOOL owner, LPCWSTR name)
{
    if (!name || !*name) return o_CreateMutexW(a, owner, name);
    wchar_t renamed[MAX_PATH]; RenamedW(renamed, _countof(renamed), name);
    return o_CreateMutexW(a, owner, renamed);
}

void PatchSteamStorage();
using SteamInit_t = bool(__cdecl*)();
SteamInit_t o_SteamInit = nullptr;
bool __cdecl Hk_SteamInit()
{
    // A second start, and every start while Steam itself is away, could end here without a word: say how it goes.
    const DWORD t0 = GetTickCount();
    Log('I', "SteamAPI_Init begins on thread %lu", GetCurrentThreadId());
    const bool ok = o_SteamInit();
    Log(ok ? 'I' : 'E', "SteamAPI_Init -> %s after %lu ms", ok ? "true" : "FALSE (the game now shows its message box and ends)", GetTickCount() - t0);
    // Block Steam Cloud writes before the game's first frame can save anything.
    if (ok && g.blockSaves) PatchSteamStorage();
    return ok;
}

// A hidden instance has nobody to press the button: what the box says goes into the log, and the game goes on as if it had been pressed.
using MessageBoxA_t = int(WINAPI*)(HWND, LPCSTR, LPCSTR, UINT);
MessageBoxA_t o_MessageBoxA = nullptr;
int WINAPI Hk_MessageBoxA(HWND, LPCSTR text, LPCSTR caption, UINT type)
{
    Log('E', "message box not shown: \"%s\" / \"%s\" (type %X)", caption ? caption : "", text ? text : "", type);
    const UINT buttons = type & MB_TYPEMASK;
    return buttons == MB_YESNO || buttons == MB_YESNOCANCEL ? IDNO : buttons == MB_OK ? IDOK : IDCANCEL;
}

using RestartApp_t = bool(__cdecl*)(uint32_t);
RestartApp_t o_RestartApp = nullptr;
bool __cdecl Hk_RestartApp(uint32_t appId)
{
    Log('I', "SteamAPI_RestartAppIfNecessary(%u) -> false (twin instances launch directly)", appId);
    return false;
}

// Steam overlay callbacks. The game registers GameOverlayActivated_t (331) with
// handler A542B0, which posts event 1 (overlay shown) / 2 (hidden) to its event
// queue 1758298; event 1 opens the native pause menu. A hidden twin never shows
// an overlay, yet both instances share the user's Steam client and AppID, so an
// overlay elsewhere (another game, a Steam notification flow) can pause
// both at once: every character update stops while rendering continues (pause menu on both, admission timeouts,
// arrival teleports never dispatched). The twin counts and drops the callback.
constexpr int kGameOverlayActivated = 331;
constexpr uintptr_t kOverlayHandlerRva = 0x6542B0, kCallbackFunc = 0x10;
std::atomic<unsigned> g_overlayCallbacks{0};
std::atomic<int> g_overlayLastActive{-1};
void __fastcall TwinOverlayActivated(void*, void*, const uint8_t* param)
{
    const unsigned n = ++g_overlayCallbacks;
    const int active = param ? param[0] : -1;
    g_overlayLastActive = active;
    if (n <= 20 || n % 100 == 0)
        Log('W', "Steam GameOverlayActivated(active=%d) #%u ignored: a hidden instance never shows the overlay (the game would pause)", active, n);
}
using RegisterCallback_t = void(__cdecl*)(void*, int);
RegisterCallback_t o_RegisterCallback = nullptr;
void __cdecl Hk_RegisterCallback(void* callback, int id)
{
    if (callback && id == kGameOverlayActivated)
    {
        auto* func = reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(callback) + kCallbackFunc);
        if (*func == g_exe + kOverlayHandlerRva)
        {
            *func = reinterpret_cast<uintptr_t>(&TwinOverlayActivated);
            Log('I', "Steam overlay callback %d rerouted: a hidden instance ignores overlay pauses", id);
        }
        else Log('W', "Steam overlay callback %d: unexpected handler %08X, left in place", id, static_cast<unsigned>(*func));
    }
    o_RegisterCallback(callback, id);
}

// ---------------------------------------------------------------------------
// Headless window: hidden, never activated, always "focused" to the game.
// ---------------------------------------------------------------------------
using RegisterClassExA_t = ATOM(WINAPI*)(const WNDCLASSEXA*);
using CreateWindowExA_t = HWND(WINAPI*)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using CreateWindowExW_t = HWND(WINAPI*)(DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
using ShowWindow_t = BOOL(WINAPI*)(HWND, int);
using SetWindowPos_t = BOOL(WINAPI*)(HWND, HWND, int, int, int, int, UINT);
using SetFocus_t = HWND(WINAPI*)(HWND);
using GetWindowFn_t = HWND(WINAPI*)();
using ClipCursor_t = BOOL(WINAPI*)(const RECT*);
using SetCursorPos_t = BOOL(WINAPI*)(int, int);
using GetCursorPos_t = BOOL(WINAPI*)(LPPOINT);
using GetAsyncKeyState_t = SHORT(WINAPI*)(int);
using RegisterRawInput_t = BOOL(WINAPI*)(PCRAWINPUTDEVICE, UINT, UINT);

RegisterClassExA_t o_RegisterClassExA = nullptr;
CreateWindowExA_t  o_CreateWindowExA = nullptr;
CreateWindowExW_t  o_CreateWindowExW = nullptr;
ShowWindow_t       o_ShowWindow = nullptr;
SetWindowPos_t     o_SetWindowPos = nullptr;
SetFocus_t         o_SetFocus = nullptr;
GetWindowFn_t      o_GetForegroundWindow = nullptr, o_GetActiveWindow = nullptr;
GetWindowFn_t      o_ModGetForegroundWindow = nullptr;
ClipCursor_t       o_ClipCursor = nullptr;
SetCursorPos_t     o_SetCursorPos = nullptr;
GetCursorPos_t     o_GetCursorPos = nullptr;
GetAsyncKeyState_t o_GetAsyncKeyState = nullptr, o_ModGetAsyncKeyState = nullptr;
RegisterRawInput_t o_RegisterRawInput = nullptr;
POINT g_cursor{0, 0};

LRESULT CALLBACK TwinWndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg)
    {
    case WM_KILLFOCUS:
        ++g_swallowed;
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE) { ++g_swallowed; return 0; }
        break;
    case WM_ACTIVATEAPP:
        if (!wp) { ++g_swallowed; return 0; }
        break;
    case WM_INPUT:
    case WM_KEYDOWN: case WM_KEYUP: case WM_SYSKEYDOWN: case WM_SYSKEYUP: case WM_CHAR: case WM_SYSCHAR:
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_RBUTTONDOWN: case WM_RBUTTONUP:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MOUSEWHEEL: case WM_XBUTTONDOWN: case WM_XBUTTONUP:
        ++g_swallowed;
        return DefWindowProcA(h, msg, wp, lp);
    default:
        break;
    }
    return CallWindowProcA(g_gameProc, h, msg, wp, lp);
}

ATOM WINAPI Hk_RegisterClassExA(const WNDCLASSEXA* wc)
{
    if (wc && wc->lpfnWndProc && !g_gameProc)
    {
        WNDCLASSEXA copy = *wc;
        g_gameProc = wc->lpfnWndProc;
        copy.lpfnWndProc = &TwinWndProc;
        Log('I', "main window class '%s': WndProc %p wrapped (focus kept, input dropped)",
            wc->lpszClassName && !IS_INTRESOURCE(wc->lpszClassName) ? wc->lpszClassName : "#",
            reinterpret_cast<void*>(wc->lpfnWndProc));
        return o_RegisterClassExA(&copy);
    }
    return o_RegisterClassExA(wc);
}

void HideStyles(DWORD& ex, DWORD& style, HWND parent)
{
    if (parent && (style & WS_CHILD)) return;
    style &= ~WS_VISIBLE;
    ex |= WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    ex &= ~(WS_EX_APPWINDOW | WS_EX_TOPMOST);
}

HWND WINAPI Hk_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int w, int hgt,
                               HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    HideStyles(ex, style, parent);
    HWND h = o_CreateWindowExA(ex, cls, title, style, x, y, w, hgt, parent, menu, inst, param);
    if (h && !parent && !g_gameWindow.load())
    {
        g_gameWindow = h;
        g_windowCreatedAt = GetTickCount64();
        Log('I', "game window %p created hidden (%dx%d requested)", reinterpret_cast<void*>(h), w, hgt);
    }
    return h;
}

HWND WINAPI Hk_CreateWindowExW(DWORD ex, LPCWSTR cls, LPCWSTR title, DWORD style, int x, int y, int w, int hgt,
                               HWND parent, HMENU menu, HINSTANCE inst, LPVOID param)
{
    HideStyles(ex, style, parent);
    return o_CreateWindowExW(ex, cls, title, style, x, y, w, hgt, parent, menu, inst, param);
}

BOOL WINAPI Hk_ShowWindow(HWND h, int cmd)
{
    if (IsOurTopLevel(h))
    {
        if (cmd != SW_HIDE) ++g_showsHidden;
        return o_ShowWindow(h, SW_HIDE);
    }
    return o_ShowWindow(h, cmd);
}

BOOL WINAPI Hk_SetWindowPos(HWND h, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    if (IsOurTopLevel(h))
    {
        flags &= ~SWP_SHOWWINDOW;
        flags |= SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER;
    }
    return o_SetWindowPos(h, after, x, y, cx, cy, flags);
}

HWND WINAPI Hk_SetFocus(HWND) { return g_gameWindow.load(); }
HWND WINAPI Hk_GetForegroundWindow() { HWND w = g_gameWindow.load(); return w ? w : o_GetForegroundWindow(); }
HWND WINAPI Hk_GetActiveWindow() { HWND w = g_gameWindow.load(); return w ? w : o_GetActiveWindow(); }
// The mod's own focus checks (GetWindowThreadProcessId(GetForegroundWindow()))
// gate transmitted input and hotkeys. A hidden instance is always "focused".
HWND WINAPI Hk_ModGetForegroundWindow() { HWND w = g_gameWindow.load(); return w ? w : o_ModGetForegroundWindow(); }
BOOL WINAPI Hk_ClipCursor(const RECT*) { return TRUE; }
BOOL WINAPI Hk_SetCursorPos(int x, int y) { g_cursor.x = x; g_cursor.y = y; return TRUE; }
BOOL WINAPI Hk_GetCursorPos(LPPOINT p) { if (!p) return FALSE; *p = g_cursor; return TRUE; }
SHORT WINAPI Hk_GetAsyncKeyState(int) { return 0; }
BOOL WINAPI Hk_RegisterRawInput(PCRAWINPUTDEVICE, UINT count, UINT)
{
    Log('I', "RegisterRawInputDevices(%u devices) refused: physical keyboard/mouse never reach this instance", count);
    return TRUE;
}

// ---------------------------------------------------------------------------
// Gamepad: physical pads are disconnected; user 0 is a virtual pad that the
// mailbox can script (twin-input:<id>).
// ---------------------------------------------------------------------------
using XInputGetState_t = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using XInputSetState_t = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);
using XInputGetCaps_t  = DWORD(WINAPI*)(DWORD, DWORD, XINPUT_CAPABILITIES*);

struct PadStep { DWORD ms; float lx, ly, rx, ry, lt, rt; WORD buttons; };
SRWLOCK              g_padLock = SRWLOCK_INIT;
std::vector<PadStep> g_script;
std::string          g_scriptId;
ULONGLONG            g_scriptStart = 0;
bool                 g_scriptActive = false;
DWORD                g_packet = 1;
XINPUT_GAMEPAD       g_lastPad{};
unsigned             g_scriptRuns = 0;

SHORT Axis(float v) { v = v < -1.f ? -1.f : v > 1.f ? 1.f : v; return static_cast<SHORT>(std::lround(v * 32767.f)); }
BYTE  Trigger(float v) { v = v < 0.f ? 0.f : v > 1.f ? 1.f : v; return static_cast<BYTE>(std::lround(v * 255.f)); }

XINPUT_GAMEPAD CurrentPad(unsigned* stepOut = nullptr, ULONGLONG* elapsedOut = nullptr)
{
    XINPUT_GAMEPAD pad{};
    AcquireSRWLockExclusive(&g_padLock);
    if (g_scriptActive)
    {
        const ULONGLONG elapsed = GetTickCount64() - g_scriptStart;
        ULONGLONG at = 0;
        size_t i = 0;
        for (; i < g_script.size(); ++i)
        {
            if (elapsed < at + g_script[i].ms) break;
            at += g_script[i].ms;
        }
        if (i >= g_script.size()) { g_scriptActive = false; Log('I', "input script %s finished", g_scriptId.c_str()); }
        else
        {
            const PadStep& s = g_script[i];
            pad.sThumbLX = Axis(s.lx); pad.sThumbLY = Axis(s.ly);
            pad.sThumbRX = Axis(s.rx); pad.sThumbRY = Axis(s.ry);
            pad.bLeftTrigger = Trigger(s.lt); pad.bRightTrigger = Trigger(s.rt);
            pad.wButtons = s.buttons;
        }
        if (stepOut) *stepOut = static_cast<unsigned>(i);
        if (elapsedOut) *elapsedOut = elapsed;
    }
    else if (g_botMode.load()) pad = g_botPad;
    if (memcmp(&pad, &g_lastPad, sizeof(pad))) { g_lastPad = pad; ++g_packet; }
    ReleaseSRWLockExclusive(&g_padLock);
    return pad;
}

// ---------------------------------------------------------------------------
// Virtual mouse (twin-mouse:<dx>,<dy>,<ms>): raw counts handed to the game's own mouse device, where its WM_INPUT handler
// hands them over (612A49 -> 60E5B0(RAWINPUT*)): the physical mouse is cut off before that (RegisterRawInputDevices). The
// input manager is [1359B44]; the mouse +4A70: +10 enabled, +11 the active device, +A4 reasons a cursor is wanted (any
// zeroes the movement, 610B24), +48/+4C the smoothed movement the camera reads (31CF0). On the pad poll, once per input pass.
// Movement alone never takes over from a pad (57CBC0): a key does, so each command taps F15, bound to nothing, through the
// window procedure's own key handlers (610EB0 down, 610F00 up, keyboard = manager +4A74).
// ---------------------------------------------------------------------------
// The counts go out in equal steps, one per pass, so a slow game gets all of them too (the camera clamps each pass's movement).
struct VirtualMouse { float stepX = 0, stepY = 0, dueX = 0, dueY = 0; int left = 0; unsigned sent = 0; int tap = 0; } g_mouse;
uintptr_t MouseDevice()
{
    const auto image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    __try
    {
        const auto manager = *reinterpret_cast<const uintptr_t*>(image + 0x1359B44);
        const auto mouse = manager ? *reinterpret_cast<const uintptr_t*>(manager + 0x4A70) : 0;
        return mouse && *reinterpret_cast<const uintptr_t*>(mouse) == image + 0xFE75E0 ? mouse : 0;
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
void MouseTapKey(bool down)
{
    const auto image = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto keyboard = *reinterpret_cast<const uintptr_t*>(*reinterpret_cast<const uintptr_t*>(image + 0x1359B44) + 0x4A74);
    if (!keyboard || *reinterpret_cast<const uintptr_t*>(keyboard) != image + 0xFE7628) return;
    reinterpret_cast<void(__thiscall*)(void*, uint32_t, uint32_t)>(image + (down ? 0x610EB0 : 0x610F00))(
        reinterpret_cast<void*>(keyboard), VK_F15, 1u | (MapVirtualKeyW(VK_F15, MAPVK_VK_TO_VSC) << 16) | (down ? 0u : 0xC0000000u));
}
void MousePoll()
{
    if (g_mouse.tap && MouseDevice()) { MouseTapKey(g_mouse.tap == 2); --g_mouse.tap; }
    AcquireSRWLockExclusive(&g_padLock);
    LONG dx = 0, dy = 0;
    if (g_mouse.left > 0 && !g_mouse.tap)
    {
        --g_mouse.left;
        g_mouse.dueX += g_mouse.stepX; g_mouse.dueY += g_mouse.stepY;
        dx = LONG(g_mouse.dueX); dy = LONG(g_mouse.dueY);
        g_mouse.dueX -= float(dx); g_mouse.dueY -= float(dy);
    }
    ReleaseSRWLockExclusive(&g_padLock);
    if (!dx && !dy) return;
    const uintptr_t mouse = MouseDevice();
    if (!mouse) return;
    RAWINPUT raw{};
    raw.header.dwType = RIM_TYPEMOUSE; raw.header.dwSize = sizeof(raw);
    raw.data.mouse.lLastX = dx; raw.data.mouse.lLastY = dy;
    reinterpret_cast<void(__thiscall*)(void*, const RAWINPUT*)>(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)) + 0x60E5B0)(
        reinterpret_cast<void*>(mouse), &raw);
    ++g_mouse.sent;
}
const char* MouseCommand(const std::string& argument)
{
    if (!g.headless) return "input_requires_headless";
    float dx = 0, dy = 0; int ms = 0; char end = 0;
    if (sscanf_s(argument.c_str(), "%f,%f,%d%c", &dx, &dy, &ms, &end, 1) != 3 || ms < 10 || ms > 60000) return "mouse_bad_argument";
    if (!MouseDevice()) return "mouse_not_ready";
    AcquireSRWLockExclusive(&g_padLock);
    g_mouse.left = ms / 33 > 0 ? ms / 33 : 1;
    g_mouse.stepX = dx / float(g_mouse.left); g_mouse.stepY = dy / float(g_mouse.left); g_mouse.dueX = g_mouse.dueY = 0;
    g_mouse.tap = 2;
    ReleaseSRWLockExclusive(&g_padLock);
    return "mouse_moving";
}
std::string MouseJson()
{
    const uintptr_t m = MouseDevice(); char out[256];
    if (!m) return "{\"ready\":false}";
    _snprintf_s(out, sizeof(out), _TRUNCATE, "{\"ready\":true,\"enabled\":%u,\"active\":%u,\"cursorReasons\":%u,\"captureReasons\":%u,\"captured\":%u,\"allowed\":%u,\"sent\":%u,\"left\":%d}",
        *reinterpret_cast<const uint8_t*>(m + 0x10), *reinterpret_cast<const uint8_t*>(m + 0x11), *reinterpret_cast<const uint32_t*>(m + 0xA4),
        *reinterpret_cast<const uint32_t*>(m + 0xA8), *reinterpret_cast<const uint8_t*>(m + 0xAD), *reinterpret_cast<const uint8_t*>(m + 0xAE), g_mouse.sent, g_mouse.left);
    return out;
}


DWORD WINAPI Hk_XInputGetState(DWORD user, XINPUT_STATE* state)
{
    if (user != 0 || !state) return ERROR_DEVICE_NOT_CONNECTED;
    ++g_padPolls;
    MousePoll();
    const XINPUT_GAMEPAD pad = CurrentPad();
    state->Gamepad = pad;
    state->dwPacketNumber = g_packet;
    return ERROR_SUCCESS;
}

DWORD WINAPI Hk_XInputSetState(DWORD user, XINPUT_VIBRATION*) { return user == 0 ? ERROR_SUCCESS : ERROR_DEVICE_NOT_CONNECTED; }

DWORD WINAPI Hk_XInputGetCapabilities(DWORD user, DWORD, XINPUT_CAPABILITIES* caps)
{
    if (user != 0 || !caps) return ERROR_DEVICE_NOT_CONNECTED;
    memset(caps, 0, sizeof(*caps));
    caps->Type = XINPUT_DEVTYPE_GAMEPAD;
    caps->SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
    caps->Gamepad.wButtons = 0xF3FF;
    caps->Gamepad.bLeftTrigger = caps->Gamepad.bRightTrigger = 0xFF;
    caps->Gamepad.sThumbLX = caps->Gamepad.sThumbLY = caps->Gamepad.sThumbRX = caps->Gamepad.sThumbRY = static_cast<SHORT>(0xFFC0);
    caps->Vibration.wLeftMotorSpeed = caps->Vibration.wRightMotorSpeed = 0xFF;
    return ERROR_SUCCESS;
}

// ---------------------------------------------------------------------------
// Follow bot: steer this instance's virtual pad toward the other player (the
// native remote player this instance has constructed) so a single person can
// play one visible instance while the hidden one keeps them company.
// ---------------------------------------------------------------------------
struct BotStats { unsigned ticks = 0, moving = 0, stuck = 0, noTarget = 0; float distance = 0, error = 0; } g_bot;
float            g_progressAnchor[2] = {};
ULONGLONG        g_progressAt = 0, g_sidestepUntil = 0;
int              g_sidestepSign = 1;

float Wrap(float a)
{
    while (a > 3.14159265f) a -= 6.2831853f;
    while (a < -3.14159265f) a += 6.2831853f;
    return a;
}
float Clamp1(float v) { return v < -1.f ? -1.f : v > 1.f ? 1.f : v; }

// ---------------------------------------------------------------------------
// Aim assist (twin-aim:<id>, twin-aim-fire:<id>): closed-loop right stick until
// the camera points at a character's chest, LT (aim) held; with fire, one RT
// pulse once aligned. The real input path turns the camera, exactly as a
// player's pad would; nothing writes the view. Present thread only, like BotTick.
// ---------------------------------------------------------------------------
struct AimAxis { float k = 0.22f, lastAbs = 0; unsigned stall = 0; int lastSign = 0; };
struct AimState
{
    uint32_t target = 0;
    bool point = false;            // twin-face:x,y,z: a world point instead of a character, no LT
    bool gun = false;              // twin-face:x,y,z:gun: with LT (scenario aim_follow_*)
    float at[3] = {};
    bool fire = false, fired = false;
    unsigned holdMs = 0;           // twin-aim-fire:<id>:<ms>: hold the trigger that long (flamethrower, charging weapons)
    float within = 0;              // twin-aim-fire:<id>:<ms>:<m>: only once the target is that near on this screen
    float closing = 0, speed = 0, lastDistance = -1;   // twin-aim-fire:<id>:<ms>:<m>:<m/s>: and only while it comes nearer that fast
    ULONGLONG lastAt = 0;
    unsigned ticks = 0, aligned = 0, shots = 0, pulse = 0, pitchFlips = 0, pitchWatch = 0;
    float yawErr = 0, pitchErr = 0, distance = 0, pitchWatchStart = 0;
    int pitchSign = 1;
    AimAxis yaw, pitch;
    ULONGLONG startedAt = 0, firedAt = 0;
    const char* reason = "off";
};
AimState g_aim;
constexpr float kAimHeight = 1.25f;   // a standing character's chest above its root

bool AimRead(uintptr_t at, void* out, size_t n)
{
    if (!at) return false;
    __try { memcpy(out, reinterpret_cast<const void*>(at), n); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The live character with this id (character registry 1307A48, 18 slots).
uintptr_t AimBody(uint32_t id, float root[3])
{
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    for (unsigned i = 0; i < 18; ++i)
    {
        uint32_t body = 0, vt = 0, bodyId = 0;
        if (!AimRead(base + 0x1307A48 + i * 0xB0, &body, 4) || !body || !AimRead(body, &vt, 4) || vt != base + 0xEF5D80 ||
            !AimRead(body + 0x50, &bodyId, 4) || bodyId != id || !AimRead(body + 0x70, root, 12)) continue;
        if (std::isfinite(root[0]) && std::isfinite(root[1]) && std::isfinite(root[2])) return body;
    }
    return 0;
}
// Proportional stick with a minimum magnitude that grows while the error does
// not shrink (the game's stick dead zone) and shrinks on overshoot.
SHORT AimSteer(float err, float tolerance, AimAxis& a)
{
    const float e = std::fabs(err);
    const int sign = err > 0 ? 1 : -1;
    if (e <= tolerance) { a.stall = 0; a.lastAbs = e; return 0; }
    if (a.lastSign && sign != a.lastSign) a.k = (std::max)(0.12f, a.k - 0.05f);
    else if (a.lastAbs > 0 && e > a.lastAbs * 0.97f && ++a.stall >= 8) { a.k = (std::min)(0.6f, a.k + 0.04f); a.stall = 0; }
    else if (e <= a.lastAbs * 0.97f) a.stall = 0;
    a.lastSign = sign; a.lastAbs = e;
    const float magnitude = (std::min)(1.0f, a.k + 1.3f * e);
    return Axis(sign * magnitude);
}
void AimTick(XINPUT_GAMEPAD& pad)
{
    AimState& a = g_aim;
    ++a.ticks;
    GameState& state = GameState::Get();
    float root[3] = {};
    if (a.point) memcpy(root, a.at, sizeof(root));
    if (!state.CameraValid() || (!a.point && !AimBody(a.target, root))) { a.reason = "no_target"; a.aligned = 0; return; }
    const PlayerPose me = state.LocalPose();
    // A character: its chest; a point (twin-face): exactly that point.
    const float dx = root[0] - me.position.x, dy = root[1] + (a.point ? 0.f : kAimHeight) - me.position.y, dz = root[2] - me.position.z;
    const float horizontal = std::sqrt(dx * dx + dz * dz);
    a.distance = std::sqrt(horizontal * horizontal + dy * dy);
    // GameState yaw: forward = (sin yaw, cos yaw); pitch = asin(forward.y).
    a.yawErr = Wrap(std::atan2(dx, dz) - me.yaw);
    a.pitchErr = std::atan2(dy, horizontal) - me.pitch;
    // Within a ~0.35 m wide, ~0.5 m tall box around the chest.
    // twin-aim-fire with a range is for things thrown at something that moves: as well as one can; and while the target is out of range or, the Alien, in its
    // vents, the item stays raised and the view where it is.
    const float rough = a.within > 0 ? 4.f : 1.f;
    uint8_t hidden = 0;
    if (a.within > 0) { float at[3]; const auto body = AimBody(a.target, at); if (!body || !AimRead(body + 0x2D9, &hidden, 1)) hidden = 1; }
    const bool waits = a.within > 0 && (hidden || a.distance > a.within);
    const float tolYaw = rough * (std::max)(0.010f, (std::min)(0.04f, std::atan2(0.18f, horizontal)));
    const float tolPitch = rough * (std::max)(0.015f, (std::min)(0.06f, std::atan2(0.25f, horizontal)));
    // Learn the vertical stick direction once: a growing error while steering means inverted look.
    if (std::fabs(a.pitchErr) > tolPitch)
    {
        if (!a.pitchWatch) a.pitchWatchStart = std::fabs(a.pitchErr);
        if (++a.pitchWatch >= 20)
        {
            if (std::fabs(a.pitchErr) > a.pitchWatchStart * 1.3f && a.pitchFlips < 2) { a.pitchSign = -a.pitchSign; ++a.pitchFlips; a.pitch = AimAxis{}; }
            a.pitchWatch = 0;
        }
    }
    else a.pitchWatch = 0;
    if (!a.point || a.gun) pad.bLeftTrigger = 255;   // facing a terminal must not raise the weapon
    if (waits) { a.aligned = 0; a.lastDistance = -1; a.reason = "waits"; return; }
    pad.sThumbRX = AimSteer(a.yawErr, tolYaw, a.yaw);
    pad.sThumbRY = AimSteer(a.pitchErr * float(a.pitchSign), tolPitch, a.pitch);
    const bool inside = std::fabs(a.yawErr) <= tolYaw && std::fabs(a.pitchErr) <= tolPitch;
    a.aligned = inside ? a.aligned + 1 : 0;
    const ULONGLONG now = GetTickCount64();
    a.reason = inside ? "aligned" : "steering";
    // Aim (LT) at least 0.7 s before the shot so the weapon is raised.
    if (now - a.lastAt >= 200)
    {
        a.speed = a.lastDistance >= 0 && now - a.lastAt < 600 ? (a.lastDistance - a.distance) * 1000.f / float(now - a.lastAt) : 0;
        a.lastDistance = a.distance; a.lastAt = now;
    }
    if (a.fire && !a.fired && a.aligned >= (a.within > 0 ? 1u : 4u) && now - a.startedAt >= 700 && (a.within <= 0 || (a.distance <= a.within && !hidden && a.speed >= a.closing))) { a.pulse = 6; a.fired = true; a.firedAt = now; ++a.shots; }
    if (a.pulse) { pad.bRightTrigger = 255; --a.pulse; a.reason = "firing"; }
    else if (a.fired && now - a.firedAt < a.holdMs) { pad.bRightTrigger = 255; a.reason = "firing"; }
}

void BotTick()
{
    if (!g_botMode.load()) return;
    XINPUT_GAMEPAD pad{};
    if (g_botMode.load() == 2)
    {
        AimTick(pad);
        AcquireSRWLockExclusive(&g_padLock);
        g_botPad = pad;
        ReleaseSRWLockExclusive(&g_padLock);
        return;
    }
    const FullPlayerRemoteSnapshot remote = FullPlayerRemoteGetSnapshot();
    GameState& state = GameState::Get();
    ++g_bot.ticks;
    // Follow: the other player; approach: one character by id (its live root).
    const bool approach = g_botMode.load() == 3;
    float goal[3] = {};
    bool haveGoal = false;
    if (approach) haveGoal = AimBody(g_approachTarget.load(), goal) != 0;
    else if (remote.active && remote.rootValid) { goal[0] = remote.root[0]; goal[1] = remote.root[1]; goal[2] = remote.root[2]; haveGoal = true; }
    const float stopAt = approach ? kApproachStopM : g_botFollowM;
    if (!state.CameraValid() || !haveGoal)
    {
        ++g_bot.noTarget;
    }
    else
    {
        const PlayerPose me = state.LocalPose();
        const float dx = goal[0] - me.position.x, dz = goal[2] - me.position.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        // GameState yaw: forward = (sin yaw, cos yaw), right = (cos yaw, -sin yaw).
        const float err = Wrap(std::atan2(dx, dz) - me.yaw);
        g_bot.distance = dist;
        g_bot.error = err;
        if (std::fabs(err) > 0.06f) pad.sThumbRX = Axis(Clamp1(err * 1.1f));
        const ULONGLONG now = GetTickCount64();
        if (dist > stopAt && dist > 0.01f)
        {
            ++g_bot.moving;
            const float speed = dist > 6.f ? 1.f : 0.55f + 0.45f * (dist - stopAt) / (6.f - stopAt);
            const float nx = dx / dist, nz = dz / dist;
            const float fx = std::sin(me.yaw), fz = std::cos(me.yaw);
            const float rx = std::cos(me.yaw), rz = -std::sin(me.yaw);
            float ly = (nx * fx + nz * fz) * speed, lx = (nx * rx + nz * rz) * speed;
            // Stuck: under 0.3 m of progress in 2 s -> one second of sidestep.
            const float px = me.position.x - g_progressAnchor[0], pz = me.position.z - g_progressAnchor[1];
            if (now - g_progressAt > 2000)
            {
                if (px * px + pz * pz < 0.09f && now >= g_sidestepUntil)
                {
                    g_sidestepUntil = now + 1000;
                    g_sidestepSign = -g_sidestepSign;
                    ++g_bot.stuck;
                }
                g_progressAnchor[0] = me.position.x; g_progressAnchor[1] = me.position.z;
                g_progressAt = now;
            }
            if (now < g_sidestepUntil) { lx = 0.9f * g_sidestepSign; ly *= 0.3f; }
            pad.sThumbLX = Axis(Clamp1(lx));
            pad.sThumbLY = Axis(Clamp1(ly));
        }
        else
        {
            g_progressAnchor[0] = me.position.x; g_progressAnchor[1] = me.position.z;
            g_progressAt = now;
        }
    }
    AcquireSRWLockExclusive(&g_padLock);
    g_botPad = pad;
    ReleaseSRWLockExclusive(&g_padLock);
}

// Script file: one step per line, "ms lx ly rx ry lt rt buttons" (axes -1..1,
// triggers 0..1, buttons = XINPUT_GAMEPAD_* mask in hex). '#' starts a comment.
const char* LoadScript(const std::string& id)
{
    for (char c : id)
        if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return "input_bad_id";
    const std::string path = std::string(g.moduleDir) + "\\aimp-agent\\twin-input-" + id + ".txt";
    FILE* f = fopen(path.c_str(), "r");
    if (!f) return "input_script_missing";
    std::vector<PadStep> steps;
    char line[256];
    while (fgets(line, sizeof(line), f))
    {
        if (char* hash = strchr(line, '#')) *hash = 0;
        PadStep s{};
        unsigned buttons = 0;
        const int n = sscanf_s(line, "%lu %f %f %f %f %f %f %x", &s.ms, &s.lx, &s.ly, &s.rx, &s.ry, &s.lt, &s.rt, &buttons);
        if (n <= 0) continue;
        if (n < 8 || s.ms == 0 || s.ms > 600000) { fclose(f); return "input_script_malformed"; }
        s.buttons = static_cast<WORD>(buttons);
        steps.push_back(s);
        if (steps.size() > 4096) { fclose(f); return "input_script_too_long"; }
    }
    fclose(f);
    if (steps.empty()) return "input_script_empty";
    AcquireSRWLockExclusive(&g_padLock);
    g_script = std::move(steps);
    g_scriptId = id;
    g_scriptStart = GetTickCount64();
    g_scriptActive = true;
    ++g_scriptRuns;
    const size_t count = g_script.size();
    ReleaseSRWLockExclusive(&g_padLock);
    Log('I', "input script %s: %zu step(s) playing", id.c_str(), count);
    return "input_playing";
}

// Steam Cloud writes are blocked by the shared save guard (game/save_guard.*),
// which a multiplayer client also uses in normal play.
void PatchSteamStorage() { save_guard::Install(); stats_guard::Install(); }

// ---------------------------------------------------------------------------
// Audio: mute this process's WASAPI sessions on every render endpoint.
// ---------------------------------------------------------------------------
unsigned MuteOnce()
{
    unsigned muted = 0;
    IMMDeviceEnumerator* devices = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices))) || !devices)
        return 0;
    IMMDeviceCollection* list = nullptr;
    if (SUCCEEDED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &list)) && list)
    {
        UINT count = 0;
        list->GetCount(&count);
        for (UINT i = 0; i < count; ++i)
        {
            IMMDevice* device = nullptr;
            if (FAILED(list->Item(i, &device)) || !device) continue;
            IAudioSessionManager2* manager = nullptr;
            if (SUCCEEDED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr,
                                           reinterpret_cast<void**>(&manager))) && manager)
            {
                IAudioSessionEnumerator* sessions = nullptr;
                if (SUCCEEDED(manager->GetSessionEnumerator(&sessions)) && sessions)
                {
                    int n = 0;
                    sessions->GetCount(&n);
                    for (int s = 0; s < n; ++s)
                    {
                        IAudioSessionControl* control = nullptr;
                        if (FAILED(sessions->GetSession(s, &control)) || !control) continue;
                        IAudioSessionControl2* control2 = nullptr;
                        DWORD pid = 0;
                        if (SUCCEEDED(control->QueryInterface(__uuidof(IAudioSessionControl2),
                                                              reinterpret_cast<void**>(&control2))) && control2)
                        {
                            control2->GetProcessId(&pid);
                            if (pid == GetCurrentProcessId())
                            {
                                ISimpleAudioVolume* volume = nullptr;
                                if (SUCCEEDED(control->QueryInterface(__uuidof(ISimpleAudioVolume),
                                                                      reinterpret_cast<void**>(&volume))) && volume)
                                {
                                    BOOL already = FALSE;
                                    volume->GetMute(&already);
                                    if (!already) volume->SetMute(TRUE, nullptr);
                                    ++muted;
                                    volume->Release();
                                }
                            }
                            control2->Release();
                        }
                        control->Release();
                    }
                    sessions->Release();
                }
                manager->Release();
            }
            device->Release();
        }
        list->Release();
    }
    devices->Release();
    return muted;
}

DWORD WINAPI MuteThread(LPVOID)
{
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    unsigned reported = 0;
    // Sessions appear when the game opens its audio device and can be
    // recreated on device changes, so keep checking for the process lifetime.
    for (unsigned scan = 0;; ++scan)
    {
        const unsigned muted = MuteOnce();
        ++g_muteScans;
        g_mutedSessions = muted;
        if (muted != reported) { Log('I', "audio: %u session(s) of this process muted", muted); reported = muted; }
        Sleep(scan < 90 ? 1000 : 5000);
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

// ---------------------------------------------------------------------------
// Graphics: a hidden instance must never take exclusive fullscreen on the
// user's monitor. Force a windowed swap chain at creation (via the game's own
// D3D11 import, so it is seen even when the mod attaches to Present late) and
// refuse later fullscreen switches.
// ---------------------------------------------------------------------------
using CreateDeviceAndSwapChain_t = HRESULT(WINAPI*)(IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
    const D3D_FEATURE_LEVEL*, UINT, UINT, const DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**, ID3D11Device**,
    D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);
using SetFullscreenState_t = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, BOOL, IDXGIOutput*);
CreateDeviceAndSwapChain_t o_CreateDeviceAndSwapChain = nullptr;
SetFullscreenState_t       o_SetFullscreenState = nullptr;
std::atomic<unsigned>      g_fullscreenRefused{0};

HRESULT STDMETHODCALLTYPE Hk_SetFullscreenState(IDXGISwapChain* swap, BOOL fullscreen, IDXGIOutput* output)
{
    if (fullscreen)
    {
        if (++g_fullscreenRefused <= 3) Log('I', "swap chain fullscreen request refused (hidden instance stays windowed)");
        return S_OK;
    }
    return o_SetFullscreenState(swap, FALSE, output);
}

HRESULT WINAPI Hk_CreateDeviceAndSwapChain(IDXGIAdapter* adapter, D3D_DRIVER_TYPE type, HMODULE software, UINT flags,
    const D3D_FEATURE_LEVEL* levels, UINT levelCount, UINT sdk, const DXGI_SWAP_CHAIN_DESC* desc,
    IDXGISwapChain** swap, ID3D11Device** device, D3D_FEATURE_LEVEL* level, ID3D11DeviceContext** context)
{
    DXGI_SWAP_CHAIN_DESC copy{};
    const DXGI_SWAP_CHAIN_DESC* use = desc;
    if (desc)
    {
        copy = *desc;
        copy.Windowed = TRUE;
        copy.BufferDesc.RefreshRate.Numerator = 0;
        copy.BufferDesc.RefreshRate.Denominator = 0;
        copy.Flags &= ~DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
        use = &copy;
        Log('I', "swap chain forced windowed: %ux%u (game asked windowed=%d)",
            desc->BufferDesc.Width, desc->BufferDesc.Height, desc->Windowed);
    }
    if (desc && desc->OutputWindow && g_gameWindow.load() != desc->OutputWindow)
    {
        g_gameWindow = desc->OutputWindow;
        if (!g_windowCreatedAt) g_windowCreatedAt = GetTickCount64();
    }
    const HRESULT hr = o_CreateDeviceAndSwapChain(adapter, type, software, flags, levels, levelCount, sdk, use,
                                                  swap, device, level, context);
    if (SUCCEEDED(hr) && swap && *swap && !o_SetFullscreenState)
    {
        void** table = *reinterpret_cast<void***>(*swap);
        WritePointer(&table[10], reinterpret_cast<void*>(&Hk_SetFullscreenState),
                     reinterpret_cast<void**>(&o_SetFullscreenState));
    }
    return hr;
}

// Back buffer -> small 24-bit BMP (downscaled to <= 640 px wide).
enum class PixelLayout { Rgba8, Bgra8, Rgb10A2 };

bool WriteSmallBmp(const std::string& path, const uint8_t* src, UINT w, UINT h, UINT pitch, PixelLayout layout)
{
    const bool full = (g_videoFull && g_videoMs > 0) || path.find("shot-full-") != std::string::npos;   // twin-shot:full-<label>: in the size of the window
    const UINT scale = w > 640 && !full ? (w + 639) / 640 : 1;
    const UINT ow = w / scale, oh = h / scale, row = (ow * 3 + 3) & ~3u;
    std::vector<uint8_t> out(static_cast<size_t>(row) * oh);
    for (UINT y = 0; y < oh; ++y)
    {
        const uint8_t* line = src + static_cast<size_t>(y * scale) * pitch;
        uint8_t* dst = out.data() + static_cast<size_t>(oh - 1 - y) * row;   // bottom-up
        for (UINT x = 0; x < ow; ++x)
        {
            const uint8_t* p = line + static_cast<size_t>(x * scale) * 4;
            uint8_t r, g, b;
            if (layout == PixelLayout::Rgb10A2)
            {
                // "Deep Colour (30bpp)": R bits 0-9, G 10-19, B 20-29.
                uint32_t v; memcpy(&v, p, 4);
                r = static_cast<uint8_t>((v >> 2) & 0xFF);
                g = static_cast<uint8_t>((v >> 12) & 0xFF);
                b = static_cast<uint8_t>((v >> 22) & 0xFF);
            }
            else if (layout == PixelLayout::Bgra8) { b = p[0]; g = p[1]; r = p[2]; }
            else { r = p[0]; g = p[1]; b = p[2]; }
            dst[x * 3 + 0] = b;
            dst[x * 3 + 1] = g;
            dst[x * 3 + 2] = r;
        }
    }
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER info{};
    info.biSize = sizeof(info); info.biWidth = static_cast<LONG>(ow); info.biHeight = static_cast<LONG>(oh);
    info.biPlanes = 1; info.biBitCount = 24; info.biSizeImage = static_cast<DWORD>(out.size());
    file.bfType = 0x4D42; file.bfOffBits = sizeof(file) + sizeof(info);
    file.bfSize = file.bfOffBits + info.biSizeImage;
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    fwrite(&file, sizeof(file), 1, f); fwrite(&info, sizeof(info), 1, f); fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    return true;
}

bool CaptureBackBuffer(IDXGISwapChain* swap, const std::string& path)
{
    ID3D11Texture2D* back = nullptr;
    if (!swap || FAILED(swap->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&back))) || !back)
        return false;
    D3D11_TEXTURE2D_DESC d{};
    back->GetDesc(&d);
    const bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                      d.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
    const bool rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                      d.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS;
    const bool rgb10 = d.Format == DXGI_FORMAT_R10G10B10A2_UNORM || d.Format == DXGI_FORMAT_R10G10B10A2_TYPELESS;
    const PixelLayout layout = bgra ? PixelLayout::Bgra8 : rgb10 ? PixelLayout::Rgb10A2 : PixelLayout::Rgba8;
    bool ok = false;
    ID3D11Device* dev = nullptr;
    back->GetDevice(&dev);
    ID3D11DeviceContext* ctx = nullptr;
    if (dev) dev->GetImmediateContext(&ctx);
    if (ctx && (bgra || rgba || rgb10))
    {
        ID3D11Texture2D* source = back;
        ID3D11Texture2D* resolved = nullptr;
        if (d.SampleDesc.Count > 1)
        {
            D3D11_TEXTURE2D_DESC r = d;
            r.SampleDesc.Count = 1; r.SampleDesc.Quality = 0; r.Usage = D3D11_USAGE_DEFAULT;
            r.BindFlags = 0; r.CPUAccessFlags = 0; r.MiscFlags = 0;
            if (SUCCEEDED(dev->CreateTexture2D(&r, nullptr, &resolved)) && resolved)
            {
                ctx->ResolveSubresource(resolved, 0, back, 0, d.Format);
                source = resolved;
            }
        }
        D3D11_TEXTURE2D_DESC s = d;
        s.SampleDesc.Count = 1; s.SampleDesc.Quality = 0; s.Usage = D3D11_USAGE_STAGING;
        s.BindFlags = 0; s.CPUAccessFlags = D3D11_CPU_ACCESS_READ; s.MiscFlags = 0; s.MipLevels = 1; s.ArraySize = 1;
        ID3D11Texture2D* staging = nullptr;
        if ((d.SampleDesc.Count == 1 || resolved) && SUCCEEDED(dev->CreateTexture2D(&s, nullptr, &staging)) && staging)
        {
            ctx->CopyResource(staging, source);
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m)) && m.pData)
            {
                ok = WriteSmallBmp(path, static_cast<const uint8_t*>(m.pData), d.Width, d.Height, m.RowPitch, layout);
                ctx->Unmap(staging, 0);
            }
            staging->Release();
        }
        if (resolved) resolved->Release();
    }
    else if (ctx && g_shotFailures.load() == 0)
        Log('W', "screenshot: back buffer format %d not supported", static_cast<int>(d.Format));
    if (ctx) ctx->Release();
    if (dev) dev->Release();
    back->Release();
    if (ok) ++g_shots; else ++g_shotFailures;
    return ok;
}

void Screenshots(IDXGISwapChain* swap)
{
    if (!swap) return;
    const std::string box = std::string(g.moduleDir) + "\\aimp-agent\\";
    if (g_shotRequested.exchange(false))
    {
        AcquireSRWLockExclusive(&g_shotLock);
        const std::string label = g_shotLabel;
        ReleaseSRWLockExclusive(&g_shotLock);
        const std::string path = box + "shot-" + label + ".bmp";
        Log('I', "screenshot %s: %s", label.c_str(), CaptureBackBuffer(swap, path) ? "saved" : "FAILED");
    }
    static ULONGLONG next = 0, nextFrame = 0;
    const ULONGLONG now = GetTickCount64();
    if (g_videoMs > 0 && now >= nextFrame && g_videoFrames < 4000)
    {
        nextFrame = now + static_cast<ULONGLONG>(g_videoMs);
        if (!g_videoFrames) CreateDirectoryA((box + "video").c_str(), nullptr);
        char name[64];
        _snprintf_s(name, sizeof(name), _TRUNCATE, "video\\f-%06u-%012llu.bmp", g_videoFrames.load(), now);
        if (CaptureBackBuffer(swap, box + name)) ++g_videoFrames;
    }
    if (g_recorderS > 0 && now >= next)
    {
        next = now + static_cast<ULONGLONG>(g_recorderS) * 1000;
        char name[64];
        _snprintf_s(name, sizeof(name), _TRUNCATE, "rec-%012llu.bmp", now);
        const std::string path = box + name;
        if (CaptureBackBuffer(swap, path))
        {
            g_recorderFiles.push_back(path);
            while (g_recorderFiles.size() > 8)
            {
                DeleteFileA(g_recorderFiles.front().c_str());
                g_recorderFiles.erase(g_recorderFiles.begin());
            }
        }
    }
}

// --- arrival placement -------------------------------------------------------
// One fixed-point native teleport of the local player per loaded generation,
// before the load barrier reports this endpoint loaded (see ArrivalReady).
struct ArrivalState
{
    uint32_t generation = 0;
    ULONGLONG since = 0, settledAt = 0, finishedAt = 0;
    uint64_t sincePresent = 0;
    bool holding = false, done = false, queued = false, verified = false;
    unsigned attempts = 0;
    float root[3] = {};
    char reason[96] = "not_configured";
};
SRWLOCK      g_arrivalLock = SRWLOCK_INIT;
ArrivalState g_arrival;
// Let the freshly loaded player settle before the reset: 3 s, measured at 30 fps
// (90 frames). Its post-load native mode 5 lasts frames, not seconds: at 8 fps
// 3 s was 24 frames and the reset failed its player_mode5 guard. Wait for both; the later budgets start after it.
constexpr ULONGLONG kArrivalSettleMs = 3000;
constexpr uint64_t  kArrivalSettleFrames = 90;
constexpr ULONGLONG kArrivalQueueMs = 10000;   // after settling: registry/controller not resolvable yet
constexpr ULONGLONG kArrivalTotalMs = 45000;   // after settling: the teleport's own budget is 30 s
constexpr ULONGLONG kArrivalSettleLimitMs = 60000;

bool ArrivalRead(uintptr_t at, uint32_t* out)
{
    if (!at || at > 0xfffffffbULL) return false;
    __try { memcpy(out, reinterpret_cast<const void*>(at), 4); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// --- start health ------------------------------------------------------------
// One queued native commit of [twin] start_health on the local player per loaded
// generation, after the arrival placement and before the load barrier reports
// loaded, so every Baseline the player channel sends already carries it.
struct StartHealthState
{
    uint32_t generation = 0;
    ULONGLONG since = 0, finishedAt = 0;
    bool queued = false, done = false, verified = false;
    unsigned attempts = 0, readback = 0;
    char reason[64] = "not_configured";
};
SRWLOCK          g_startHealthLock = SRWLOCK_INIT;
StartHealthState g_startHealthState;
constexpr ULONGLONG kStartHealthTotalMs = 30000;

void ArrivalFinish(ArrivalState& a, bool verified, const char* reason)
{
    a.holding = false; a.done = true; a.verified = verified; a.finishedAt = GetTickCount64();
    strncpy_s(a.reason, reason, _TRUNCATE);
    Log(verified ? 'I' : 'W', "arrival placement generation %u: %s after %llu ms (target %.3f,%.3f,%.3f root %.3f,%.3f,%.3f)",
        a.generation, reason, a.finishedAt - a.since, g_arrivalPoint[0], g_arrivalPoint[1], g_arrivalPoint[2],
        a.root[0], a.root[1], a.root[2]);
}

} // namespace

// ---------------------------------------------------------------------------
// Public surface
// ---------------------------------------------------------------------------
bool ArrivalConfigured() { return g.active && g_arrivalSet; }
bool HoldsBodies() { return g.active && g.holdBodies; }

bool ArrivalReady(uint32_t generation)
{
    if (!g.active || !g_arrivalSet || !generation) return true;
    AcquireSRWLockExclusive(&g_arrivalLock);
    ArrivalState& a = g_arrival;
    const ULONGLONG now = GetTickCount64();
    if (a.generation != generation)
    {
        a = ArrivalState{};
        a.generation = generation; a.since = now; a.sincePresent = g_presents.load(); a.holding = true;
        strncpy_s(a.reason, "resolving_local_player", _TRUNCATE);
        if (g_arrivalName[0])
        {
            bool found = false;
            for (const auto& r : active_level::Manifest().arrivals)
                if (!_stricmp(r.name, g_arrivalName)) { memcpy(g_arrivalPoint, r.pose, sizeof(g_arrivalPoint)); found = true; break; }
            Log(found ? 'I' : 'W', "arrival placement: [twin] arrival = %s in %s %s", g_arrivalName, active_level::Manifest().level,
                found ? "(generated arrival point)" : "is not a generated arrival point of the active level");
            if (!found) { ArrivalFinish(a, false, "arrival_name_not_in_level_manifest"); ReleaseSRWLockExclusive(&g_arrivalLock); return true; }
        }
        Log('I', "arrival placement generation %u: holding the load barrier for one fixed-point teleport to %.3f,%.3f,%.3f",
            generation, g_arrivalPoint[0], g_arrivalPoint[1], g_arrivalPoint[2]);
    }
    if (a.done) { ReleaseSRWLockExclusive(&g_arrivalLock); return true; }
    if (a.settledAt ? now - a.settledAt > kArrivalTotalMs : now - a.since > kArrivalSettleLimitMs)
    {
        ArrivalFinish(a, false, "arrival_timeout"); ReleaseSRWLockExclusive(&g_arrivalLock); return true;
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if (!a.settledAt)
    {
        if (now - a.since < kArrivalSettleMs || g_presents.load() - a.sincePresent < kArrivalSettleFrames)
        {
            strncpy_s(a.reason, "settling_loaded_player", _TRUNCATE);
            ReleaseSRWLockExclusive(&g_arrivalLock);
            return false;
        }
        a.settledAt = now;
    }
    if (!a.queued)
    {
        PlayerTeleportInstall();
        const uint32_t body = PlayerTeleportAvailable() ? npc_position_native::NativePlayer(base, ArrivalRead) : 0;
        uint32_t id = 0;
        if (body && ArrivalRead(body + 0x50, &id) && id)
        {
            ++a.attempts;
            a.queued = PlayerTeleportQueuePoint(body, id, g_arrivalPoint, generation, 1000);      // one second of proof
        }
        if (!a.queued)
        {
            if (now - a.settledAt > kArrivalQueueMs)
                ArrivalFinish(a, false, PlayerTeleportAvailable() ? "local_player_not_teleportable" : "native_teleport_unavailable");
            const bool done = a.done;
            ReleaseSRWLockExclusive(&g_arrivalLock);
            return done;
        }
        strncpy_s(a.reason, "teleport_queued", _TRUNCATE);
    }
    const PlayerTeleportSnapshot t = PlayerTeleportRead();
    memcpy(a.root, t.root, sizeof(a.root));
    if (t.generation != generation) ArrivalFinish(a, false, "teleport_generation_changed");
    else if (t.state == PlayerTeleportState::Verified) ArrivalFinish(a, true, "verified");
    else if (t.state == PlayerTeleportState::Failed)
    {
        char why[96];
        _snprintf_s(why, sizeof(why), _TRUNCATE, "teleport_failed:%s", t.reason);
        ArrivalFinish(a, false, why);
    }
    else strncpy_s(a.reason, t.state == PlayerTeleportState::Verifying ? "verifying_landing" : "teleport_queued", _TRUNCATE);
    const bool done = a.done;
    ReleaseSRWLockExclusive(&g_arrivalLock);
    return done;
}

bool StartHealthReady(uint32_t generation)
{
    if (!g.active || !g_startHealth || !generation) return true;
    AcquireSRWLockExclusive(&g_startHealthLock);
    StartHealthState& s = g_startHealthState;
    const ULONGLONG now = GetTickCount64();
    if (s.generation != generation)
    {
        s = StartHealthState{};
        s.generation = generation; s.since = now;
        strncpy_s(s.reason, "queueing", _TRUNCATE);
    }
    const auto finish = [&](bool verified, const char* why)
    {
        s.done = true; s.verified = verified; s.finishedAt = now;
        strncpy_s(s.reason, why, _TRUNCATE);
        Log(verified ? 'I' : 'W', "start health generation %u: %s, HP %u (wanted %u) after %llu ms", generation, why,
            s.readback, g_startHealth, now - s.since);
    };
    if (!s.done && now - s.since > kStartHealthTotalMs) finish(false, "start_health_timeout");
    if (!s.done && !s.queued)
    {
        ++s.attempts;
        const char* why = NativePlayerHealthDebugSet(g_startHealth);
        if (!strcmp(why, "queued")) { s.queued = true; strncpy_s(s.reason, "queued_for_native_phase", _TRUNCATE); }
        else strncpy_s(s.reason, why, _TRUNCATE);   // retried next poll (the player may not be resolvable yet)
    }
    else if (!s.done)
    {
        const NativePlayerDebugKillSnapshot k = NativePlayerDebugKillRead();
        if (!k.queued && k.desired == g_startHealth && k.generation == generation)
        {
            const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
            const uint32_t body = npc_position_native::NativePlayer(base, ArrivalRead);
            uint32_t packed = 0;
            if (body && ArrivalRead(body + 0x33C, &packed)) s.readback = packed & 65535;
            if (!strcmp(k.state, "set_native_commit") && s.readback == g_startHealth) finish(true, "verified");
            else finish(false, k.state);
        }
    }
    const bool done = s.done;
    ReleaseSRWLockExclusive(&g_startHealthLock);
    return done;
}

// --- two-PC conditions ---------------------------------------------------------
namespace {

// [twin] link_clock_skew_ppm / link_clock_offset_ms / link_clock_wrap_s
// (net/link_profile.h): the mod's own GetTickCount import -- every network
// timestamp and freshness window of this instance -- runs on another crystal
// and another uptime than the other twin's. GetTickCount64 (status.json tickMs,
// compared with the harness's own clock) and the game's clocks stay true.
struct ModClock
{
    bool     configured = false, installed = false;
    int32_t  ppm = 0;
    int64_t  offsetMs = 0;
    uint64_t anchor = 0;     // machine GetTickCount64 at attach
};
ModClock g_clock;
DWORD (WINAPI* o_ModGetTickCount)() = nullptr;

DWORD WINAPI Hk_ModGetTickCount()
{
    return link_profile::SkewedTick(GetTickCount64(), g_clock.anchor, g_clock.ppm, g_clock.offsetMs);
}

void InstallModClock()
{
    if (!g_link.Clock()) return;
    g_clock.configured = true;
    g_clock.ppm = g_link.clockSkewPpm;
    g_clock.anchor = GetTickCount64();
    g_clock.offsetMs = link_profile::ClockOffset(g_link, g_clock.anchor);
    g_clock.installed = Redirect(g_self, "mod", "KERNEL32.dll", "GetTickCount", 0, reinterpret_cast<void*>(&Hk_ModGetTickCount),
                                 reinterpret_cast<void**>(&o_ModGetTickCount));
    Log(g_clock.installed ? 'W' : 'E', "mod clock %s: GetTickCount runs %+d ppm, offset %lld ms (machine %llu -> mod %u now)%s",
        g_clock.installed ? "skewed" : "NOT skewed (import not found)", g_clock.ppm, static_cast<long long>(g_clock.offsetMs),
        static_cast<unsigned long long>(g_clock.anchor), Hk_ModGetTickCount(),
        g_link.clockWrapS ? "; the 32-bit tick wraps link_clock_wrap_s after attach" : "");
}

// Which TECH_COMMS archive this instance runs (a --stock-side instance must
// run the stock one). Hashed once at boot.
const char* g_techComms = "unchecked";

std::string TwoPcJson()
{
    // driftMs from one machine reading (exact); live: what the mod's own
    // GetTickCount import returns now agrees with it (within a tick or two).
    const uint64_t real = GetTickCount64();
    const uint32_t mod = g_clock.installed ? link_profile::SkewedTick(real, g_clock.anchor, g_clock.ppm, g_clock.offsetMs)
                                           : uint32_t(real);
    const int32_t drift = static_cast<int32_t>(mod - uint32_t(real + uint64_t(g_clock.offsetMs)));
    // A co-op pause ([net] pause_sync) holds the mod's GetTickCount back by the paused spans
    // (core/session_clock.h): add them back to compare the import with its base.
    const int32_t seen = static_cast<int32_t>(GetTickCount() + session_clock::OffsetMs() - mod);
    char clock[400];
    _snprintf_s(clock, sizeof(clock), _TRUNCATE,
        "{\"configured\":%s,\"installed\":%s,\"live\":%s,\"skewPpm\":%d,\"offsetMs\":%lld,\"wrapS\":%u,\"anchor\":%llu,"
        "\"machineMs\":%llu,\"modMs\":%u,\"driftMs\":%d}",
        g_clock.configured ? "true" : "false", g_clock.installed ? "true" : "false", seen >= -64 && seen <= 64 ? "true" : "false",
        g_clock.ppm, static_cast<long long>(g_clock.offsetMs), g_link.clockWrapS,
        static_cast<unsigned long long>(g_clock.anchor), static_cast<unsigned long long>(real), mod, drift);
    // The loot seed offset is lootseed's [debug] loot_seed_offset: status.json "loot".
    return std::string(",\"link\":") + SteamTransport::Get().LinkProfileJson() + ",\"clock\":" + clock +
           ",\"techComms\":\"" + g_techComms + "\"";
}

// twin-link:<key>:<value> / twin-link:reset (twin.h).
const char* LinkCommand(const std::string& argument)
{
    if (!SteamTransport::Get().UsingUdp()) return "link_not_open";
    link_profile::Profile next = g_link;
    if (argument == "reset") next = g_linkIni;
    else
    {
        const size_t colon = argument.find(':');
        if (colon == std::string::npos || colon == 0 || colon + 1 >= argument.size()) return "link_bad_setting";
        const std::string key = argument.substr(0, colon), value = argument.substr(colon + 1);
        if (link_profile::ClockKey(key.c_str())) return "link_clock_is_attach_only";
        bool known = false;
        if (!link_profile::ParseKey(key.c_str(), value.c_str(), next, &known)) return known ? "link_bad_value" : "link_bad_setting";
    }
    // The clock knobs were installed at attach; they never change at runtime.
    next.clockSkewPpm = g_link.clockSkewPpm;
    next.clockOffsetMs = g_link.clockOffsetMs;
    next.clockWrapS = g_link.clockWrapS;
    g_link = next;
    SteamTransport::Get().SetLinkProfile(g_link);
    Log('W', "link profile now: %s", DescribeLinkProfile(g_link).c_str());
    return "link_profile_applied";
}

} // namespace

const link_profile::Profile& LinkProfileSettings()
{
    static const link_profile::Profile off{};
    return g.active ? g_link : off;
}

bool Active() { return g.active; }
bool Headless() { return g.active && g.headless; }
bool NativeNetCapture() { return g.active && g.identityOk && g.nativeNetCapture; }
bool NativeNetInject() { return g.active && g.identityOk && g.nativeNetInject; }
const char* Instance() { return g.instance; }
const char* ModuleDirectory() { return g.moduleDir; }
bool KeepsFriendItems() { char child[8] = {}; return g.keepFriendItems || GetEnvironmentVariableA("AIMP_RELAUNCH", child, sizeof(child)) != 0; }
int NpcRemoteOwned() { return g.active ? g_npcRemoteOwned : 0; }
void RawStick(float& x, float& y) { const XINPUT_GAMEPAD pad = CurrentPad(); x = pad.sThumbLX / 32767.f; y = pad.sThumbLY / 32767.f; }
bool QteHold() { return g.active && g_qteHold; }
void QtePad(bool hold, unsigned delayMs, unsigned maxMs)
{
    if (!g.active) return;
    AcquireSRWLockExclusive(&g_padLock);
    if (hold)
    {
        g_script.clear();
        g_script.push_back(PadStep{(std::max)(1u, delayMs), 0, 0, 0, 0, 0, 0, 0});
        g_script.push_back(PadStep{(std::max)(1u, (std::min)(600000u, maxMs)), 0, -1.f, 0, 0, 1.f, 0, 0});
        g_scriptId = "qte-hold";
        g_scriptStart = GetTickCount64();
        g_scriptActive = true;
        ++g_scriptRuns;
    }
    else if (g_scriptId == "qte-hold") g_scriptActive = false;
    ReleaseSRWLockExclusive(&g_padLock);
    Log('I', "qte responder: %s", hold ? "LT + left stick back" : "released");
}
int NpcOwnershipCensusSeconds() { return g.active ? g_npcCensusS : 0; }

void EarlyAttach(HMODULE self)
{
    g_self = self;
    char instance[32] = {};
    const DWORD n = GetEnvironmentVariableA("AIMP_TWIN", instance, sizeof(instance));
    if (!n || n >= sizeof(instance) || !instance[0]) return;
    for (char* c = instance; *c; ++c)
        if (!isalnum(static_cast<unsigned char>(*c)) && *c != '_' && *c != '-') *c = '_';
    strncpy_s(g.instance, instance, _TRUNCATE);

    char path[MAX_PATH] = {};
    GetModuleFileNameA(self, path, MAX_PATH);
    if (char* slash = strrchr(path, '\\')) *slash = 0;
    strncpy_s(g.moduleDir, path, _TRUNCATE);
    ReadIni();

    const HMODULE exe = GetModuleHandleW(nullptr);
    g_exe = reinterpret_cast<uintptr_t>(exe);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(g_exe + dos->e_lfanew);
    g.identityOk = nt->FileHeader.TimeDateStamp == kExeTimeDateStamp &&
                   nt->OptionalHeader.SizeOfImage == kExeSizeOfImage;
    g.active = true;
    if (!g.identityOk)
    {
        Log('E', "AIMP_TWIN=%s but AI.exe is not the supported retail build; twin runtime stays off", g.instance);
        g.active = false;
        return;
    }

    Redirect(exe, "exe", "KERNEL32.dll", "CreateSemaphoreA", 0, &Hk_CreateSemaphoreA, reinterpret_cast<void**>(&o_CreateSemaphoreA));
    Redirect(exe, "exe", "KERNEL32.dll", "CreateSemaphoreW", 0, &Hk_CreateSemaphoreW, reinterpret_cast<void**>(&o_CreateSemaphoreW));
    Redirect(exe, "exe", "KERNEL32.dll", "CreateEventA", 0, &Hk_CreateEventA, reinterpret_cast<void**>(&o_CreateEventA));
    Redirect(exe, "exe", "KERNEL32.dll", "CreateEventW", 0, &Hk_CreateEventW, reinterpret_cast<void**>(&o_CreateEventW));
    Redirect(exe, "exe", "KERNEL32.dll", "CreateMutexA", 0, &Hk_CreateMutexA, reinterpret_cast<void**>(&o_CreateMutexA));
    Redirect(exe, "exe", "KERNEL32.dll", "CreateMutexW", 0, &Hk_CreateMutexW, reinterpret_cast<void**>(&o_CreateMutexW));
    Redirect(exe, "exe", "steam_api.dll", "SteamAPI_RestartAppIfNecessary", 0, &Hk_RestartApp, reinterpret_cast<void**>(&o_RestartApp));
    Redirect(exe, "exe", "steam_api.dll", "SteamAPI_Init", 0, &Hk_SteamInit, reinterpret_cast<void**>(&o_SteamInit));
    if (g.headless)
        Redirect(exe, "exe", "steam_api.dll", "SteamAPI_RegisterCallback", 0, &Hk_RegisterCallback, reinterpret_cast<void**>(&o_RegisterCallback));

    if (g.headless)
    {
        Redirect(exe, "exe", "USER32.dll", "MessageBoxA", 0, &Hk_MessageBoxA, reinterpret_cast<void**>(&o_MessageBoxA));
        Redirect(exe, "exe", "USER32.dll", "RegisterClassExA", 0, &Hk_RegisterClassExA, reinterpret_cast<void**>(&o_RegisterClassExA));
        Redirect(exe, "exe", "USER32.dll", "CreateWindowExA", 0, &Hk_CreateWindowExA, reinterpret_cast<void**>(&o_CreateWindowExA));
        Redirect(exe, "exe", "USER32.dll", "CreateWindowExW", 0, &Hk_CreateWindowExW, reinterpret_cast<void**>(&o_CreateWindowExW));
        Redirect(exe, "exe", "USER32.dll", "ShowWindow", 0, &Hk_ShowWindow, reinterpret_cast<void**>(&o_ShowWindow));
        Redirect(exe, "exe", "USER32.dll", "SetWindowPos", 0, &Hk_SetWindowPos, reinterpret_cast<void**>(&o_SetWindowPos));
        Redirect(exe, "exe", "USER32.dll", "SetFocus", 0, &Hk_SetFocus, reinterpret_cast<void**>(&o_SetFocus));
        Redirect(exe, "exe", "USER32.dll", "GetForegroundWindow", 0, &Hk_GetForegroundWindow, reinterpret_cast<void**>(&o_GetForegroundWindow));
        Redirect(exe, "exe", "USER32.dll", "GetActiveWindow", 0, &Hk_GetActiveWindow, reinterpret_cast<void**>(&o_GetActiveWindow));
        Redirect(exe, "exe", "USER32.dll", "ClipCursor", 0, &Hk_ClipCursor, reinterpret_cast<void**>(&o_ClipCursor));
        Redirect(exe, "exe", "USER32.dll", "SetCursorPos", 0, &Hk_SetCursorPos, reinterpret_cast<void**>(&o_SetCursorPos));
        Redirect(exe, "exe", "USER32.dll", "GetCursorPos", 0, &Hk_GetCursorPos, reinterpret_cast<void**>(&o_GetCursorPos));
        Redirect(exe, "exe", "USER32.dll", "GetAsyncKeyState", 0, &Hk_GetAsyncKeyState, reinterpret_cast<void**>(&o_GetAsyncKeyState));
        Redirect(exe, "exe", "USER32.dll", "RegisterRawInputDevices", 0, &Hk_RegisterRawInput, reinterpret_cast<void**>(&o_RegisterRawInput));
        Redirect(exe, "exe", "d3d11.dll", "D3D11CreateDeviceAndSwapChain", 0, &Hk_CreateDeviceAndSwapChain,
                 reinterpret_cast<void**>(&o_CreateDeviceAndSwapChain));
        // AI.exe imports XInput by ordinal: 2 GetState, 3 SetState, 4 GetCapabilities.
        Redirect(exe, "exe", "XINPUT1_3.dll", nullptr, 2, &Hk_XInputGetState, nullptr);
        Redirect(exe, "exe", "XINPUT1_3.dll", nullptr, 3, &Hk_XInputSetState, nullptr);
        Redirect(exe, "exe", "XINPUT1_3.dll", nullptr, 4, &Hk_XInputGetCapabilities, nullptr);
        // The mod's own foreground checks and hotkeys (F10 stops multiplayer).
        Redirect(self, "mod", "USER32.dll", "GetForegroundWindow", 0, &Hk_ModGetForegroundWindow, reinterpret_cast<void**>(&o_ModGetForegroundWindow));
        Redirect(self, "mod", "USER32.dll", "GetAsyncKeyState", 0, &Hk_GetAsyncKeyState, reinterpret_cast<void**>(&o_ModGetAsyncKeyState));
    }
    if (g.blockSaves) { save_guard::SetBlocked(true, false); save_guard::SetTwinHold(); }
    // Two-PC conditions: the mod clock acts before the game's own startup reads
    // a clock (the link profile itself waits for the transport).
    g_linkIni = g_link;
    InstallModClock();
    Log('I', "instance '%s' (%s) attached: %u import(s) redirected, %u failed; dir %s",
        g.instance, g.headless ? "headless" : "visible", g.patched, g.patchFailed, g.moduleDir);
    if (g_npcRemoteOwned || g_npcCensusS)
        Log('I', "npc ownership experiment: npc_remote_owned=%d npc_ownership_census_s=%d (client replicas only)",
            g_npcRemoteOwned, g_npcCensusS);
}

void OnBoot()
{
    if (!g.active) return;
    AcquireSRWLockExclusive(&g_logLock);
    std::string early(g_early, g_earlyUsed);
    g_earlyUsed = 0;
    g_logReady.store(true, std::memory_order_release);
    ReleaseSRWLockExclusive(&g_logLock);
    for (size_t at = 0; at < early.size(); )
    {
        size_t end = early.find('\n', at);
        if (end == std::string::npos) end = early.size();
        const std::string line = early.substr(at, end - at);
        at = end + 1;
        if (line.size() < 2) continue;
        LogWrite(line[0] == 'E' ? "ERR " : line[0] == 'W' ? "WARN" : "INFO", "twin: %s", line.c_str() + 2);
    }
    // Windows 11 throttles processes whose windows are all invisible (EcoQoS)
    // and ignores their timer-resolution requests, which stretches every Sleep
    // in the engine and stalls hidden twins for seconds. Opt out of both.
    {
        struct { ULONG Version, ControlMask, StateMask; } throttle{1, 0x1 | 0x4, 0};  // EXECUTION_SPEED | IGNORE_TIMER_RESOLUTION
        using SetInfo_t = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
        auto setInfo = reinterpret_cast<SetInfo_t>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "SetProcessInformation"));
        const BOOL throttled = setInfo && setInfo(GetCurrentProcess(), 4 /* ProcessPowerThrottling */, &throttle, sizeof(throttle));
        using TimeBegin_t = UINT(WINAPI*)(UINT);
        HMODULE winmm = GetModuleHandleA("winmm.dll");
        auto timeBegin = winmm ? reinterpret_cast<TimeBegin_t>(GetProcAddress(winmm, "timeBeginPeriod")) : nullptr;
        if (timeBegin) timeBegin(1);
        LogWrite("INFO", "twin: power throttling opt-out %s; 1 ms timer %s", throttled ? "applied" : "FAILED",
                 timeBegin ? "requested" : "unavailable");
    }
    LogWrite("INFO", "twin: frame cap %d fps, saves %s, audio %s", g.frameCap,
             g.blockSaves ? "blocked" : "ALLOWED", g.mute ? "muted" : "on");
    // Same per-process classification [spawn] remote_appearance = auto uses (stock|taylor|unknown|unreadable).
    g_techComms = tech_comms_scope::ArchiveKindName(tech_comms_scope::InstalledArchive(g.moduleDir));
    LogWrite("INFO", "twin: TECH_COMMS archive %s (%s)", g_techComms, tech_comms_scope::ArchivePath);
    if (g_link.Any())
        LogWrite("WARN", "twin: link profile (applied when the UDP transport opens): %s", DescribeLinkProfile(g_link).c_str());
    // Twin save capture: a blocked save write is kept in this instance's own
    // folder and answers later reads of that file here, also in the relaunched
    // child (AIMP_RELAUNCH present), which therefore keeps the captures.
    if (g.captureSaves && g.blockSaves)
    {
        char relaunched[8] = {};
        const bool child = GetEnvironmentVariableA("AIMP_RELAUNCH", relaunched, sizeof(relaunched)) != 0;
        const std::string agent = std::string(g.moduleDir) + "\\aimp-agent";
        CreateDirectoryA(agent.c_str(), nullptr);
        save_guard::SetCaptureDirectory(agent + "\\twin-saves", !child);
    }
    if (g_equipmentNestedProbe)
    {
        aimp::FullPlayerEquipmentSetNestedTriggerProbe(true);
        LogWrite("WARN", "twin: equipment_nested_trigger_probe=1: a native immediate trigger (530820) precedes each due remote equipment restore");
    }
    if (g.mute)
        if (HANDLE t = CreateThread(nullptr, 0, &MuteThread, nullptr, 0, nullptr)) CloseHandle(t);
}

// After everything of ours is drawn (d3d11_hooks.cpp): a capture shows what a player sees, the on-screen notice included.
void AfterOverlay(IDXGISwapChain* swap)
{
    if (Active()) Screenshots(swap);
}
void BeforePresent(IDXGISwapChain* swap)
{
    if (!g.active) return;
    g_presents.fetch_add(1, std::memory_order_relaxed);
    MoveTraceFrame();
    if (g.blockSaves) { save_guard::Install(); stats_guard::Install(); }

    if (g.headless)
    {
        // Keep the game's focus byte set; a hidden window never receives
        // WM_SETFOCUS. Post one activation a second for the first 20 s after
        // the window exists, so the input managers also see "active".
        auto* focus = reinterpret_cast<volatile uint8_t*>(g_exe + kFocusByteRva);
        if (!*focus) { *focus = 1; ++g_focusWrites; }
        static ULONGLONG nextPost = 0;
        const HWND w = g_gameWindow.load();
        const ULONGLONG now = GetTickCount64();
        if (w && now >= nextPost && now - g_windowCreatedAt < 20000)
        {
            nextPost = now + 1000;
            PostMessageA(w, WM_ACTIVATE, WA_ACTIVE, 0);
            PostMessageA(w, WM_SETFOCUS, 0, 0);
            ++g_activationPosts;
        }
    }

    if (g.headless) BotTick();

    // Frame cap: sleeping here throttles the whole engine, which waits on
    // presentation, so two hidden instances stay light on the GPU and CPU.
    static LARGE_INTEGER freq{}, last{};
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    if (last.QuadPart && freq.QuadPart)
    {
        double elapsed = static_cast<double>(now.QuadPart - last.QuadPart) / static_cast<double>(freq.QuadPart);
        if (g.frameCap > 0)
        {
            const double target = 1.0 / g.frameCap;
            if (elapsed < target)
            {
                const DWORD ms = static_cast<DWORD>((target - elapsed) * 1000.0);
                if (ms) Sleep(ms);
                QueryPerformanceCounter(&now);
                elapsed = static_cast<double>(now.QuadPart - last.QuadPart) / static_cast<double>(freq.QuadPart);
            }
        }
        if (elapsed > 0) g_fps = g_fps * 0.95 + (1.0 / elapsed) * 0.05;
    }
    last = now;
}

const char* CheckpointFile() { return g.active ? g.checkpointFile : ""; }

// The native name an authored SwitchLevel of a registered level names it by ("Production\TECH_Hub").
// Mailbox thread only (static buffer; both callers copy it at once).
static const char* AuthoredLevelName(const level_manifest::Manifest& level)
{
    static char name[72];
    _snprintf_s(name, sizeof(name), _TRUNCATE, "Production\\%s", level.directory);
    for (const auto* m : level_registry::All())
        for (const auto& s : m->switches)
            if (s.target && level_manifest::SameNativeName(level, s.target)) strncpy_s(name, s.target, _TRUNCATE);
    return name;
}

const char* Command(const std::string& command)
{
    if (command.rfind("twin-", 0) != 0) return nullptr;
    if (!g.active) return "twin_inactive";
    if (command == "twin-ping") return "pong";
    if (command.rfind("twin-move-trace:", 0) == 0) return MoveTraceCommand(command);
    if (command.rfind("twin-step-trace:", 0) == 0) return CopyStepsTraceCommand(command);
    if (command == "twin-step-crowd") return CopyStepsCrowdCommand();
    if (command == "twin-step-bank-lost") return CopyStepsLoseBankCommand();
    if (command.rfind("twin-audio-tap:", 0) == 0) return AudioTapCommand(command);
    // The crash record (core/crash_record.h): twin-crash:heap jumps into data, as the host's game did; twin-crash:read reads address 4.
    // This player's health, through the same native commit as [twin] start_health: a fight that goes on longer than one life.
    if (command.rfind("twin-health-copy:", 0) == 0) return NativePlayerHealthDebugSet(static_cast<uint32_t>((std::max)(1, atoi(command.c_str() + 17))), true);
    if (command.rfind("twin-health:", 0) == 0) return NativePlayerHealthDebugSet(static_cast<uint32_t>((std::max)(1, atoi(command.c_str() + 12))));
    if (command.rfind("twin-clock-", 0) == 0) return EngineClockTwinCommand(command);   // game/engine_clock.h
    if (command.rfind("twin-ragdoll-", 0) == 0) return RagdollPoseTwinCommand(command);   // game/ragdoll_pose.h
    if (command.rfind("twin-grab-nobody:", 0) == 0 || command.rfind("twin-grab-lost:", 0) == 0) return GrabPartnerTwinCommand(command);   // game/grab_partner.h
    if (command == "twin-crash:heap") { static uint32_t data[4]{}; AIMP_WARN("twin: crash asked for"); reinterpret_cast<void (*)()>(new uint32_t[64]{uint32_t(uintptr_t(data))})(); }
    if (command == "twin-crash:file") return FileReaderNoteCrash();     // game/file_reader_note.h
    if (command == "twin-crash:read") { AIMP_WARN("twin: crash asked for"); return *reinterpret_cast<const char* const volatile*>(4); }
    if (command.rfind("twin-alien-variant:", 0) == 0) return AlienPairedNativeWant(atoi(command.c_str() + 19));   // game/alien_paired_native.h; -1: the engine's choice
    if (command.rfind("twin-hiding-drag:", 0) == 0) return PlayerHidingNativeTwinDrag(atoi(command.c_str() + 17));
    if (command.rfind("twin-paired-forget:", 0) == 0) return NpcPairedNativeForget(atoi(command.c_str() + 19));
    if (command.rfind("twin-copy-drive:", 0) == 0) return CopyDriveCommand(command.c_str() + 16);
    if (command == "twin-loot-none") return LootSeedTwinNone();
    if (command.rfind("twin-pickup:", 0) == 0) return PickupNativeTwin(command.c_str() + 12);
    // twin-latency:<even_send_rate><adaptive_delay><npc_news_at_once>, each 0 or 1: 000 is the pacing of 0.10.20, in the running session.
    if (command.rfind("twin-npc-delay:", 0) == 0) return NpcReplicaNativeDelayCommand(command.c_str() + 15);
    if (command.rfind("twin-latency:", 0) == 0)
    {
        const std::string bits = command.substr(13);
        if (bits.size() != 3 || bits.find_first_not_of("01") != std::string::npos) return "latency_bad_command";
        auto& cfg = Config::Get();
        cfg.evenSendRate = bits[0] == '1'; cfg.adaptiveDelay = bits[1] == '1'; cfg.npcNewsAtOnce = bits[2] == '1';
        return "latency_set";
    }
    if (command.rfind("twin-native-", 0) == 0) return NativeNetCaptureCommand(command);
    if (command == "twin-input-stop")
    {
        AcquireSRWLockExclusive(&g_padLock);
        g_scriptActive = false;
        ReleaseSRWLockExclusive(&g_padLock);
        return "input_stopped";
    }
    if (command.rfind("twin-film:", 0) == 0)      // twin-film:<ms>[,full]: frames into aimp-agent\video from now on; 0 ends it
    {
        g_videoFull = command.find(",full") != std::string::npos;
        if (const int ms = (std::max)(0, atoi(command.c_str() + 10)); ms != g_videoMs) { if (ms) g_videoFrames = 0; g_videoMs = ms; }      // the limit is one film's, not the run's
        return "film_set";
    }
    if (command.rfind("twin-shot:", 0) == 0)
    {
        const std::string label = command.substr(10);
        for (char c : label)
            if (!isalnum(static_cast<unsigned char>(c)) && c != '_' && c != '-') return "shot_bad_label";
        if (label.empty() || label.size() > 40) return "shot_bad_label";
        AcquireSRWLockExclusive(&g_shotLock);
        g_shotLabel = label;
        ReleaseSRWLockExclusive(&g_shotLock);
        g_shotRequested = true;
        return "shot_requested";
    }
    if (command == "twin-bot-follow")
    {
        if (!g.headless) return "bot_requires_headless";
        g_botMode = 1;
        Log('I', "follow bot on (keeps %.1f m)", g_botFollowM);
        return "bot_following";
    }
    if (command.rfind("twin-aim:", 0) == 0 || command.rfind("twin-aim-fire:", 0) == 0)
    {
        if (!g.headless) return "aim_requires_headless";
        const bool fire = command.rfind("twin-aim-fire:", 0) == 0;
        std::string id = command.substr(fire ? 14 : 9);
        unsigned holdMs = 0;
        float within = 0, closing = 0;
        if (const auto colon = id.find(':'); fire && colon != std::string::npos)
        {
            std::string ms = id.substr(colon + 1);
            if (const auto next = ms.find(':'); next != std::string::npos)
            {
                within = float(atof(ms.c_str() + next + 1));
                if (const auto third = ms.find(':', next + 1); third != std::string::npos) closing = float(atof(ms.c_str() + third + 1));
                if (!(within > 0.5f && within < 100.f)) return "aim_bad_range";
                ms.resize(next);
            }
            if (ms.empty() || ms.size() > 5 || ms.find_first_not_of("0123456789") != std::string::npos) return "aim_bad_hold";
            holdMs = static_cast<unsigned>(atoi(ms.c_str()));
            id.resize(colon);
        }
        if (id.empty() || id.size() > 6 || id.find_first_not_of("0123456789") != std::string::npos) return "aim_bad_id";
        g_aim = AimState{};
        g_aim.target = static_cast<uint32_t>(atoi(id.c_str()));
        g_aim.fire = fire; g_aim.holdMs = holdMs; g_aim.within = within; g_aim.closing = closing;
        g_aim.startedAt = GetTickCount64();
        g_aim.reason = "started";
        g_botMode = 2;
        Log('I', "aim assist on character %u%s", g_aim.target, fire ? " (one shot when aligned)" : "");
        return fire ? "aim_fire_on" : "aim_on";
    }
    if (command.rfind("twin-own-acts:", 0) == 0) return OwnActsTwinCommand(command);   // game/own_acts.h: nohand:<0|1>, shift:<m>, mute:<0|1>
    if (command.rfind("twin-copy-blast-misses:", 0) == 0) { FullPlayerExplosionTwinMiss(command.back() == '1'); return "copy_blast_misses_set"; }
    if (command.rfind("twin-copy-blows-miss:", 0) == 0) { NativeEventRelayTwinBlowsMiss(command.back() == '1'); return "copy_blows_miss_set"; }
    if (command.rfind("twin-npc-script:", 0) == 0)      // twin-npc-script:<id> (host): the script commands of a switched-off NPC run
        return PlayerHidingKillNativeTwinScripts(unsigned(std::atoi(command.c_str() + 16))) ? "npc_script_on" : "npc_script_no_such_npc";
    if (command.rfind("twin-npc-kill:", 0) == 0)        // twin-npc-kill:<id> (host): one NPC of this game dies by the native commit
        return NativeHealthDebugKillNpc(unsigned(std::atoi(command.c_str() + 14)));
    if (command == "twin-ignored:host" || command == "twin-ignored:client") return NpcIgnoreOne(command == "twin-ignored:host");
    if (command.rfind("twin-npc-held:", 0) == 0) return NpcDeathHeldTwin(uint32_t((std::max)(0, std::atoi(command.c_str() + 14))));
    if (command.rfind("twin-drop:", 0) == 0) return NpcPoseDropTwin(command.c_str() + 10);
    if (command.rfind("twin-ignored:", 0) == 0) return NpcIgnorePlayers(command.back() == '1');
    if (command.rfind("twin-frame-cap:", 0) == 0)       // twin-frame-cap:<n>: another frame rate in the running game (tools/twin_endure.py)
    {
        const int cap = std::atoi(command.c_str() + 15);
        if (cap < 5 || cap > 250) return "frame_cap_bad_argument";
        g.frameCap = cap; return "frame_cap_set";
    }
    if (command.rfind("twin-npc-pace:", 0) == 0) return NpcPaceLever(command == "twin-npc-pace:off" ? -1 : std::atoi(command.c_str() + 14));
    if (command.rfind("twin-npc-health:", 0) == 0) {    // twin-npc-health:<id>:<hp> (host): what an NPC of this game has left
        unsigned id = 0, hp = 0;
        return std::sscanf(command.c_str() + 16, "%u:%u", &id, &hp) == 2 && hp ? NativeHealthDebugKillNpc(id, hp) : "npc_health_bad_command";
    }
    if (command.rfind("twin-npc-place:", 0) == 0)       // twin-npc-place:<id>:x,y,z (host): an NPC of this game set down at a floor point
    {
        unsigned id = 0; float p[3] = {};
        if (sscanf_s(command.c_str() + 15, "%u:%f,%f,%f", &id, &p[0], &p[1], &p[2]) != 4 || !std::isfinite(p[0] + p[1] + p[2]) ||
            fabsf(p[0]) > 100000 || fabsf(p[1]) > 100000 || fabsf(p[2]) > 100000) return "npc_place_bad_argument";
        PlayerTeleportInstall();
        return PlayerTeleportPlaceNpc(id, p) ? "npc_place_queued" : "npc_place_no_such_npc";
    }
    // twin-air: into the air, and it falls. twin-teleport-quick: one second of proof instead of ten (a missing floor shows in it: 5 m of fall), for a spot whose landing is not the test.
    if (const bool drop = command.rfind("twin-air:", 0) == 0, quick = command.rfind("twin-teleport-quick:", 0) == 0; drop || quick || command.rfind("twin-teleport:", 0) == 0)
    {
        // Relocate this instance's own player during a session, as a lift ride
        // or scripted teleport would (one native reset, player_teleport.cpp, the
        // same proven path as [twin] arrival): scenario lift_ride. The point must
        // be a standable floor point; the player lands 0.25 m above it.
        float p[3] = {};
        if (sscanf_s(command.c_str() + (drop ? 9 : quick ? 20 : 14), "%f%*[ ,]%f%*[ ,]%f", &p[0], &p[1], &p[2]) != 3 ||
            !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) ||
            fabsf(p[0]) > 100000 || fabsf(p[1]) > 100000 || fabsf(p[2]) > 100000) return "teleport_bad_point";
        const uint32_t generation = CharacterSpawnGeneration();
        PlayerTeleportInstall();
        if (!generation || !PlayerTeleportAvailable()) return "teleport_unavailable";
        const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
        const uint32_t body = npc_position_native::NativePlayer(base, ArrivalRead);
        uint32_t id = 0;
        if (!body || !ArrivalRead(body + 0x50, &id) || !id) return "teleport_no_local_player";
        // One teleport at a time: the previous one may still be proving its
        // landing (player_teleport.cpp, 10 s). Busy is retryable, not a refusal.
        const PlayerTeleportState current = PlayerTeleportRead().state;
        if (current == PlayerTeleportState::Queued || current == PlayerTeleportState::Verifying) return "teleport_busy";
        if (!PlayerTeleportQueuePoint(body, id, p, generation, drop ? kPlayerTeleportDrop : quick ? 1000u : 10000u))
        {
            // Name the guard that refused (player_teleport.cpp Guard(), e.g. player_mode5).
            static char refused[128];
            _snprintf_s(refused, sizeof(refused), _TRUNCATE, "teleport_refused:%s", PlayerTeleportRead().reason);
            return refused;
        }
        Log('I', "session teleport of the local player to %.3f,%.3f,%.3f queued (lift-ride stand-in)", p[0], p[1], p[2]);
        return "teleport_queued";
    }
    if (command == "twin-level-exit") return SessionGuardsLevelExitLever();
    if (command.rfind("twin-level-exit:", 0) == 0)
    {
        // The same lever to any registered level (generator id, e.g. SCI_HUB): scenario level_tour.
        const auto* level = level_registry::FindByLevel(command.c_str() + 16);
        return level ? SessionGuardsLevelExitLever(AuthoredLevelName(*level)) : "level_exit_not_registered";
    }
    if (command.rfind("twin-solo-level:", 0) == 0)
    {
        // A player taking a level exit alone, before opening the session (scenario admission_solo_hub):
        // the native SwitchLevel request a carried transition makes (session_guards.cpp: find 3A86C0,
        // queue 37B320, request 39A650(1)) to `name` ("Production\TECH_Hub"). Solo only: refused while a
        // load cycle is armed or connected, where a level change belongs to the carried transition.
        // The argument is the generator id (TECH_HUB; mailbox commands carry no backslash); the native
        // name is the one an authored SwitchLevel of a registered level names it by ("Production\TECH_Hub").
        const auto* level = level_registry::FindByLevel(command.c_str() + 16);
        if (!level) return "solo_level_not_registered";
        const char* name = AuthoredLevelName(*level);
        if (!CharacterSpawnGeneration()) return "solo_level_requires_a_loaded_world";
        if (SessionGuardsRead().connected || LoadChannelRead().enabled) return "solo_level_requires_no_session";
        Log('I', "solo level switch to '%s' (%s) requested before any session", name, level->level);
        return SessionGuardsSwitchLevel(name);
    }
    // Door access (access_native.cpp): grant a keycard/tool locally, or make a
    // local switch write / request_open through the hooked native entry.
    if (command.rfind("twin-access-", 0) == 0) return AccessTwinCommand(command);
    // Hack stations (tool_native.cpp): complete a station's minigame natively on this machine
    // (twin-tool-hack:<station>), watch an authored LogicOnce (twin-tool-watch:<id>.<id>...).
    if (command.rfind("twin-tool-", 0) == 0) return ToolTwinCommand(command);
    // Rewire (rewire_relay.cpp): this machine's Rewire UI toggles a system (twin-rewire-toggle:<system>:<location>:<0|1>,
    // dotted full paths), or watch one (twin-rewire-watch:<system>:<location>).
    if (command.rfind("twin-rewire-", 0) == 0) return RewireTwinCommand(command);
    // The spectator camera alone (game/spectate.h): twin-spectate:1|0.
    // Break one feature in the middle of play (net/feature_recovery.h): twin-feature-fail:<feature>.
    // A fault inside the engine with its script lock held (game/script_lock_guard.h): twin-engine-fault:<n>. The next exit this game takes alone goes at
    // once, with the partner's copy still there, as until 0.10.28 (net/exit_alone.h): twin-exit-at-once.
    if (command.rfind("twin-engine-fault:", 0) == 0) return ScriptLockTwinFault(command.substr(18));
    if (command == "twin-exit-at-once") return SessionTwinExitAtOnce();
    if (command.rfind("twin-feature-fail:", 0) == 0) return FeatureRecoveryTwinCommand(command);
    if (command.rfind("twin-load-watch:", 0) == 0) return LoadWatchTwinCommand(command);
    if (command.rfind("twin-profile:", 0) == 0) return OwnProfileTwinCommand(command);   // game/own_profile.h: mark|skip
    if (command.rfind("twin-drain-hold:", 0) == 0) return SessionTwinDrainHold(command.c_str() + 16);   // net/drain_policy.h
    if (command.rfind("twin-one-load:", 0) == 0) return LoadChannelTwinOneLoad(command.c_str() + 14);   // differs|lost: the friend's next one
    if (command.rfind("twin-spectate:", 0) == 0) return SpectateTwinCommand(command);
    if (command.rfind("twin-wound:", 0) == 0) return CopyWoundTwinCommand(command);   // game/copy_wound.h: the partner's story wounds, 0 drawn as before, 1 off
    if (command.rfind("twin-crowd", 0) == 0) return crowd_test::Command(command);
    if (command == "twin-kill-arriving") return NativePlayerHealthDebugKill(true);      // the friend's copy, also before its session plays (kill-player:remote refuses then)
    if (command.rfind("twin-mouse:", 0) == 0) return MouseCommand(command.substr(11));
    if (command.rfind("twin-key:", 0) == 0) return PlayerKeysTwinCommand(command);   // game/player_keys.h: the help keys, without a key
    if (command == "twin-mark") { PingTwinPress(); return "mark_pressed"; }   // net/ping.h: the key that marks what this player looks at
    if (command.rfind("twin-tracker:", 0) == 0) return TrackerPartnerTwinCommand(command);   // game/tracker_partner.h: how this machine's motion tracker shows the partner
    if (command.rfind("twin-sight-rays:", 0) == 0) return CopySightRays(command);   // game/copy_sight.h: what an NPC with its eye there sees of a player
    if (command.rfind("twin-smooth:", 0) == 0) {if(command=="twin-smooth:reset")CopyPoseGripReset();return CopySmoothTwinCommand(command);}   // game/copy_smooth.h: the partner's body, frame by frame
    if (command.rfind("twin-animate:", 0) == 0) return FullPlayerTraversalTwinCommand(command);
    if (command.rfind("twin-view:", 0) == 0) return OwnViewTwinCommand(command);
    if (command.rfind("twin-exit-early:", 0) == 0) return StoryTriggersTwinExit(command);   // game/exit_waits.h
    if (command.rfind("twin-own-effects:", 0) == 0) return OwnEffectsTwinCommand(command);
    if (command.rfind("twin-view-trace:", 0) == 0) return ViewTraceTwinCommand(command);
    // The host player's key while its world waits for the friend's load (net/load_wait.h).
    if (command == "twin-load-wait-cancel") return LoadWaitCancel();
    // Item levers on this process's own player (game/twin_items.h): grant, the
    // radial pick / weapon slot, use, held activate, throw. Frame-pass mailbox.
    if (twin_items::Owns(command)) return TwinItemsCommand(command);
    if (command == "twin-give-partner") return GiveItemTwinCommand();          // game/give_item.h: the key that hands the partner an item
    // Objective levers on this process's own objectives through the retail setters (game/objective_mirror.h).
    if (ObjectiveMirrorOwns(command)) return ObjectiveMirrorCommand(command);
    // A catalogued story beat fired on this process as its own device or NPC would (game/beat_relay.h):
    // twin-beat:<leaf>:<key>, hex as in beat_catalog.h.
    if (command.rfind("twin-beat:", 0) == 0 || command.rfind("twin-pin:", 0) == 0 || command.rfind("twin-flags", 0) == 0) return BeatRelayTwinCommand(command);
    // Retail debug-checkpoint jump / checkpoint fire (game/debug_checkpoint.h):
    // test saves at later TECH_COMMS phases with [twin] capture_saves.
    if (command.rfind("twin-debug-checkpoint:", 0) == 0) return debug_checkpoint::Jump(command.c_str() + 22);
    if (command.rfind("twin-checkpoint:", 0) == 0) return debug_checkpoint::Fire(command.c_str() + 16);
    if (command == "twin-debug-checkpoints") return debug_checkpoint::LogLists();
    if (command.rfind("twin-face:", 0) == 0)
    {
        // Turn the camera onto a world point with the real right stick (a save
        // terminal screen, a lift button), no weapon raised: scenario save_terminal.
        if (!g.headless) return "face_requires_headless";
        float p[3] = {};
        if (sscanf_s(command.c_str() + 10, "%f%*[ ,]%f%*[ ,]%f", &p[0], &p[1], &p[2]) != 3 ||
            !std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2]) ||
            fabsf(p[0]) > 100000 || fabsf(p[1]) > 100000 || fabsf(p[2]) > 100000) return "face_bad_point";
        g_aim = AimState{};
        g_aim.point = true;
        g_aim.gun = command.size() > 4 && command.compare(command.size() - 4, 4, ":gun") == 0;
        memcpy(g_aim.at, p, sizeof(p));
        g_aim.startedAt = GetTickCount64();
        g_aim.reason = "started";
        g_botMode = 2;
        Log('I', "face assist on point %.3f,%.3f,%.3f", p[0], p[1], p[2]);
        return "face_on";
    }
    if (command.rfind("twin-approach:", 0) == 0)
    {
        // Walk this player up to a character (scenario alien_kill: the client
        // walks into the Alien replica so the host's Alien meets its copy).
        if (!g.headless) return "approach_requires_headless";
        const std::string id = command.substr(14);
        if (id.empty() || id.size() > 6 || id.find_first_not_of("0123456789") != std::string::npos) return "approach_bad_id";
        g_approachTarget = static_cast<uint32_t>(atoi(id.c_str()));
        g_bot = BotStats{};
        g_botMode = 3;
        Log('I', "approach bot on character %u (stops at %.1f m)", g_approachTarget.load(), kApproachStopM);
        return "approach_on";
    }
    if (command == "twin-aim-off" || command == "twin-bot-off")
    {
        g_botMode = 0;
        g_aim.reason = "off";
        AcquireSRWLockExclusive(&g_padLock);
        g_botPad = XINPUT_GAMEPAD{};
        ReleaseSRWLockExclusive(&g_padLock);
        return command == "twin-aim-off" ? "aim_off" : "bot_off";
    }
    if (command.rfind("twin-input:", 0) == 0)
    {
        if (!g.headless) return "input_requires_headless";
        return LoadScript(command.substr(11));
    }
    if (command.rfind("twin-link:", 0) == 0) return LinkCommand(command.substr(10));
    // One frame that takes this long (a level streaming in, a disk spinning up): everything on the Present thread waits.
    if (command.rfind("twin-stall:", 0) == 0)
    {
        const int ms = atoi(command.c_str() + 11);
        if (ms < 1 || ms > 10000) return "stall_bad_ms";
        Sleep(static_cast<DWORD>(ms)); return "stalled";
    }
    if (command.rfind("twin-link-outage:", 0) == 0)
    {
        const std::string ms = command.substr(17);
        if (ms.empty() || ms.size() > 6 || ms.find_first_not_of("0123456789") != std::string::npos) return "link_bad_outage";
        return SteamTransport::Get().LinkOutage(static_cast<uint32_t>(atoi(ms.c_str()))) ? "link_outage_started" : "link_not_open";
    }
    return "unknown_twin_command";
}

std::string StatusJson()
{
    if (!g.active) return "null";
    unsigned step = 0;
    ULONGLONG elapsed = 0;
    const XINPUT_GAMEPAD pad = CurrentPad(&step, &elapsed);
    AcquireSRWLockShared(&g_padLock);
    const bool scripting = g_scriptActive;
    const size_t steps = g_script.size();
    const std::string id = g_scriptId;
    const unsigned runs = g_scriptRuns;
    ReleaseSRWLockShared(&g_padLock);
    const HWND w = g_gameWindow.load();
    const save_guard::Stats guard = save_guard::Read();
    const bool camValid = GameState::Get().CameraValid();
    const PlayerPose cam = GameState::Get().LocalPose();
    AcquireSRWLockShared(&g_arrivalLock);
    const ArrivalState arrival = g_arrival;
    ReleaseSRWLockShared(&g_arrivalLock);
    char arrivalJson[512];
    _snprintf_s(arrivalJson, sizeof(arrivalJson), _TRUNCATE,
        "{\"configured\":%s,\"point\":[%.3f,%.3f,%.3f],\"generation\":%u,\"holding\":%s,\"done\":%s,\"verified\":%s,"
        "\"attempts\":%u,\"elapsedMs\":%llu,\"root\":[%.3f,%.3f,%.3f],\"reason\":\"%s\"}",
        g_arrivalSet ? "true" : "false", g_arrivalPoint[0], g_arrivalPoint[1], g_arrivalPoint[2], arrival.generation,
        arrival.holding ? "true" : "false", arrival.done ? "true" : "false", arrival.verified ? "true" : "false",
        arrival.attempts, arrival.since ? (arrival.done ? arrival.finishedAt : GetTickCount64()) - arrival.since : 0ULL,
        arrival.root[0], arrival.root[1], arrival.root[2], arrival.reason);
    AcquireSRWLockShared(&g_startHealthLock);
    const StartHealthState start = g_startHealthState;
    ReleaseSRWLockShared(&g_startHealthLock);
    char startJson[256];
    _snprintf_s(startJson, sizeof(startJson), _TRUNCATE,
        "{\"configured\":%s,\"value\":%u,\"generation\":%u,\"queued\":%s,\"done\":%s,\"verified\":%s,\"attempts\":%u,\"readback\":%u,\"reason\":\"%s\"}",
        g_startHealth ? "true" : "false", g_startHealth, start.generation, start.queued ? "true" : "false",
        start.done ? "true" : "false", start.verified ? "true" : "false", start.attempts, start.readback, start.reason);
    // Aim assist and this instance's own weapon state (slot 0..6, 9 held item, 10 none).
    const AimState aim = g_aim;
    FullPlayerEquipmentState equipment;
    const bool equipmentValid = FullPlayerEquipmentCapture(equipment, GetTickCount(), 2000);
    char aimJson[640];
    _snprintf_s(aimJson, sizeof(aimJson), _TRUNCATE,
        "{\"target\":%u,\"fire\":%s,\"fired\":%s,\"shots\":%u,\"ticks\":%u,\"aligned\":%u,\"reason\":\"%s\",\"yawErr\":%.4f,"
        "\"pitchErr\":%.4f,\"distance\":%.3f,\"kYaw\":%.2f,\"kPitch\":%.2f,\"pitchSign\":%d,\"firedAgoMs\":%lld,"
        "\"equipment\":{\"valid\":%s,\"selected\":%u,\"enabled\":%u,\"present\":%u,\"ammo\":[%u,%u,%u,%u,%u,%u,%u]}}",
        aim.target, aim.fire ? "true" : "false", aim.fired ? "true" : "false", aim.shots, aim.ticks, aim.aligned, aim.reason,
        aim.yawErr, aim.pitchErr, aim.distance, aim.yaw.k, aim.pitch.k, aim.pitchSign,
        aim.firedAt ? static_cast<long long>(GetTickCount64() - aim.firedAt) : -1LL,
        equipmentValid ? "true" : "false", unsigned(equipment.selected), unsigned(equipment.enabled), unsigned(equipment.presentMask),
        equipment.ammo[0], equipment.ammo[1], equipment.ammo[2], equipment.ammo[3], equipment.ammo[4], equipment.ammo[5], equipment.ammo[6]);
    char json[5120];
    _snprintf_s(json, sizeof(json), _TRUNCATE,
        "{\"instance\":\"%s\",\"headless\":%s,\"patched\":%u,\"patchFailed\":%u,\"renamedObjects\":%u,"
        "\"window\":\"%p\",\"windowVisible\":%s,\"showsHidden\":%u,\"focusWrites\":%u,\"activationPosts\":%u,\"swallowed\":%u,"
        "\"overlayCallbacks\":%u,\"overlayLastActive\":%d,"
        "\"fps\":%.1f,\"frameCap\":%d,\"savesBlocked\":%u,\"deletesBlocked\":%u,\"streamsRefused\":%u,\"lastBlockedSave\":\"%s\","
        "\"savesAllowed\":%u,\"progressHeld\":%u,\"progressPassed\":%u,\"progressRead\":%s,\"savesCaptured\":%u,\"capturedReads\":%u,\"capturedNewestSlot\":%d,"
        "\"storagePatched\":%s,\"storageFailed\":%s,\"mutedSessions\":%u,\"muteScans\":%u,\"fullscreenRefused\":%u,\"shots\":%u,\"shotFailures\":%u,\"recorderS\":%d,"
        "\"input\":{\"active\":%s,\"script\":\"%s\",\"runs\":%u,\"step\":%u,\"steps\":%u,\"elapsedMs\":%llu,\"polls\":%u,"
        "\"lx\":%d,\"ly\":%d,\"rx\":%d,\"ry\":%d,\"buttons\":%u},"
        "\"camera\":{\"valid\":%s,\"pos\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,\"pitch\":%.4f},"
        "\"bot\":{\"mode\":\"%s\",\"followM\":%.2f,\"ticks\":%u,\"moving\":%u,\"stuck\":%u,\"noTarget\":%u,\"distance\":%.3f,\"error\":%.3f},"
        "\"aim\":%s,\"arrival\":%s,\"startHealth\":%s}",
        g.instance, g.headless ? "true" : "false", g.patched, g.patchFailed, g_renamed.load(),
        reinterpret_cast<void*>(w), (w && IsWindowVisible(w)) ? "true" : "false", g_showsHidden.load(), g_focusWrites.load(),
        g_activationPosts.load(), g_swallowed.load(), g_overlayCallbacks.load(), g_overlayLastActive.load(),
        g_fps, g.frameCap, guard.writes, guard.deletes, guard.streams, guard.last,
        guard.allowed, guard.progressHeld, guard.progressPassed, guard.progressRead ? "true" : "false", guard.captured, guard.capturedReads, guard.capturedNewestSlot,
        guard.installed ? "true" : "false", guard.failed ? "true" : "false", g_mutedSessions.load(), g_muteScans.load(), g_fullscreenRefused.load(), g_shots.load(), g_shotFailures.load(), g_recorderS,
        scripting ? "true" : "false", id.c_str(), runs, step, static_cast<unsigned>(steps),
        static_cast<unsigned long long>(elapsed), g_padPolls.load(),
        pad.sThumbLX, pad.sThumbLY, pad.sThumbRX, pad.sThumbRY, static_cast<unsigned>(pad.wButtons),
        camValid ? "true" : "false", cam.position.x, cam.position.y, cam.position.z, cam.yaw, cam.pitch,
        g_botMode.load() == 3 ? "approach" : g_botMode.load() == 2 ? "aim" : g_botMode.load() ? "follow" : "off", g_botFollowM, g_bot.ticks, g_bot.moving, g_bot.stuck, g_bot.noTarget,
        g_bot.distance, g_bot.error, aimJson, arrivalJson, startJson);
    // Two-PC conditions: link profile, mod clock, TECH_COMMS archive.
    std::string out(json);
    const size_t close = out.rfind('}');
    if (close != std::string::npos)
    {
        std::string extra = TwoPcJson();
        // Debug-checkpoint lever and the captured-save source (game/debug_checkpoint.h, CheckpointFile()).
        std::string file;
        for (const char* c = g.checkpointFile; *c; ++c) { if (*c == '\\' || *c == '"') file += '\\'; file += *c; }
        extra += ",\"mouse\":" + MouseJson();
        extra += ",\"crowd\":" + crowd_test::Json();
        extra += ",\"debugCheckpoint\":" + debug_checkpoint::StatusJson() + ",\"checkpointFile\":\"" + file + "\"";
        out.insert(close, extra);
    }
    return out;
}

} // namespace aimp::twin
