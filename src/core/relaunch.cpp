#include "core/relaunch.h"
#include "core/relaunch_model.h"

#include "core/config.h"
#include "core/log.h"
#include "game/checkpoint_control.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/native_health_sync.h"
#include "game/save_guard.h"
#include "game/spectate.h"
#include "net/load_channel.h"
#include "net/session.h"
#include "net/transport.h"

#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

// See relaunch.h. The decisions live in relaunch_model.h (offline tests); this
// file only observes the session and performs the Windows side.

namespace aimp::relaunch {
namespace model = relaunch_model;
namespace {

constexpr DWORD kParentWaitMs = 30000;          // child: bounded wait for the parent's exit
constexpr UINT kExitCode = 0xA1E1;              // parent: "ended by an automatic relaunch"
constexpr uint64_t kReconnectHintMs = 180000;   // child: suggest a manual restart after this
constexpr uint64_t kReconnectedNoteMs = 30000;  // child: "reconnected" stays on the console this long
constexpr DWORD kFinalWriteWaitMs = 20000;      // parent: a Cloud write that began after the decision

// --- DllMain-time state: written once, before BootThread exists -------------
struct Early
{
    bool present = false, valid = false;
    model::Record record;
    const char* wait = "none";
    const char* restartApp = "untouched";
    DWORD waitedMs = 0, waitError = 0;
    uint64_t attachedAt = 0;
    wchar_t cwd[1024] = {};   // the directory this process started in
};
Early g_early;

// --- SteamAPI_RestartAppIfNecessary in a relaunched child ----------------------
// The parent was started by Steam; the child inherits Steam's environment
// (SteamAppId etc.) but its creator is the game, not the Steam client. Should
// steam_api judge that "not launched through Steam", it would start a fresh
// copy through Steam and quit this one, which loses AIMP_RELAUNCH and the
// remembered partner. The child is a continuation of a Steam launch, so the
// check answers false (as twin.cpp does for twin instances). SteamAPI_Init and
// its ownership check are untouched.
bool __cdecl ChildRestartAppIfNecessary(uint32_t) { return false; }

void** FindImportSlot(HMODULE module, const char* dll, const char* name)
{
    auto* base = reinterpret_cast<uint8_t*>(module);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    if (!base || dos->e_magic != IMAGE_DOS_SIGNATURE) return nullptr;
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(base + dos->e_lfanew);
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
            const auto* ibn = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (!strcmp(reinterpret_cast<const char*>(ibn->Name), name)) return reinterpret_cast<void**>(&slots->u1.Function);
        }
    }
    return nullptr;
}

const char* KeepSteamLaunch()
{
    char twin[8] = {};
    if (GetEnvironmentVariableA("AIMP_TWIN", twin, sizeof(twin))) return "twin_runtime_handles_it";
    void** slot = FindImportSlot(GetModuleHandleW(nullptr), "steam_api.dll", "SteamAPI_RestartAppIfNecessary");
    if (!slot) return "import_not_found";
    DWORD protection = 0;
    if (!VirtualProtect(slot, sizeof(void*), PAGE_READWRITE, &protection)) return "import_write_failed";
    *slot = reinterpret_cast<void*>(&ChildRestartAppIfNecessary);
    VirtualProtect(slot, sizeof(void*), protection, &protection);
    return "answers_false_for_this_continuation";
}

// --- Present-thread state ----------------------------------------------------
SRWLOCK g_lock = SRWLOCK_INIT;
struct State
{
    model::Machine machine;
    model::Settings settings;
    bool historyLoaded = false, reasonCaptured = false;
    std::string role = "unknown", transport = "steam", reason = "none";
    uint64_t self = 0, host = 0, peer = 0;
    char loadState[96] = "", admissionState[96] = "";
    DWORD childPid = 0, error = 0;
    const char* failure = "";
    model::Phase loggedPhase = model::Phase::Idle;
    model::Wait loggedWait = model::Wait::None;
    uint64_t nextGuardInstall = 0;
    unsigned writesInFlight = 0;
    uint64_t lastWriteAt = 0;
    bool managerBusy = false, guardInstalled = false, network = false;
};
State g;

void Copy(char* out, size_t size, const char* text)
{
    if (!out || !size) return;
    _snprintf_s(out, size, _TRUNCATE, "%s", text ? text : "");
}

bool SameImageAsSelf(HANDLE process, bool& known)
{
    known = false;
    wchar_t self[1024] = {}, other[1024] = {};
    const DWORD n = GetModuleFileNameW(nullptr, self, _countof(self));
    DWORD size = _countof(other);
    if (!n || n >= _countof(self) || !QueryFullProcessImageNameW(process, 0, other, &size)) return true;
    known = true;
    return _wcsicmp(self, other) == 0;
}

model::Settings SettingsFrom(const Config& cfg)
{
    model::Settings s;
    s.enabled = cfg.autoRelaunch;
    s.delayMs = static_cast<uint32_t>(cfg.relaunchDelayS) * 1000u;
    s.cap = static_cast<unsigned>(cfg.relaunchCap);
    s.windowMs = static_cast<uint64_t>(cfg.relaunchWindowS) * 1000u;
    return s;
}

std::wstring Widen(const std::string& text) { return std::wstring(text.begin(), text.end()); }

// Child-visible evidence for the twin harness (tools/twin_harness.py adopts a
// relaunched instance only through it) and for anyone reading the folder.
void PublishRecord(const model::Record& record, DWORD child)
{
    const std::string box = ModuleDir() + "\\aimp-agent";
    CreateDirectoryA(box.c_str(), nullptr);
    char json[512];
    _snprintf_s(json, sizeof(json), _TRUNCATE,
        "{\"schema\":1,\"parentPid\":%lu,\"childPid\":%lu,\"attempt\":%u,\"cap\":%u,\"reason\":\"%s\","
        "\"role\":\"%s\",\"transport\":\"%s\",\"peer\":\"%llu\",\"tickMs\":%llu}\n",
        static_cast<unsigned long>(record.parentPid), static_cast<unsigned long>(child), record.attempt, g.settings.cap,
        record.reason.c_str(), record.role.c_str(), record.transport.c_str(),
        static_cast<unsigned long long>(record.peer), static_cast<unsigned long long>(GetTickCount64()));
    const std::string path = box + "\\relaunch.json", temporary = path + ".tmp";
    const HANDLE f = CreateFileA(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    const DWORD size = static_cast<DWORD>(strlen(json));
    const bool ok = WriteFile(f, json, size, &written, nullptr) && written == size;
    CloseHandle(f);
    if (ok) MoveFileExA(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// The child starts a fresh aimp.log; keep this process's log next to it.
// One file per attempt slot, so a capped series leaves at most `cap` of them.
void PreserveLogs(unsigned attempt)
{
    const std::string dir = ModuleDir();
    char name[64];
    _snprintf_s(name, sizeof(name), _TRUNCATE, "\\aimp-relaunch-%u.log", attempt);
    CopyFileA((dir + "\\aimp.log").c_str(), (dir + name).c_str(), FALSE);
    _snprintf_s(name, sizeof(name), _TRUNCATE, "\\aimp-timeline-relaunch-%u.log", attempt);
    if (GetFileAttributesA((dir + "\\aimp-timeline.log").c_str()) != INVALID_FILE_ATTRIBUTES)
        CopyFileA((dir + "\\aimp-timeline.log").c_str(), (dir + name).c_str(), FALSE);
}

unsigned WritesInFlight()
{
    const auto guard = save_guard::Read();
    return guard.inFlight + guard.openStreams;
}

// Creates the child and ends this process. Returns only when the child could
// not be created; g describes the failure.
void Launch(uint64_t now)
{
    model::Record record;
    record.parentPid = GetCurrentProcessId();
    record.history = g.machine.ChildHistory(now, g.settings.windowMs);
    record.attempt = static_cast<unsigned>(record.history.size());
    record.role = g.role == "host" ? "host" : "client";
    record.transport = g.transport == "udp" ? "udp" : "steam";
    record.peer = g.peer;
    record.reason = model::Token(g.reason) ? g.reason : "error";
    const std::string text = model::Encode(record);
    model::Record check;
    const auto fail = [&](const char* why, DWORD error) {
        g.failure = why;
        g.error = error;
        g.machine.phase = model::Phase::Failed;
        AIMP_ERR("relaunch: cannot relaunch (%s, error %lu); restart the game by hand", why, error);
    };
    if (!model::Decode(text, check)) { fail("record_encode_failed", 0); return; }

    wchar_t exe[1024] = {};
    const DWORD length = GetModuleFileNameW(nullptr, exe, _countof(exe));
    if (!length || length >= _countof(exe)) { fail("exe_path_unavailable", GetLastError()); return; }
    const wchar_t* raw = GetCommandLineW();
    std::wstring command = model::StripConnectLobby(raw ? raw : L"");
    if (command.empty()) command = L"\"" + std::wstring(exe) + L"\"";
    if (model::ContainsConnectLobby(command)) { fail("connect_lobby_left_on_command_line", 0); return; }

    std::vector<std::wstring> inherited;
    if (LPWCH block = GetEnvironmentStringsW())
    {
        for (const wchar_t* p = block; *p; p += wcslen(p) + 1) inherited.emplace_back(p);
        FreeEnvironmentStringsW(block);
    }
    std::vector<std::string> notes;
    const auto entries = model::BuildEnvironment(inherited, Widen(text), &notes);
    std::wstring environment = model::EnvironmentBlock(entries);
    std::vector<wchar_t> commandBuffer(command.begin(), command.end());
    commandBuffer.push_back(L'\0');

    STARTUPINFOW parent{};
    parent.cb = sizeof(parent);
    GetStartupInfoW(&parent);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    if (parent.dwFlags & STARTF_USESHOWWINDOW)
    {
        startup.dwFlags |= STARTF_USESHOWWINDOW;
        startup.wShowWindow = parent.wShowWindow;
    }
    PROCESS_INFORMATION child{};
    const wchar_t* cwd = g_early.cwd[0] ? g_early.cwd : nullptr;
    AIMP_INFO("relaunch: starting attempt %u/%u (%s, role %s, transport %s, partner %llu)%s%s", record.attempt,
              g.settings.cap, record.reason.c_str(), record.role.c_str(), record.transport.c_str(),
              static_cast<unsigned long long>(record.peer), notes.empty() ? "" : "; environment: ",
              notes.empty() ? "" : notes.front().c_str());
    // Suspended: nothing of the child runs (not even its DLLs) until this
    // process is certain to end. The record names it first, so a harness that
    // tears down in between still finds it (twin_harness relaunched_children).
    if (!CreateProcessW(exe, commandBuffer.data(), nullptr, nullptr, FALSE,
                        CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | CREATE_DEFAULT_ERROR_MODE, environment.data(), cwd,
                        &startup, &child))
    {
        fail("create_process_failed", GetLastError());
        return;
    }
    g.childPid = child.dwProcessId;
    PublishRecord(record, child.dwProcessId);
    // A Cloud write that slipped in after the decision completes first. One
    // that never returns keeps this game running instead: the unstarted child
    // is discarded and the session waits for a manual restart.
    const ULONGLONG started = GetTickCount64();
    while (WritesInFlight() && GetTickCount64() - started < kFinalWriteWaitMs) Sleep(20);
    if (WritesInFlight())
    {
        TerminateProcess(child.hProcess, 1);
        CloseHandle(child.hThread);
        CloseHandle(child.hProcess);
        g.childPid = 0;
        fail("steam_cloud_write_did_not_return", 0);
        return;
    }
    g.machine.phase = model::Phase::Launched;
    AIMP_INFO("relaunch: child pid %lu created; it waits for this process (pid %lu) to exit, then boots and reconnects. "
              "This process ends now.", child.dwProcessId, GetCurrentProcessId());
    PreserveLogs(record.attempt);
    ResumeThread(child.hThread);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    // TerminateProcess, not ExitProcess: ExitProcess kills the engine's threads
    // first and then runs every DLL detach and the game's static destructors,
    // which can deadlock on locks those threads held (dllmain.cpp detach note)
    // or block on Steam. The kernel closes every handle, including the
    // single-instance semaphore and the UDP socket the child needs. No save is
    // in flight (checked above); Steam Cloud syncs from the Steam client.
    TerminateProcess(GetCurrentProcess(), kExitCode);
}

void LogPhase(const model::Observation& o)
{
    const auto phase = g.machine.phase;
    // "Disabled" is only worth a line once a session actually ends.
    if (phase != g.loggedPhase && !(phase == model::Phase::Disabled && !o.terminal))
    {
        switch (phase)
        {
        case model::Phase::Armed:
            AIMP_INFO("relaunch: armed (gameplay admitted as %s, partner %llu, transport %s; auto_relaunch=%d delay=%us cap=%u/%us)",
                      g.role.c_str(), static_cast<unsigned long long>(g.peer), g.transport.c_str(), g.settings.enabled,
                      g.settings.delayMs / 1000, g.settings.cap, static_cast<unsigned>(g.settings.windowMs / 1000));
            break;
        case model::Phase::Scheduled:
            AIMP_WARN("relaunch: session ended by %s (load=%s admission=%s); relaunching in %u ms, attempt %u/%u",
                      model::ReasonWords(g.reason), g.loadState, g.admissionState, g.settings.delayMs, g.machine.attempt,
                      g.settings.cap);
            break;
        case model::Phase::WaitingForSave:
            AIMP_INFO("relaunch: grace over; checking Steam Cloud writes and the save manager");
            break;
        case model::Phase::Capped:
            AIMP_WARN("relaunch: session ended by %s, but %u automatic relaunches already happened within %u s; "
                      "close the game and start again by hand", model::ReasonWords(g.reason), g.machine.attempt,
                      static_cast<unsigned>(g.settings.windowMs / 1000));
            break;
        case model::Phase::Cancelled:
            AIMP_INFO("relaunch: multiplayer was stopped on purpose (F10 / multiplayer-stop); no automatic relaunch");
            break;
        case model::Phase::Disabled:
            AIMP_INFO("relaunch: [net] auto_relaunch = 0; the ended session needs a manual restart");
            break;
        case model::Phase::Concluded:
            AIMP_WARN("relaunch: the session ended on purpose at a level exit (load=%s); no automatic relaunch",
                      g.loadState[0] ? g.loadState : "concluded");
            break;
        default:
            break;
        }
        g.loggedPhase = phase;
    }
    if (g.machine.waiting != g.loggedWait)
    {
        if (g.machine.waiting != model::Wait::None)
            AIMP_INFO("relaunch: waiting before relaunching: %s", model::WaitName(g.machine.waiting));
        g.loggedWait = g.machine.waiting;
    }
}

} // namespace

void EarlyAttach()
{
    g_early.attachedAt = GetTickCount64();
    const DWORD cwd = GetCurrentDirectoryW(_countof(g_early.cwd), g_early.cwd);
    if (!cwd || cwd >= _countof(g_early.cwd)) g_early.cwd[0] = 0;
    wchar_t text[model::kMaxRecordChars + 2] = {};
    const DWORD n = GetEnvironmentVariableW(L"AIMP_RELAUNCH", text, _countof(text));
    if (!n) return;
    g_early.present = true;
    if (n >= _countof(text)) { g_early.wait = "record_too_long"; return; }
    std::string ascii;
    for (DWORD i = 0; i < n; ++i)
    {
        if (text[i] < 0x20 || text[i] > 0x7E) { g_early.wait = "record_not_ascii"; return; }
        ascii.push_back(static_cast<char>(text[i]));
    }
    model::Record record;
    if (!model::Decode(ascii, record)) { g_early.wait = "record_invalid"; return; }
    if (record.parentPid == GetCurrentProcessId()) { g_early.wait = "record_names_this_process"; return; }
    g_early.record = record;
    g_early.valid = true;
    g_early.restartApp = KeepSteamLaunch();
    // The game's single-instance check (a named semaphore created on the main
    // thread after DllMain) must not see the parent. The parent ends itself
    // right after creating us; wait for that here, bounded.
    const HANDLE parent = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, record.parentPid);
    if (!parent) { g_early.waitError = GetLastError(); g_early.wait = "parent_already_gone"; return; }
    bool known = false;
    if (!SameImageAsSelf(parent, known) && known)
    {
        CloseHandle(parent);
        g_early.wait = "parent_pid_belongs_to_another_program";
        return;
    }
    const ULONGLONG start = GetTickCount64();
    const DWORD result = WaitForSingleObject(parent, kParentWaitMs);
    g_early.waitedMs = static_cast<DWORD>(GetTickCount64() - start);
    g_early.wait = result == WAIT_OBJECT_0 ? "parent_exited" : result == WAIT_TIMEOUT ? "parent_wait_timeout" : "parent_wait_failed";
    if (result == WAIT_FAILED) g_early.waitError = GetLastError();
    CloseHandle(parent);
}

void OnBoot()
{
    if (!g_early.present) return;
    if (!g_early.valid)
    {
        AIMP_WARN("relaunch: AIMP_RELAUNCH is present but unusable (%s); this process starts as a fresh launch", g_early.wait);
        return;
    }
    const auto& r = g_early.record;
    AIMP_INFO("relaunch: this process was started by an automatic relaunch of pid %u (attempt %u, after %s, role %s, "
              "transport %s, partner %llu); parent %s after %lu ms; SteamAPI_RestartAppIfNecessary %s",
              r.parentPid, r.attempt, model::ReasonWords(r.reason), r.role.c_str(), r.transport.c_str(),
              static_cast<unsigned long long>(r.peer), g_early.wait, g_early.waitedMs, g_early.restartApp);
    if (!std::strcmp(g_early.wait, "parent_wait_timeout"))
        AIMP_WARN("relaunch: the previous game process did not exit within %lu ms; the game's single-instance check may refuse this one",
                  kParentWaitMs);
}

void ApplyConfigOverrides(Config& cfg)
{
    if (!g_early.valid) return;
    const auto o = model::ChooseOverrides(cfg.peerSteamId, cfg.mode, cfg.lobbyEnabled, cfg.transport, &g_early.record);
    if (o.peerChanged || o.modeChanged || o.lobbyChanged)
        AIMP_INFO("relaunch: reconnecting as %s (%s): peer_steamid %llu -> %llu, mode %s -> %s, lobby %d -> %d",
                  g_early.record.role.c_str(), o.why, static_cast<unsigned long long>(cfg.peerSteamId),
                  static_cast<unsigned long long>(o.peerSteamId), cfg.mode.c_str(), o.mode.c_str(),
                  cfg.lobbyEnabled ? 1 : 0, o.lobbyEnabled ? 1 : 0);
    else
        AIMP_INFO("relaunch: configuration kept (%s)", o.why);
    cfg.peerSteamId = o.peerSteamId;
    cfg.mode = o.mode;
    cfg.lobbyEnabled = o.lobbyEnabled;
}

void Tick()
{
    const Config& cfg = Config::Get();
    Session& session = Session::Get();
    const uint64_t now = GetTickCount64();
    const auto settings = SettingsFrom(cfg);
    const bool network = session.NetworkEnabled();
    // Pass-through on a host (writes allowed), blocking on a client: either
    // way the guard sees every Steam Cloud write and whether one is in flight.
    if (settings.enabled && network && now >= g.nextGuardInstall)
    {
        g.nextGuardInstall = now + 1000;
        if (!save_guard::Read().installed) save_guard::Install();
    }

    // Observe outside our lock; nothing below calls back into this module.
    model::Observation o;
    o.now = now;
    o.alpha = cfg.multiplayerAlpha;
    o.admitted = session.GameplayReady();
    const auto load = LoadChannelRead();
    // A host that keeps its world retires only its peer (load_channel.cpp
    // SuspendPeer): neither that nor the old copy's retirement ends this process.
    o.terminal = network && !load.suspended && (session.GameplayAdmissionFailed() || load.restartRequired);
    // A level exit (either side) ends the session on purpose: load Conclude.
    o.concluded = network && load.concluded;
    const auto remote = FullPlayerRemoteGetSnapshot();
    o.remoteRestart = network && remote.restartRequired && !load.suspended &&
                      !load.transitioning && !load.transitionImageWait;   // its own limits: net/drain_policy.h
    o.death = network && (NativePlayerHealthTerminalDrainActive() ||
              (remote.restartRequired && (!std::strcmp(remote.reason, "player_death_restart_required") ||
                                          !std::strcmp(remote.reason, "sealed_dead_native_destroy_dispatched"))));
    // The role of the session that was admitted counts too: a barrier that is cleared names no host for a moment.
    o.hosts = session.HostsThisGame() || g.role == "host";
    const auto guard = save_guard::Read();
    o.writesInFlight = guard.inFlight + guard.openStreams;
    o.lastWriteAt = guard.lastWriteTick;
    const auto checkpoint = CheckpointRead();
    o.managerBusy = checkpoint.valid && (checkpoint.busy || checkpoint.pending);
    const uint64_t self = SteamTransport::Get().SelfSteamId();
    const uint64_t host = session.AdmissionHost(), peer = session.AdmissionPeer();
    const char* admissionState = session.GameplayAdmissionState();

    AcquireSRWLockExclusive(&g_lock);
    if (!g.historyLoaded)
    {
        g.historyLoaded = true;
        if (g_early.valid) g.machine.history = g_early.record.history;
    }
    g.settings = settings;
    g.network = network;
    g.guardInstalled = guard.installed;
    g.writesInFlight = o.writesInFlight;
    g.lastWriteAt = o.lastWriteAt;
    g.managerBusy = o.managerBusy;
    if (o.admitted && !g.machine.admittedOnce)
    {
        g.self = self;
        g.host = host;
        g.peer = peer;
        g.role = host && host == self ? "host" : "client";
        g.transport = cfg.transport == "udp" ? "udp" : "steam";
    }
    const bool launch = g.machine.Step(g.settings, o);
    if (g.machine.terminalSeen && !g.reasonCaptured)
    {
        g.reasonCaptured = true;
        Copy(g.loadState, sizeof(g.loadState), load.state);
        Copy(g.admissionState, sizeof(g.admissionState), admissionState);
    }
    if (g.machine.terminalSeen && g.machine.phase != model::Phase::Launching && g.machine.phase != model::Phase::Launched)
        g.reason = model::ReasonToken(g.machine.deathSeen, g.loadState, g.admissionState);
    LogPhase(o);
    if (launch) Launch(now);
    ReleaseSRWLockExclusive(&g_lock);
}

// copy-health:<N>: the copy's seed commit (native_health_sync.cpp SeedPhase),
// queued for the copy's own actor phase; the host's lane 1 then sends it.
static const char* CopyHealth(const std::string& text)
{
    if (text.empty() || text.size() > 5 || text.find_first_not_of("0123456789") != std::string::npos) return "copy_health_value_invalid";
    const unsigned long health = std::strtoul(text.c_str(), nullptr, 10);
    FullPlayerNativeContext c;
    if (!health || !FullPlayerCopyContext(c, false) || !c.body) return "copy_health_no_native_copy";
    uint32_t packed = 0;
    __try { packed = *reinterpret_cast<const uint32_t*>(c.body + 0x33C); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return "copy_health_copy_unreadable"; }
    return NativePlayerHealthSeedCopy(static_cast<uint32_t>(health), packed >> 16);
}

const char* Command(const std::string& command)
{
    const bool local = command == "kill-player:local", remote = command == "kill-player:remote";
    const bool heal = command.rfind("copy-health:", 0) == 0;
    if (!local && !remote && !heal) return nullptr;
    Session& session = Session::Get();
    // Alone while the friend is away (twin scenario host_dies_waiting): the own player only.
    if (local && !session.GameplayReady() && LoadChannelRead().rearms) return NativePlayerHealthDebugKill(false);
    if (!session.GameplayReady()) return heal ? "health_requires_admitted_gameplay" : "kill_requires_admitted_gameplay";
    const uint64_t self = SteamTransport::Get().SelfSteamId();
    if (!self || session.AdmissionHost() != self) return heal ? "health_requires_host_authority" : "kill_requires_host_authority";
    if (heal) return CopyHealth(command.substr(12));
    if (remote) SpectateArrivalOver();
    return NativePlayerHealthDebugKill(remote);
}

std::string StatusJson()
{
    const auto kill = NativePlayerDebugKillRead();
    AcquireSRWLockShared(&g_lock);
    const auto& m = g.machine;
    const uint64_t now = GetTickCount64();
    std::string history;
    const auto& source = m.history;
    for (size_t i = 0; i < source.size(); ++i) history += (i ? "," : "") + std::to_string(source[i]);
    const int64_t due = (m.phase == model::Phase::Scheduled && m.dueAt > now) ? static_cast<int64_t>(m.dueAt - now) : 0;
    const int64_t writeAge = g.lastWriteAt && g.lastWriteAt <= now ? static_cast<int64_t>(now - g.lastWriteAt) : -1;
    char json[2048];
    _snprintf_s(json, sizeof(json), _TRUNCATE,
        "{\"enabled\":%s,\"relaunched\":%s,\"parentPid\":%lu,\"attempt\":%u,\"inheritedAttempt\":%u,\"cap\":%u,\"windowS\":%u,"
        "\"delayMs\":%u,\"history\":[%s],\"previousReason\":\"%s\",\"parentWait\":\"%s\",\"parentWaitMs\":%lu,"
        "\"state\":\"%s\",\"admitted\":%s,\"terminal\":%s,\"death\":%s,\"reason\":\"%s\",\"role\":\"%s\",\"transport\":\"%s\","
        "\"peer\":\"%llu\",\"loadState\":\"%s\",\"admissionState\":\"%s\",\"dueInMs\":%lld,\"waiting\":\"%s\",\"childPid\":%lu,"
        "\"failure\":\"%s\",\"error\":%lu,\"admittedAtMs\":%llu,\"terminalAtMs\":%llu,\"deathAtMs\":%llu,"
        "\"save\":{\"guard\":%s,\"inFlight\":%u,\"lastWriteAgeMs\":%lld,\"managerBusy\":%s},"
        "\"kill\":{\"queued\":%s,\"remote\":%s,\"state\":\"%s\",\"generation\":%u,\"queuedAtMs\":%u,\"doneAtMs\":%u}}",
        g.settings.enabled ? "true" : "false", g_early.valid ? "true" : "false",
        g_early.valid ? static_cast<unsigned long>(g_early.record.parentPid) : 0ul, m.attempt,
        g_early.valid ? g_early.record.attempt : 0u, g.settings.cap, static_cast<unsigned>(g.settings.windowMs / 1000),
        g.settings.delayMs, history.c_str(), g_early.valid ? g_early.record.reason.c_str() : "",
        g_early.present ? g_early.wait : "none", static_cast<unsigned long>(g_early.waitedMs),
        model::PhaseName(m.phase), m.admittedOnce ? "true" : "false", m.terminalSeen ? "true" : "false",
        m.deathSeen ? "true" : "false", g.reason.c_str(), g.role.c_str(), g.transport.c_str(),
        static_cast<unsigned long long>(g.peer), g.loadState, g.admissionState, static_cast<long long>(due),
        model::WaitName(m.waiting), static_cast<unsigned long>(g.childPid), g.failure, static_cast<unsigned long>(g.error),
        static_cast<unsigned long long>(m.admittedAt), static_cast<unsigned long long>(m.terminalAt),
        static_cast<unsigned long long>(m.deathAt),
        g.guardInstalled ? "true" : "false", g.writesInFlight, static_cast<long long>(writeAge), g.managerBusy ? "true" : "false",
        kill.queued ? "true" : "false", kill.remote ? "true" : "false", kill.state, kill.generation, kill.queuedAt, kill.doneAt);
    ReleaseSRWLockShared(&g_lock);
    return json;
}

bool ConsoleText(char* first, size_t firstSize, char* second, size_t secondSize)
{
    Copy(first, firstSize, "");
    Copy(second, secondSize, "");
    AcquireSRWLockShared(&g_lock);
    const auto& m = g.machine;
    const uint64_t now = GetTickCount64();
    const char* ended = model::ReasonShort(g.reason);
    const char* manual = "Close the game, then start again: host first, the friend uses Join Game.";
    bool shown = true;
    switch (m.phase)
    {
    case model::Phase::Scheduled:
    case model::Phase::WaitingForSave:
    case model::Phase::Launching:
    case model::Phase::Launched:
        _snprintf_s(first, firstSize, _TRUNCATE, "Session ended (%s). Restarting the game and reconnecting... attempt %u/%u",
                    ended, m.attempt, g.settings.cap);
        Copy(second, secondSize, m.phase == model::Phase::WaitingForSave && m.waiting != model::Wait::None
             ? "Waiting for the game to finish saving first. Both games restart by themselves."
             : "Both games restart by themselves; do not close them. F10 cancels.");
        break;
    case model::Phase::Capped:
        _snprintf_s(first, firstSize, _TRUNCATE, "Session ended (%s). Automatic restart limit reached (%u in %u minutes).",
                    ended, g.settings.cap, static_cast<unsigned>(g.settings.windowMs / 60000));
        Copy(second, secondSize, manual);
        break;
    case model::Phase::Failed:
        _snprintf_s(first, firstSize, _TRUNCATE, "Session ended (%s). Automatic restart failed (%s, error %lu).",
                    ended, g.failure, static_cast<unsigned long>(g.error));
        Copy(second, secondSize, manual);
        break;
    case model::Phase::Cancelled:
        if (!m.terminalSeen) { shown = false; break; }
        Copy(first, firstSize, "Session ended. Automatic restart cancelled (multiplayer stopped on purpose).");
        Copy(second, secondSize, manual);
        break;
    case model::Phase::Concluded:
        // Co-op covers one level so far. The level-exit save is written; the
        // switch itself is refused (game/level_exit_guard.h), so the screen
        // stays dark on the player who reached the exit.
        Copy(first, firstSize, "Co-op ended at the level exit (mission complete). This level is as far as co-op goes for now.");
        Copy(second, secondSize, g.role == "host"
             ? "No automatic restart: close the game. Your progress is saved at the exit; Continue alone without multiplayer."
             : "No automatic restart: close the game. In co-op only the host's game saves.");
        break;
    default:
        shown = false;
        break;
    }
    if (!shown && g_early.valid)
    {
        const auto& r = g_early.record;
        if (!m.admittedOnce)
        {
            _snprintf_s(first, firstSize, _TRUNCATE, "Restarted after %s (attempt %u/%u). Reconnecting to the other player...",
                        model::ReasonWords(r.reason), r.attempt, g.settings.cap);
            Copy(second, secondSize, now - g_early.attachedAt > kReconnectHintMs
                 ? "Still waiting. If the other game did not restart, both close the game and start again."
                 : "Both games load the checkpoint together again.");
            shown = true;
        }
        else if (now - m.admittedAt < kReconnectedNoteMs)
        {
            _snprintf_s(first, firstSize, _TRUNCATE, "Reconnected after %s (attempt %u/%u).", model::ReasonWords(r.reason),
                        r.attempt, g.settings.cap);
            shown = true;
        }
    }
    ReleaseSRWLockShared(&g_lock);
    return shown;
}

bool Pending()
{
    AcquireSRWLockShared(&g_lock);
    const auto phase = g.machine.phase;
    ReleaseSRWLockShared(&g_lock);
    return phase == model::Phase::Scheduled || phase == model::Phase::WaitingForSave;
}
const char* RecordedRole() { return g_early.valid ? g_early.record.role.c_str() : ""; }
bool Relaunched() { return g_early.valid; }
bool SuppressConnectLobby() { return g_early.valid; }

} // namespace aimp::relaunch
