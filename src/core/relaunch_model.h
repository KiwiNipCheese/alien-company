#pragma once
// Pure logic behind the automatic coordinated relaunch (core/relaunch.cpp).
//
// A connected session that reached gameplay and then ended with "restart
// required" (a death, a lost peer, a failed channel) cannot start a second
// load cycle in-process. Instead each game process relaunches itself: the
// child gets the same exe, working directory and command line (minus Steam's
// one-shot "+connect_lobby <id>"), the inherited environment plus one
// AIMP_RELAUNCH record, and reconnects to the remembered partner.
//
// Everything here is standard C++ only, so tools/test_relaunch.cpp covers it
// without a game process: command-line stripping, the environment record, the
// relaunch cap, the peer/mode override precedence, the environment block, and
// the state machine that decides when relaunching is safe.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <string>
#include <vector>

namespace aimp::relaunch_model {

constexpr const char* kEnvName = "AIMP_RELAUNCH";
constexpr unsigned kRecordVersion = 1;
constexpr uint32_t kSteamAppId = 214490;
constexpr size_t kMaxRecordChars = 1000;
constexpr size_t kMaxHistory = 16;

// ---------------------------------------------------------------------------
// Command line
// ---------------------------------------------------------------------------
// Steam's "Join Game" starts the game with "+connect_lobby <lobby id>". That
// lobby belonged to the old host process and is gone; the relaunched game
// reconnects to the remembered peer directly. Removes every span the mod's own
// parser (net/steam_lobby.cpp ParseConnectLobbyFromCommandLine) would accept:
// "+connect_lobby" in any case, optional blanks, optional digits. Everything
// else, argv[0] and its quoting included, is kept byte for byte.
inline bool MatchesKeyAt(const std::wstring& text, size_t at)
{
    static const wchar_t key[] = L"+connect_lobby";
    const size_t length = sizeof(key) / sizeof(key[0]) - 1;
    if (at + length > text.size()) return false;
    for (size_t i = 0; i < length; ++i)
        if (std::towlower(text[at + i]) != key[i]) return false;
    return true;
}

inline std::wstring StripConnectLobby(const std::wstring& commandLine)
{
    static const size_t keyLength = 14;   // "+connect_lobby"
    std::wstring out;
    out.reserve(commandLine.size());
    for (size_t i = 0; i < commandLine.size();)
    {
        if (!MatchesKeyAt(commandLine, i)) { out.push_back(commandLine[i++]); continue; }
        size_t end = i + keyLength;
        size_t digits = end;
        while (digits < commandLine.size() && (commandLine[digits] == L' ' || commandLine[digits] == L'\t')) ++digits;
        size_t idEnd = digits;
        while (idEnd < commandLine.size() && commandLine[idEnd] >= L'0' && commandLine[idEnd] <= L'9') ++idEnd;
        end = idEnd > digits ? idEnd : end;   // blanks without an id stay
        // Drop the blank that separated the pair from the previous argument.
        while (!out.empty() && (out.back() == L' ' || out.back() == L'\t')) out.pop_back();
        if (out.empty())
            while (end < commandLine.size() && (commandLine[end] == L' ' || commandLine[end] == L'\t')) ++end;
        else if (end < commandLine.size() && commandLine[end] != L' ' && commandLine[end] != L'\t')
            out.push_back(L' ');
        i = end;
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'\t')) out.pop_back();
    return out;
}

inline bool ContainsConnectLobby(const std::wstring& commandLine)
{
    for (size_t i = 0; i < commandLine.size(); ++i)
        if (MatchesKeyAt(commandLine, i)) return true;
    return false;
}

// ---------------------------------------------------------------------------
// The record passed to the child in AIMP_RELAUNCH
// ---------------------------------------------------------------------------
// "v=1;pid=4242;attempt=2;history=1000,2000;role=client;transport=steam;
//  peer=76561198000000001;reason=death". history holds the GetTickCount64 of
// every automatic relaunch inside the cap window, oldest first, this one
// included (system uptime: the same clock in parent and child).
struct Record
{
    uint32_t parentPid = 0;
    unsigned attempt = 0;
    std::vector<uint64_t> history;
    std::string role;        // "host" | "client"
    std::string transport;   // "steam" | "udp"
    uint64_t peer = 0;       // the partner admitted in the ended session
    std::string reason;      // "death" | "connection_lost" | ... ([a-z0-9_])
};

inline bool Token(const std::string& value)
{
    if (value.empty() || value.size() > 48) return false;
    for (char c : value)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
    return true;
}

inline bool ParseU64(const std::string& text, uint64_t& out)
{
    if (text.empty() || text.size() > 20) return false;
    uint64_t value = 0;
    for (char c : text)
    {
        if (c < '0' || c > '9') return false;
        const uint64_t digit = static_cast<uint64_t>(c - '0');
        if (value > (UINT64_MAX - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out = value;
    return true;
}

inline std::string Encode(const Record& r)
{
    std::string out = "v=" + std::to_string(kRecordVersion) + ";pid=" + std::to_string(r.parentPid) +
                      ";attempt=" + std::to_string(r.attempt) + ";history=";
    for (size_t i = 0; i < r.history.size(); ++i)
        out += (i ? "," : "") + std::to_string(r.history[i]);
    out += ";role=" + r.role + ";transport=" + r.transport + ";peer=" + std::to_string(r.peer) + ";reason=" + r.reason;
    return out;
}

// Strict: a record that does not parse completely is ignored as a whole, so
// a stray or truncated variable can never apply half an override.
inline bool Decode(const std::string& text, Record& out)
{
    if (text.empty() || text.size() > kMaxRecordChars) return false;
    Record r;
    bool version = false, pid = false, attempt = false, history = false, role = false, transport = false, peer = false, reason = false;
    size_t at = 0;
    while (at <= text.size())
    {
        size_t end = text.find(';', at);
        if (end == std::string::npos) end = text.size();
        const std::string field = text.substr(at, end - at);
        const size_t eq = field.find('=');
        if (eq == std::string::npos || !eq) return false;
        const std::string key = field.substr(0, eq), value = field.substr(eq + 1);
        uint64_t number = 0;
        if (key == "v") { if (!ParseU64(value, number) || number != kRecordVersion || version) return false; version = true; }
        else if (key == "pid") { if (!ParseU64(value, number) || !number || number > 0xFFFFFFFFull || pid) return false; r.parentPid = static_cast<uint32_t>(number); pid = true; }
        else if (key == "attempt") { if (!ParseU64(value, number) || !number || number > kMaxHistory || attempt) return false; r.attempt = static_cast<unsigned>(number); attempt = true; }
        else if (key == "history")
        {
            if (history) return false;
            size_t from = 0;
            while (from <= value.size())
            {
                size_t comma = value.find(',', from);
                if (comma == std::string::npos) comma = value.size();
                uint64_t tick = 0;
                if (!ParseU64(value.substr(from, comma - from), tick) || !tick) return false;
                if (!r.history.empty() && tick < r.history.back()) return false;
                r.history.push_back(tick);
                if (r.history.size() > kMaxHistory) return false;
                from = comma + 1;
            }
            history = true;
        }
        else if (key == "role") { if ((value != "host" && value != "client") || role) return false; r.role = value; role = true; }
        else if (key == "transport") { if ((value != "steam" && value != "udp") || transport) return false; r.transport = value; transport = true; }
        else if (key == "peer") { if (!ParseU64(value, number) || peer) return false; r.peer = number; peer = true; }
        else if (key == "reason") { if (!Token(value) || reason) return false; r.reason = value; reason = true; }
        // Unknown keys are tolerated: a newer parent may say more.
        at = end + 1;
    }
    if (!(version && pid && attempt && history && role && transport && peer && reason)) return false;
    if (r.history.size() != r.attempt) return false;
    out = r;
    return true;
}

// ---------------------------------------------------------------------------
// Cap: at most `cap` automatic relaunches inside a sliding window
// ---------------------------------------------------------------------------
inline std::vector<uint64_t> Prune(const std::vector<uint64_t>& history, uint64_t now, uint64_t windowMs)
{
    std::vector<uint64_t> kept;
    for (uint64_t at : history)
        if (at <= now && now - at < windowMs) kept.push_back(at);
    if (kept.size() > kMaxHistory) kept.erase(kept.begin(), kept.end() - kMaxHistory);
    return kept;
}

inline bool CapReached(const std::vector<uint64_t>& history, uint64_t now, unsigned cap, uint64_t windowMs)
{
    return Prune(history, now, windowMs).size() >= cap;
}

// ---------------------------------------------------------------------------
// Override precedence at config load (child only)
// ---------------------------------------------------------------------------
// Same validity test as net/steam_lobby.cpp: universe Public, type Individual,
// instance Desktop, non-zero account. A synthetic UDP id never passes.
inline bool LooksLikeIndividualSteamId(uint64_t id)
{
    const uint32_t account = static_cast<uint32_t>(id & 0xFFFFFFFFull);
    const uint32_t instance = static_cast<uint32_t>((id >> 32) & 0xFFFFF);
    const uint32_t type = static_cast<uint32_t>((id >> 52) & 0xF);
    const uint32_t universe = static_cast<uint32_t>((id >> 56) & 0xFF);
    return account != 0 && instance == 1 && type == 1 && universe == 1;
}

struct Overrides
{
    uint64_t peerSteamId = 0;
    std::string mode;
    bool lobbyEnabled = false;
    bool peerChanged = false, modeChanged = false, lobbyChanged = false;
    const char* why = "not_relaunched";
};

// The remembered peer reconnects a relaunched child on the Steam transport
// without a lobby: it becomes peer_steamid (and wins over an INI value, which
// cannot describe the session that just ended better than its own admission).
// The role keeps the child on the same side: a client never creates a lobby of
// its own (it would elect itself host); a host keeps its INI lobby so a friend
// can still click Join Game. UDP peers are static (udp_peer): nothing changes.
inline Overrides ChooseOverrides(uint64_t iniPeer, const std::string& iniMode, bool iniLobby,
                                 const std::string& iniTransport, const Record* record)
{
    Overrides o;
    o.peerSteamId = iniPeer;
    o.mode = iniMode;
    o.lobbyEnabled = iniLobby;
    if (!record) return o;
    if (iniTransport != "steam") { o.why = "udp_transport_static_peers"; return o; }
    if (record->transport != "steam") { o.why = "record_transport_mismatch"; return o; }
    if (!LooksLikeIndividualSteamId(record->peer)) { o.why = "record_peer_not_a_steam_id"; return o; }
    o.peerChanged = iniPeer != record->peer;
    o.peerSteamId = record->peer;
    o.why = iniPeer && iniPeer != record->peer ? "relaunch_peer_overrides_ini_peer" : "relaunch_peer";
    if (record->role == "client")
    {
        o.modeChanged = iniMode != "client";
        o.mode = "client";
        o.lobbyChanged = iniLobby;
        o.lobbyEnabled = false;
    }
    else if (record->role == "host")
    {
        o.modeChanged = iniMode != "host";
        o.mode = "host";
    }
    return o;
}

// ---------------------------------------------------------------------------
// Environment block for CreateProcessW (CREATE_UNICODE_ENVIRONMENT)
// ---------------------------------------------------------------------------
inline std::wstring EnvName(const std::wstring& entry)
{
    // "=C:=C:\dir" (per-drive current directory) keeps its leading '='.
    const size_t eq = entry.find(L'=', 1);
    return eq == std::wstring::npos ? entry : entry.substr(0, eq);
}

inline std::wstring Upper(std::wstring text)
{
    for (auto& c : text) c = static_cast<wchar_t>(std::towupper(c));
    return text;
}

// Inherited entries, AIMP_RELAUNCH replaced by `record`, SteamAppId and
// SteamGameId set to the game's app id when missing (SteamAPI_Init needs the
// id; the real install has no steam_appid.txt). Sorted by name, case-blind,
// as CreateProcess documents for an environment block.
inline std::vector<std::wstring> BuildEnvironment(const std::vector<std::wstring>& inherited, const std::wstring& record,
                                                  std::vector<std::string>* notes = nullptr)
{
    std::vector<std::wstring> out;
    bool appId = false, gameId = false;
    const std::wstring app = std::to_wstring(kSteamAppId);
    for (const auto& entry : inherited)
    {
        if (entry.empty()) continue;
        const std::wstring name = Upper(EnvName(entry));
        if (name == L"AIMP_RELAUNCH") continue;
        if (name == L"STEAMAPPID")
        {
            appId = true;
            if (entry.substr(entry.find(L'=', 1) + 1) != app)
            {
                if (notes) notes->push_back("SteamAppId replaced");
                out.push_back(L"SteamAppId=" + app);
                continue;
            }
        }
        if (name == L"STEAMGAMEID") gameId = true;
        // Duplicates (case-blind) collapse to the first, as Windows resolves them.
        if (std::any_of(out.begin(), out.end(), [&](const std::wstring& kept) { return Upper(EnvName(kept)) == name; }))
            continue;
        out.push_back(entry);
    }
    if (!appId) { out.push_back(L"SteamAppId=" + app); if (notes) notes->push_back("SteamAppId added"); }
    if (!gameId) { out.push_back(L"SteamGameId=" + app); if (notes) notes->push_back("SteamGameId added"); }
    out.push_back(std::wstring(L"AIMP_RELAUNCH=") + record);
    std::stable_sort(out.begin(), out.end(), [](const std::wstring& a, const std::wstring& b) {
        return Upper(EnvName(a)) < Upper(EnvName(b));
    });
    return out;
}

inline std::wstring EnvironmentBlock(const std::vector<std::wstring>& entries)
{
    std::wstring block;
    for (const auto& entry : entries) { block += entry; block.push_back(L'\0'); }
    block.push_back(L'\0');
    if (entries.empty()) block.push_back(L'\0');
    return block;
}

// ---------------------------------------------------------------------------
// When to relaunch
// ---------------------------------------------------------------------------
enum class Phase : uint8_t
{
    Idle,            // no gameplay admission yet in this process
    Armed,           // admitted once; watching for a terminal session
    Scheduled,       // terminal; grace so the final outcome exchange drains and the death is visible
    WaitingForSave,  // grace over; a Steam Cloud write (or the save manager) is still busy
    Launching,       // the caller creates the child now
    Launched,        // child created; this process ends itself
    Capped,          // too many automatic relaunches inside the window
    Cancelled,       // multiplayer was stopped on purpose (F10 / multiplayer-stop)
    Disabled,        // [net] auto_relaunch = 0
    Failed,          // the child could not be created
    Concluded,       // the session ended on purpose (level exit, either side): never relaunch
};

inline const char* PhaseName(Phase p)
{
    switch (p)
    {
    case Phase::Idle: return "idle";
    case Phase::Armed: return "armed";
    case Phase::Scheduled: return "scheduled";
    case Phase::WaitingForSave: return "waiting_for_save";
    case Phase::Launching: return "launching";
    case Phase::Launched: return "launched";
    case Phase::Capped: return "capped";
    case Phase::Cancelled: return "cancelled";
    case Phase::Disabled: return "disabled";
    case Phase::Failed: return "failed";
    case Phase::Concluded: return "concluded";
    }
    return "unknown";
}

struct Settings
{
    bool enabled = true;
    uint32_t delayMs = 6000;          // terminal -> relaunch
    unsigned cap = 3;                 // relaunches allowed inside windowMs
    uint64_t windowMs = 600000;
    uint32_t managerWaitMs = 20000;   // the save manager may be busy with a load; never longer than this
    uint32_t quietMs = 2000;          // after the last Cloud write returned (multi-file saves)
    uint32_t remoteRestartMs = 15000; // a retired remote player that never turns into a terminal barrier
};

struct Observation
{
    uint64_t now = 0;
    bool alpha = true;            // [net] multiplayer_alpha still on; F10 / multiplayer-stop clear it
    bool admitted = false;        // gameplay admitted right now
    bool terminal = false;        // admission failed, or the load barrier requires a restart
    bool remoteRestart = false;   // the native remote player requires a process restart
    bool death = false;           // a player died in this session
    // This game hosts. It is never restarted, whatever ended the session and whether its own player lives (its player may have died while the friend was away). It goes on playing, a
    // dead player in its last save (game/spectate.h), and its friend joins again.
    bool hosts = false;
    // The session ended on purpose and both games know it (load Conclude: a
    // level exit). Relaunching would replay the exit: the newest save is the
    // level-exit checkpoint, whose restore fires the same SwitchLevel again.
    bool concluded = false;
    unsigned writesInFlight = 0;  // Steam Cloud writes inside the original call, or open write streams
    uint64_t lastWriteAt = 0;     // when the last pass-through write returned (0 = none)
    bool managerBusy = false;     // the game's save manager has a request in flight
};

enum class Wait : uint8_t { None, Write, Quiet, Manager };

inline const char* WaitName(Wait w)
{
    switch (w)
    {
    case Wait::None: return "none";
    case Wait::Write: return "cloud_write_in_flight";
    case Wait::Quiet: return "cloud_write_just_finished";
    case Wait::Manager: return "save_manager_busy";
    }
    return "unknown";
}

struct Machine
{
    Phase phase = Phase::Idle;
    bool admittedOnce = false, deathSeen = false, terminalSeen = false, concludedSeen = false;
    uint64_t admittedAt = 0, deathAt = 0, remoteRestartSince = 0, terminalAt = 0, dueAt = 0, waitSince = 0;
    std::vector<uint64_t> history;   // inherited from AIMP_RELAUNCH
    unsigned attempt = 0;            // the attempt this relaunch is (or would have been)
    Wait waiting = Wait::None;

    // Returns true exactly once: the caller must create the child now.
    bool Step(const Settings& s, const Observation& o)
    {
        if (o.admitted && !admittedOnce) { admittedOnce = true; admittedAt = o.now; }
        if (o.death && !deathSeen) { deathSeen = true; deathAt = o.now; }
        remoteRestartSince = o.remoteRestart ? (remoteRestartSince ? remoteRestartSince : o.now) : 0;
        const bool terminal = !o.hosts && (o.terminal || (remoteRestartSince && o.now - remoteRestartSince >= s.remoteRestartMs));
        if (o.hosts && (phase == Phase::Scheduled || phase == Phase::WaitingForSave)) { phase = Phase::Armed; terminalSeen = deathSeen = false; waiting = Wait::None; }
        if (terminal && !terminalSeen) { terminalSeen = true; terminalAt = o.now; }

        if (o.concluded && !concludedSeen) concludedSeen = true;

        if (phase == Phase::Launching || phase == Phase::Launched || phase == Phase::Capped ||
            phase == Phase::Cancelled || phase == Phase::Failed || phase == Phase::Concluded)
            return false;
        // Before anything else, a deliberate end is final, also with relaunch
        // disabled in the INI and also while a relaunch is merely scheduled.
        if (concludedSeen) { phase = Phase::Concluded; waiting = Wait::None; return false; }
        if (!s.enabled) { phase = Phase::Disabled; return false; }
        if (phase == Phase::Disabled) phase = Phase::Idle;   // re-enabled by an INI reload
        if (phase == Phase::Idle)
        {
            if (!admittedOnce) return false;   // bad build, wrong save, absent peer: never loop
            phase = Phase::Armed;
        }
        if (!o.alpha) { phase = Phase::Cancelled; return false; }   // stopped on purpose
        if (phase == Phase::Armed)
        {
            if (!terminal) return false;
            history = Prune(history, o.now, s.windowMs);
            if (history.size() >= s.cap) { attempt = static_cast<unsigned>(history.size()); phase = Phase::Capped; return false; }
            attempt = static_cast<unsigned>(history.size()) + 1;
            dueAt = o.now + s.delayMs;
            phase = Phase::Scheduled;
        }
        if (phase == Phase::Scheduled)
        {
            if (o.now < dueAt) return false;
            phase = Phase::WaitingForSave;
            waitSince = o.now;
        }
        if (phase == Phase::WaitingForSave)
        {
            // Never end the process inside a Cloud write, nor right after one
            // (a save writes several files); the save manager gets a bounded
            // wait because it is also busy while the game LOADS a checkpoint.
            if (o.writesInFlight) { waiting = Wait::Write; return false; }
            if (o.lastWriteAt && o.lastWriteAt <= o.now && o.now - o.lastWriteAt < s.quietMs) { waiting = Wait::Quiet; return false; }
            if (o.managerBusy && o.now - waitSince < s.managerWaitMs) { waiting = Wait::Manager; return false; }
            waiting = Wait::None;
            phase = Phase::Launching;
            return true;
        }
        return false;
    }

    // History handed to the child: the pruned inherited relaunches plus this one.
    std::vector<uint64_t> ChildHistory(uint64_t now, uint64_t windowMs) const
    {
        auto next = Prune(history, now, windowMs);
        next.push_back(now);
        return next;
    }
};

// ---------------------------------------------------------------------------
// Words for people
// ---------------------------------------------------------------------------
// Load barrier / admission state -> record reason token.
inline std::string ReasonToken(bool death, const char* loadState, const char* admissionState)
{
    if (death) return "death";
    const std::string load = loadState ? loadState : "", admission = admissionState ? admissionState : "";
    const auto has = [&](const char* needle) {
        return load.find(needle) != std::string::npos || admission.find(needle) != std::string::npos;
    };
    if (has("level_exit") || has("peer_concluded")) return "level_exit";
    if (has("peer_timeout") || has("peer_left") || has("authority_or_peer_lost") || has("peer_lost"))
        return "connection_lost";
    if (has("peer_aborted") || has("peer_load_barrier_retired")) return "partner_session_ended";
    return "error";
}

inline const char* ReasonWords(const std::string& token)
{
    if (token == "death") return "a death";
    if (token == "level_exit") return "a level exit";
    if (token == "connection_lost") return "a lost connection";
    if (token == "partner_session_ended") return "the other game's session ending";
    return "an error";
}

// "Session ended (death)."
inline const char* ReasonShort(const std::string& token)
{
    if (token == "death") return "death";
    if (token == "level_exit") return "level exit";
    if (token == "connection_lost") return "connection lost";
    if (token == "partner_session_ended") return "the other game stopped";
    return "error";
}

} // namespace aimp::relaunch_model
