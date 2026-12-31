#include "core/console.h"

#include "core/config.h"
#include "core/log.h"
#include "core/relaunch.h"
#include "core/version.h"
#include "game/game_state.h"
#include "core/hotkeys.h"
#include "game/d3d11_hooks.h"
#include "game/intro_skip.h"
#include "net/session.h"
#include "net/steam_lobby.h"
#include "net/transport.h"
#include "net/load_channel.h"
#include "net/multiplayer_replay.h"
#include "net/door_channel.h"
#include "net/npc_position_channel.h"
#include "game/full_player_copy.h"
#include "game/npc_replica_native.h"
#include "game/session_guards.h"
#include "game/checkpoint_slot.h"

#include <windows.h>
#include <cstdarg>
#include <cstdio>

namespace aimp {
namespace {

constexpr WORD kDim    = FOREGROUND_INTENSITY;
constexpr WORD kNormal = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;

} // namespace

StatusConsole& StatusConsole::Get()
{
    static StatusConsole s;
    return s;
}

void StatusConsole::Init()
{
    if (m_handle) return;

    if (!AllocConsole())
    {
        // Already attached to one (e.g. launched from a terminal) is fine.
        if (GetLastError() != ERROR_ACCESS_DENIED)
            return;
    }
    SetConsoleTitleA("Alien: Isolation Multiplayer -- status");

    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == INVALID_HANDLE_VALUE || !out) return;

    // A fixed window with no cursor, so redrawing in place does not flicker
    // or leave a blinking caret in the middle of the panel.
    const SMALL_RECT window = {0, 0, 99, 27};
    const COORD size = {100, 28};
    SetConsoleWindowInfo(out, TRUE, &window);
    SetConsoleScreenBufferSize(out, size);
    SetConsoleWindowInfo(out, TRUE, &window);

    CONSOLE_CURSOR_INFO cursor = {1, FALSE};
    SetConsoleCursorInfo(out, &cursor);

    m_handle = out;
    m_width  = size.X;

    WriteLine(0, "  ALIEN: ISOLATION MULTIPLAYER");
    WriteLine(1, "  starting up ...");
}

void StatusConsole::WriteLine(int row, const char* fmt, ...)
{
    if (!m_handle) return;

    char text[256];
    va_list args;
    va_start(args, fmt);
    _vsnprintf_s(text, sizeof(text), _TRUNCATE, fmt, args);
    va_end(args);

    // Pad to the full width so shorter lines erase whatever was there before.
    char padded[256];
    _snprintf_s(padded, sizeof(padded), _TRUNCATE, "%-*.*s",
                m_width - 1, m_width - 1, text);

    const COORD at = {0, static_cast<SHORT>(row)};
    DWORD written = 0;
    WriteConsoleOutputCharacterA(static_cast<HANDLE>(m_handle), padded,
                                 static_cast<DWORD>(strlen(padded)), at, &written);
}

void StatusConsole::Update(double now)
{
    if (!m_handle) return;
    if (now < m_next) return;
    m_next = now + 0.2;                       // 5 Hz is plenty for reading

    const Config&   cfg   = Config::Get();
    Session&        sess  = Session::Get();
    SteamTransport& tp    = SteamTransport::Get();
    SteamLobby&     lobby = SteamLobby::Get();
    GameState&      gs    = GameState::Get();

    const PlayerPose local = gs.LocalPose();
    const auto remotes = gs.Remotes();
    const auto& peers  = tp.Peers();

    int row = 0;
    const bool udp = cfg.transport == "udp";
    WriteLine(row++, "  ALIEN: ISOLATION MULTIPLAYER %s    %s %s", AIMP_VERSION_STRING,
              udp ? "udp:" : "steam:", tp.Ready() ? "ready" : "waiting");
    WriteLine(row++, "  %s", "==================================================================");

    WriteLine(row++, "  you        %-18s  %llu", cfg.playerName.c_str(),
              static_cast<unsigned long long>(tp.SelfSteamId()));
    WriteLine(row++, "  lobby      %-18llu  %s",
              static_cast<unsigned long long>(lobby.LobbyId()),
              lobby.LobbyId() ? "(joinable by friends)" : "(none yet)");
    WriteLine(row++, "  camera     %s   pos %.1f %.1f %.1f   yaw %.0f",
              gs.CameraValid() ? "OK  " : "-- ",
              local.position.x, local.position.y, local.position.z,
              local.yaw * 57.2957795f);
    WriteLine(row++, "  traffic    sent %-8llu recv %-8llu   intro skipped: %d",
              static_cast<unsigned long long>(sess.PacketsSent()),
              static_cast<unsigned long long>(sess.PacketsRecv()),
              IntroSkipBlockCount());
    const auto load=LoadChannelRead();
    const auto replay=MultiplayerReplayRead();
    if(cfg.multiplayerAlpha||load.enabled||load.restartRequired||replay.pending||replay.recording||replay.preparing||replay.replaying||replay.cleaning||replay.failed){
        const auto player=FullPlayerRemoteGetSnapshot();const auto npc=NpcReplicaNativeRead();const auto doors=DoorChannelRead();
        WriteLine(row++, "  load       %s",load.state);
        if(replay.pending||replay.recording||replay.preparing||replay.replaying||replay.cleaning||replay.failed)
            WriteLine(row++, "  replay     %s",replay.state);
        WriteLine(row++, "  player     %s  actor %u  baseline %s  physical error %.3fm",
                  player.reason,player.actorId,player.baseline?"verified":"pending",player.error);
        WriteLine(row++, "  NPCs       %u/8 bound  %u AI owners  %u held  %u native errors",
                  npc.bound,npc.activeOwners,npc.held,npc.errors);
        if(NpcPositionChannelRead().failed)
            WriteLine(row++, "  NPC sync failed. Native cleanup requested; restart both game processes.");
        WriteLine(row++, "  doors      %u observed  %u pending  %u applied  host operates doors",
                  doors.observed,doors.pending,doors.applied);
        // Session guards (game/session_guards.h): say what a skipped save or a
        // refused level exit means, for a few seconds after it happened.
        const auto guards=SessionGuardsRead();const auto tick=GetTickCount64();
        if(guards.levelExitRefused&&tick-guards.lastRefusedAtMs<600000)
            WriteLine(row++, "  level exit to %s refused: co-op cannot change level yet%s",guards.lastLevel,
                      guards.levelExit==level_exit::Policy::EndSession?"; the session ended (no restart)":" (held)");
        else if(guards.clientSavesSkipped&&tick-guards.lastSkippedAtMs<15000)
            WriteLine(row++, "  save       not saved here: in co-op only the host's game saves (its terminal saves do)");
        if(load.nativeSavesSeen)
            WriteLine(row++, "  saves      %u native save(s) while playing; session kept (%s)",load.nativeSavesSeen,
                      checkpoint_slot::FileName(load.checkpointSlot));
        // After a death the game restarts itself and reconnects (core/relaunch.h).
        char relaunchFirst[160],relaunchSecond[160];
        if(relaunch::ConsoleText(relaunchFirst,sizeof(relaunchFirst),relaunchSecond,sizeof(relaunchSecond))){
            WriteLine(row++, "  %s",relaunchFirst);
            if(relaunchSecond[0])WriteLine(row++, "  %s",relaunchSecond);
        }else
        WriteLine(row++, "  %s",(load.restartRequired||player.restartRequired)?
                  "Restart both game processes before another multiplayer attempt.":
                  sess.GameplayReady()?"Native gameplay admission complete; multiplayer input is active.":
                  load.gameplayReady?"Checkpoint loaded; waiting for native player, NPC and peer readiness.":
                  "Gameplay replication waits for the matching checkpoint barrier.");
        WriteLine(row++, "  F10 requests native replication cleanup. Experimental TECH_COMMS candidate.");
    }else{
    WriteLine(row++, "  depth      %-28s dummy:%s ghost:%s",
              DepthModeName(), cfg.debugDummy ? "on " : "off",
              cfg.debugFakePeer ? "on" : "off");
    if (cfg.sceneInjectIndex >= 0)
        WriteLine(row++, "  inject     at RT change %-4d of %d this frame",
                  cfg.sceneInjectIndex, D3D11RenderTargetChangesLastFrame());
    else
        WriteLine(row++, "  inject     auto        (%d RT changes/frame)",
                  D3D11RenderTargetChangesLastFrame());
    WriteLine(row++, "  PgUp/PgDn step inject point  Home auto  F4 log one frame  F5 bonescan");
    WriteLine(row++, "  F6 scenepass  F7 reload  F8 depthmode  F9 occlude  F10 stop native  F11 ghost");
    WriteLine(row++, "");
    }

    WriteLine(row++, "  PEERS  %zu authorised / %zu replicating", peers.size(), remotes.size());
    WriteLine(row++, "  %s", "------------------------------------------------------------------");

    if (peers.empty() && udp)
        WriteLine(row++, "    nobody yet. UDP: waiting for a hello on port %d (udp_peer %s).",
                  cfg.udpPort, cfg.udpPeer.empty() ? "unset" : cfg.udpPeer.c_str());
    else if (peers.empty())
    {
        WriteLine(row++, "    nobody yet. Host: friends see 'Join Game' on you in Steam.");
        WriteLine(row++, "    Joiner: your game must be CLOSED when you click Join Game.");
    }

    for (size_t i = 0; i < peers.size() && row < 24; ++i)
    {
        const uint64_t id = peers[i];

        const RemotePlayer* rp = nullptr;
        for (const RemotePlayer& r : remotes)
            if (r.id == id) { rp = &r; break; }

        const SteamTransport::SessionInfo s = tp.QuerySessionState(id);

        WriteLine(row++, "    %llu  %s", static_cast<unsigned long long>(id),
                  rp ? rp->name : "(no packets received)");

        if (rp)
            WriteLine(row++, "      pos %.1f %.1f %.1f   last seen %.1fs ago",
                      rp->pose.position.x, rp->pose.position.y, rp->pose.position.z,
                      now - rp->recvTime);
        else
            WriteLine(row++, "      waiting for their first packet");

        // The session's 1 Hz probe (net/link_probe.h): the link's least recent round trip.
        const auto& probe = Session::Get().LinkProbe();
        const unsigned probeRtt = Session::Get().LinkProbePeer() == id && probe.Valid() ? probe.MinRttMs() : 0;
        if (s.valid && s.udp)
            WriteLine(row++, "      udp: alive=%d connecting=%d rtt=%ums rtx=%llu queued=%dB  %s",
                      s.connectionActive, s.connecting, s.rttMs, s.retransmits, s.bytesQueued,
                      s.error ? s.errorText : "no error");
        else if (s.valid)
            WriteLine(row++, "      steam: active=%d connecting=%d relay=%d queued=%dB rtt=%ums%s  %s",
                      s.connectionActive, s.connecting, s.usingRelay, s.bytesQueued, probeRtt,
                      Session::Get().PeerLatch().covering ? " LOBBY LOST (P2P ok)" : "",
                      s.error ? s.errorText : "no error");
        else
            WriteLine(row++, "      steam: no session state");
    }

    while (row < 25) WriteLine(row++, "");
    WriteLine(25, "  full log: aimp.log next to the game exe");
    WriteLine(26, "  closing this window will close the game -- leave it open");
}

void StatusConsole::Shutdown()
{
    m_handle = nullptr;
}

} // namespace aimp
