// Automatic relaunch after a death (core/relaunch_model.h): command line,
// AIMP_RELAUNCH record, cap, override precedence, environment block and the
// when-to-relaunch state machine. Pure logic; no process is created.
#include "core/relaunch_model.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace m = aimp::relaunch_model;

namespace {
constexpr uint64_t kFriend = 76561198000000001ull;   // universe 1, individual, desktop instance
constexpr uint64_t kOther  = 76561198000000002ull;
constexpr uint64_t kUdpPeer = 0xA1F07F00000169EFull; // synthetic 127.0.0.1:27151

void CommandLine()
{
    using std::wstring;
    assert(m::StripConnectLobby(L"\"E:\\Steam Library\\Alien Isolation\\AI.exe\" +connect_lobby 109775241234567890") ==
           L"\"E:\\Steam Library\\Alien Isolation\\AI.exe\"");
    assert(m::StripConnectLobby(L"AI.exe -windowed +CONNECT_LOBBY  1 -nointro") == L"AI.exe -windowed -nointro");
    assert(m::StripConnectLobby(L"AI.exe +connect_lobby") == L"AI.exe");                 // no id
    assert(m::StripConnectLobby(L"AI.exe +connect_lobby\t42") == L"AI.exe");
    assert(m::StripConnectLobby(L"AI.exe +connect_lobby 1 +connect_lobby 2 -x") == L"AI.exe -x");
    assert(m::StripConnectLobby(L"AI.exe +connect_lobby123-x") == L"AI.exe -x");        // the mod's parser takes this too
    assert(m::StripConnectLobby(L"AI.exe") == L"AI.exe");
    assert(m::StripConnectLobby(L"\"C:\\a b\\AI.exe\" -dx11") == L"\"C:\\a b\\AI.exe\" -dx11");
    assert(m::StripConnectLobby(L"+connect_lobby 5 AI.exe") == L"AI.exe");              // never a leading blank
    assert(m::StripConnectLobby(L"") == L"");
    // Nothing the mod's own parser would accept survives.
    for (const wstring line : {L"AI.exe +connect_lobby 9", L"x +Connect_Lobby 1 y", L"\"+connect_lobby 3\""})
        assert(!m::ContainsConnectLobby(m::StripConnectLobby(line)));
    assert(m::ContainsConnectLobby(L"a +connect_LOBBY 1") && !m::ContainsConnectLobby(L"a +connect lobby"));
}

void Record()
{
    m::Record r;
    r.parentPid = 4242; r.attempt = 2; r.history = {1000, 2000}; r.role = "client"; r.transport = "steam";
    r.peer = kFriend; r.reason = "death";
    const std::string text = m::Encode(r);
    assert(text == "v=1;pid=4242;attempt=2;history=1000,2000;role=client;transport=steam;peer=76561198000000001;reason=death");
    m::Record back;
    assert(m::Decode(text, back));
    assert(back.parentPid == 4242 && back.attempt == 2 && back.history == r.history && back.role == "client" &&
           back.transport == "steam" && back.peer == kFriend && back.reason == "death");
    assert(m::Decode(text + ";future=1", back));            // a newer parent may say more
    // Strict: anything malformed is ignored as a whole.
    const char* bad[] = {
        "", "v=2;pid=1;attempt=1;history=5;role=host;transport=udp;peer=0;reason=death",
        "v=1;pid=0;attempt=1;history=5;role=host;transport=udp;peer=0;reason=death",
        "v=1;pid=1;attempt=2;history=5;role=host;transport=udp;peer=0;reason=death",        // attempt != history
        "v=1;pid=1;attempt=1;history=5;role=boss;transport=udp;peer=0;reason=death",
        "v=1;pid=1;attempt=1;history=5;role=host;transport=tcp;peer=0;reason=death",
        "v=1;pid=1;attempt=1;history=5;role=host;transport=udp;peer=x;reason=death",
        "v=1;pid=1;attempt=1;history=5;role=host;transport=udp;peer=0;reason=Death!",
        "v=1;pid=1;attempt=2;history=9,5;role=host;transport=udp;peer=0;reason=death",      // out of order
        "v=1;pid=1;attempt=1;history=5;role=host;transport=udp;peer=0",                    // missing key
        "v=1;pid=1;pid=2;attempt=1;history=5;role=host;transport=udp;peer=0;reason=death", // duplicate key
        "v=1;pid=1;attempt=1;history=5;role=host;transport=udp;peer=0;reason=death;",      // empty field
        "v=1;pid=99999999999;attempt=1;history=5;role=host;transport=udp;peer=0;reason=death",
        "v=1;pid=1;attempt=1;history=;role=host;transport=udp;peer=0;reason=death",
    };
    for (const char* line : bad) { m::Record ignored; assert(!m::Decode(line, ignored)); }
    assert(!m::Decode(std::string(m::kMaxRecordChars + 1, 'a'), back));
}

void Cap()
{
    const uint64_t window = 600000;
    assert(m::Prune({1000, 2000, 700000}, 700000, window) == (std::vector<uint64_t>{700000}));
    assert(m::Prune({100001, 600000}, 700000, window) == (std::vector<uint64_t>{100001, 600000}));
    assert(m::Prune({800000}, 700000, window).empty());                  // never from the future
    assert(!m::CapReached({}, 5000, 3, window));
    assert(!m::CapReached({1000, 2000}, 5000, 3, window));
    assert(m::CapReached({1000, 2000, 3000}, 5000, 3, window));
    assert(!m::CapReached({1000, 2000, 3000}, 603500, 3, window));     // the first two left the window
}

void Overrides()
{
    m::Record client; client.parentPid = 1; client.attempt = 1; client.history = {1}; client.role = "client";
    client.transport = "steam"; client.peer = kFriend; client.reason = "death";
    // Not relaunched: the INI stands.
    auto o = m::ChooseOverrides(kOther, "client", false, "steam", nullptr);
    assert(o.peerSteamId == kOther && o.mode == "client" && !o.peerChanged && !std::strcmp(o.why, "not_relaunched"));
    // A relaunched Steam client reconnects to the remembered host, never with a lobby of its own.
    o = m::ChooseOverrides(0, "client", false, "steam", &client);
    assert(o.peerSteamId == kFriend && o.peerChanged && o.mode == "client" && !o.lobbyEnabled && !std::strcmp(o.why, "relaunch_peer"));
    o = m::ChooseOverrides(kOther, "off", true, "steam", &client);   // Join Game used to turn networking on
    assert(o.peerSteamId == kFriend && o.mode == "client" && o.modeChanged && !o.lobbyEnabled && o.lobbyChanged &&
           !std::strcmp(o.why, "relaunch_peer_overrides_ini_peer"));
    // A relaunched host keeps its lobby (a friend may still click Join Game) and adds the remembered client.
    auto host = client; host.role = "host";
    o = m::ChooseOverrides(0, "host", true, "steam", &host);
    assert(o.peerSteamId == kFriend && o.mode == "host" && o.lobbyEnabled && !o.modeChanged && !o.lobbyChanged);
    // UDP peers are static (udp_peer); a synthetic id is never a Steam peer.
    o = m::ChooseOverrides(0, "client", false, "udp", &client);
    assert(!o.peerSteamId && !o.peerChanged && !std::strcmp(o.why, "udp_transport_static_peers"));
    auto udp = client; udp.transport = "udp"; udp.peer = kUdpPeer;
    o = m::ChooseOverrides(0, "client", false, "steam", &udp);
    assert(!o.peerSteamId && !std::strcmp(o.why, "record_transport_mismatch"));
    auto garbage = client; garbage.peer = kUdpPeer;
    o = m::ChooseOverrides(0, "client", false, "steam", &garbage);
    assert(!o.peerSteamId && !std::strcmp(o.why, "record_peer_not_a_steam_id"));
    assert(m::LooksLikeIndividualSteamId(kFriend) && !m::LooksLikeIndividualSteamId(0) && !m::LooksLikeIndividualSteamId(kUdpPeer));
}

void Environment()
{
    const std::vector<std::wstring> inherited = {L"=C:=C:\\Games", L"Path=C:\\Windows", L"SteamAppId=214490",
        L"steamgameid=214490", L"AIMP_TWIN=client", L"AIMP_RELAUNCH=v=1;old", L"PATH=dup", L"zeta=1"};
    std::vector<std::string> notes;
    const auto env = m::BuildEnvironment(inherited, L"v=1;new", &notes);
    const std::vector<std::wstring> want = {L"=C:=C:\\Games", L"AIMP_RELAUNCH=v=1;new", L"AIMP_TWIN=client",
        L"Path=C:\\Windows", L"SteamAppId=214490", L"steamgameid=214490", L"zeta=1"};
    assert(env == want && notes.empty());
    // Started outside Steam: the app id the game's SteamAPI_Init needs is added.
    notes.clear();
    const auto bare = m::BuildEnvironment({L"Path=x", L"SteamAppId=999"}, L"r", &notes);
    assert((bare == std::vector<std::wstring>{L"AIMP_RELAUNCH=r", L"Path=x", L"SteamAppId=214490", L"SteamGameId=214490"}));
    assert(notes.size() == 2);
    const auto block = m::EnvironmentBlock({L"A=1", L"B=2"});
    assert(block == std::wstring(L"A=1\0B=2\0\0", 9));
    assert(m::EnvironmentBlock({}) == std::wstring(L"\0\0", 2));
}

m::Observation At(uint64_t now) { m::Observation o; o.now = now; return o; }

void NeverBeforeAdmission()
{
    m::Settings s;
    m::Machine machine;
    auto o = At(1000); o.terminal = true;      // bad build, wrong save, peer never came
    for (uint64_t t = 1000; t < 100000; t += 500) { o.now = t; assert(!machine.Step(s, o)); }
    assert(machine.phase == m::Phase::Idle && machine.terminalSeen);
}

void DeathRelaunchesAfterGrace()
{
    m::Settings s;   // 6 s grace, 3 per 10 minutes
    m::Machine machine;
    machine.history = {10};                    // one earlier relaunch, long ago
    auto o = At(1000); o.admitted = true;
    assert(!machine.Step(s, o) && machine.phase == m::Phase::Armed);
    o = At(50000); o.death = true;             // the terminal health exchange drains first
    assert(!machine.Step(s, o) && machine.phase == m::Phase::Armed && machine.deathSeen);
    o = At(54000); o.death = true; o.terminal = true;
    assert(!machine.Step(s, o) && machine.phase == m::Phase::Scheduled && machine.attempt == 2);
    assert(machine.dueAt == 60000);
    o.now = 59999; assert(!machine.Step(s, o));
    o.now = 60000; assert(machine.Step(s, o) && machine.phase == m::Phase::Launching);
    o.now = 60001; assert(!machine.Step(s, o));            // exactly once
    assert((machine.ChildHistory(60000, s.windowMs) == std::vector<uint64_t>{10, 60000}));
    // 10 is older than the window at 700000: the child would be attempt 1 again.
    assert((machine.ChildHistory(700000, s.windowMs) == std::vector<uint64_t>{700000}));
}

// Whatever a session or a player of it comes to, alone or together: the game that hosts is never started again.
void HostNeverRelaunches()
{
    m::Settings s;
    for (unsigned bits = 0; bits < 64; ++bits)
    {
        m::Machine host, client;
        auto o = At(1000); o.admitted = true; o.hosts = true; host.Step(s, o); o.hosts = false; client.Step(s, o);
        bool relaunched = false;
        for (uint64_t t = 2000; t < 200000; t += 500)
        {
            o = At(t); o.terminal = bits & 1; o.remoteRestart = bits & 2; o.death = bits & 4; o.concluded = bits & 8;
            o.managerBusy = bits & 16; o.admitted = bits & 32;
            o.hosts = true; assert(!host.Step(s, o) && host.phase != m::Phase::Scheduled && host.phase != m::Phase::WaitingForSave && host.phase != m::Phase::Launching);
            o.hosts = false; relaunched |= client.Step(s, o);
        }
        assert(relaunched == ((bits & 3) && !(bits & 8)));     // the friend's game still comes back by itself
    }
}

void NeverInsideASave()
{
    m::Settings s;
    m::Machine machine;
    auto o = At(1000); o.admitted = true; machine.Step(s, o);
    o = At(2000); o.terminal = true; machine.Step(s, o);
    o.now = 8000; o.writesInFlight = 1;                    // host autosave inside FileWrite
    assert(!machine.Step(s, o) && machine.phase == m::Phase::WaitingForSave && machine.waiting == m::Wait::Write);
    for (uint64_t t = 8000; t < 400000; t += 1000) { o.now = t; assert(!machine.Step(s, o)); }   // never, however long
    o.writesInFlight = 0; o.lastWriteAt = 400500; o.now = 401000;   // a multi-file save: quiet period first
    assert(!machine.Step(s, o) && machine.waiting == m::Wait::Quiet);
    o.now = 402499; assert(!machine.Step(s, o));
    o.now = 402500; assert(machine.Step(s, o));
}

void SaveManagerGetsABoundedWait()
{
    m::Settings s;
    m::Machine machine;
    auto o = At(1000); o.admitted = true; machine.Step(s, o);
    o = At(2000); o.terminal = true; machine.Step(s, o);
    o.now = 8000; o.managerBusy = true;                     // also busy while the game LOADS a checkpoint
    assert(!machine.Step(s, o) && machine.waiting == m::Wait::Manager);
    o.now = 27999; assert(!machine.Step(s, o));
    o.now = 28000; assert(machine.Step(s, o));             // 20 s later the bounded wait ends
    m::Machine idle;                                        // and an idle manager never delays
    o = At(1000); o.admitted = true; idle.Step(s, o);
    o = At(2000); o.terminal = true; idle.Step(s, o);
    o.now = 8000; assert(idle.Step(s, o));
}

void CapAndCancelAndDisable()
{
    m::Settings s;
    m::Machine capped;
    capped.history = {100000, 200000, 300000};
    auto o = At(310000); o.admitted = true; capped.Step(s, o);
    o.now = 320000; o.terminal = true;
    assert(!capped.Step(s, o) && capped.phase == m::Phase::Capped && capped.attempt == 3);
    o.now = 999999; assert(!capped.Step(s, o) && capped.phase == m::Phase::Capped);   // stays capped in this process

    m::Machine stopped;                                     // F10 / multiplayer-stop while healthy
    o = At(1000); o.admitted = true; stopped.Step(s, o);
    o = At(2000); o.alpha = false; stopped.Step(s, o);
    o = At(3000); o.alpha = false; o.terminal = true;       // the peer then times out
    assert(!stopped.Step(s, o) && stopped.phase == m::Phase::Cancelled);

    m::Machine late;                                        // F10 during the grace cancels it
    o = At(1000); o.admitted = true; late.Step(s, o);
    o = At(2000); o.terminal = true; late.Step(s, o);
    assert(late.phase == m::Phase::Scheduled);
    o.now = 4000; o.alpha = false; assert(!late.Step(s, o) && late.phase == m::Phase::Cancelled);
    o.now = 99999; o.alpha = true; assert(!late.Step(s, o) && late.phase == m::Phase::Cancelled);

    m::Settings off; off.enabled = false;
    m::Machine disabled;
    o = At(1000); o.admitted = true; disabled.Step(off, o);
    o = At(2000); o.terminal = true;
    for (uint64_t t = 2000; t < 60000; t += 1000) { o.now = t; assert(!disabled.Step(off, o)); }
    assert(disabled.phase == m::Phase::Disabled);
    o.now = 61000; disabled.Step(s, o);                     // an INI reload turned it back on
    assert(disabled.phase == m::Phase::Scheduled);
}

void RetiredRemotePlayerAloneEventuallyCounts()
{
    m::Settings s;
    m::Machine machine;
    auto o = At(1000); o.admitted = true; machine.Step(s, o);
    o = At(2000); o.remoteRestart = true;                   // retired remote player, barrier not (yet) failed
    assert(!machine.Step(s, o) && machine.phase == m::Phase::Armed);
    o.now = 16999; assert(!machine.Step(s, o) && machine.phase == m::Phase::Armed);
    o.now = 17000; assert(!machine.Step(s, o) && machine.phase == m::Phase::Scheduled);
}

// A level exit ends the session on purpose (load Conclude, both sides): never
// relaunch, not even when the session also looks terminal, a death happened, or
// a relaunch was already scheduled; with auto_relaunch=0 it still reads Concluded.
void LateRoleTakesTheRelaunchBack()
{
    m::Settings s;
    m::Machine scheduled;                                   // the role is known again before the grace is over (a misread moment)
    auto o = At(1000); o.admitted = true; scheduled.Step(s, o);
    o = At(2000); o.terminal = true; scheduled.Step(s, o); assert(scheduled.phase == m::Phase::Scheduled);
    o.now = 2500; o.hosts = true; assert(!scheduled.Step(s, o) && scheduled.phase == m::Phase::Armed);
    o.now = 60000; assert(!scheduled.Step(s, o));
}

void LevelExitNeverRelaunches()
{
    m::Settings s;
    m::Machine host;
    auto o = At(1000); o.admitted = true; host.Step(s, o);
    o = At(2000); o.terminal = true; o.concluded = true;
    for (uint64_t t = 2000; t < 120000; t += 500) { o.now = t; assert(!host.Step(s, o)); }
    assert(host.phase == m::Phase::Concluded && host.concludedSeen && host.terminalSeen);

    m::Machine scheduled;                                   // the peer's Conclude lands after the grace started
    o = At(1000); o.admitted = true; scheduled.Step(s, o);
    o = At(2000); o.terminal = true; scheduled.Step(s, o);
    assert(scheduled.phase == m::Phase::Scheduled);
    o.now = 3000; o.concluded = true; assert(!scheduled.Step(s, o) && scheduled.phase == m::Phase::Concluded);
    o.now = 9000; o.concluded = false; assert(!scheduled.Step(s, o) && scheduled.phase == m::Phase::Concluded);   // latched

    m::Settings off; off.enabled = false;
    m::Machine disabled;
    o = At(1000); o.admitted = true; disabled.Step(off, o);
    o = At(2000); o.terminal = true; o.concluded = true;
    assert(!disabled.Step(off, o) && disabled.phase == m::Phase::Concluded);

    m::Machine death;                                       // a concluded session that also saw a death
    o = At(1000); o.admitted = true; death.Step(s, o);
    o = At(2000); o.terminal = true; o.death = true; o.concluded = true;
    assert(!death.Step(s, o) && death.phase == m::Phase::Concluded);

    assert(m::ReasonToken(false, "level_exit_reached", "load_barrier_retired_restart_required") == "level_exit");
    assert(m::ReasonToken(false, "peer_concluded_session_no_relaunch", "") == "level_exit");
    assert(!std::strcmp(m::ReasonShort("level_exit"), "level exit") && !std::strcmp(m::ReasonWords("level_exit"), "a level exit"));
    assert(!std::strcmp(m::PhaseName(m::Phase::Concluded), "concluded"));
}

void Words()
{
    assert(m::ReasonToken(true, "peer_timeout_restart_required", "") == "death");
    assert(m::ReasonToken(false, "peer_timeout_restart_required", "") == "connection_lost");
    assert(m::ReasonToken(false, "process_restart_required", "load_barrier_retired_restart_required") == "error");
    assert(m::ReasonToken(false, "peer_aborted_restart_required", "") == "partner_session_ended");
    assert(m::ReasonToken(false, nullptr, nullptr) == "error");
    assert(!std::strcmp(m::ReasonShort("death"), "death") && !std::strcmp(m::ReasonWords("connection_lost"), "a lost connection"));
    for (int p = 0; p <= static_cast<int>(m::Phase::Concluded); ++p)
        assert(std::strcmp(m::PhaseName(static_cast<m::Phase>(p)), "unknown"));
}
} // namespace

int main()
{
    CommandLine();
    Record();
    Cap();
    Overrides();
    Environment();
    NeverBeforeAdmission();
    DeathRelaunchesAfterGrace();
    HostNeverRelaunches();    NeverInsideASave();
    SaveManagerGetsABoundedWait();
    CapAndCancelAndDisable();
    RetiredRemotePlayerAloneEventuallyCounts();
    LateRoleTakesTheRelaunchBack();
    LevelExitNeverRelaunches();
    Words();
    std::puts("relaunch: command line, record, cap, override precedence, environment, state machine, level-exit conclusion PASS");
    return 0;
}
