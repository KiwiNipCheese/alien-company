#include "net/pause_channel.h"
#include "net/pause_sync.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include "core/session_clock.h"
#include "core/twin.h"
#include "game/pause_native.h"
#include "game/movie_relay.h"
#include "game/running_screens.h"

#include <windows.h>
#include <atomic>
#include <cstdio>

namespace aimp {
namespace {

// Everything here runs on the Session tick thread except the script requests and the
// status reads, which take the lock. All timing is real time (GetTickCount64): the
// session clock this channel freezes is the mod's GetTickCount.
SRWLOCK g_lock = SRWLOCK_INIT;
pause_sync::Policy g_policy;
uint64_t g_stream = 0, g_peer = 0;
bool g_enabled = false, g_connected = false, g_frozen = false, g_advertised = false;
bool g_scriptOpen = false, g_scriptClose = false;   // pending twin-pause requests
uint32_t g_rejected = 0, g_foreign = 0, g_sendFailed = 0, g_queueBusy = 0;
pause_sync::Action g_lastAction = pause_sync::Action::None;
ULONGLONG g_frozenSince = 0;

uint64_t Stream()
{
    if (!g_stream)
    {
        LARGE_INTEGER q{}; QueryPerformanceCounter(&q);
        g_stream = (uint64_t(q.QuadPart) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(GetCurrentProcessId()) << 32);
        if (!g_stream) g_stream = 1;
    }
    return g_stream;
}

} // namespace

void PauseChannelTick(bool connected, uint64_t peer)
{
    const Config& cfg = Config::Get();
    const bool enabled = cfg.pauseSync, movies = cfg.movieRelay;
    const uintptr_t base = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // The map does not stop a world somebody else is in (game/running_screens.h).
    RunningScreensInstall(base); RunningScreensAllow(connected && peer != 0);
    // The native read is what the twin's pause scenarios also use with the knob off.
    if (!enabled && !movies && !twin::Active()) return;
    if (enabled || movies) session_clock::Install();
    PauseNativePoll(base);
    const auto native = PauseNativeRead();
    const ULONGLONG now = GetTickCount64();

    AcquireSRWLockExclusive(&g_lock);
    if (g_scriptOpen) { g_policy.ScriptOpen(); g_scriptOpen = false; }
    if (g_scriptClose) { g_policy.ScriptClose(); g_scriptClose = false; }
    pause_sync::Input in;
    in.nowMs = now; in.enabled = enabled; in.connected = connected && peer != 0;
    in.menuOpen = native.menuOpen || RunningScreensHubHalted(base);   // a world that stands still behind the map is paused as well
    const bool wasPeerPaused = g_policy.PeerPaused();
    auto out = g_policy.Update(in);
    // A cutscene movie halts the native world like the menu does: the same frozen clock (net/movie_sync.h).
    const bool movie = MovieRelayHoldsClock();
    out.freeze = out.freeze || movie;
    if (in.connected) g_peer = peer;
    if (out.action != pause_sync::Action::None)
    {
        const auto op = out.action == pause_sync::Action::Open ? PauseNativeOp::Open : PauseNativeOp::Close;
        if (!PauseNativeQueue(op)) ++g_queueBusy;
        g_lastAction = out.action;
    }
    pause_sync::Notice notice;
    if (out.send) notice = g_policy.Next(Stream(), now);
    const bool frozenChanged = out.freeze != g_frozen, advertisedChanged = out.advertise != g_advertised;
    g_enabled = enabled; g_connected = in.connected; g_advertised = out.advertise;
    if (frozenChanged) { g_frozen = out.freeze; g_frozenSince = out.freeze ? now : 0; }
    const bool peerPaused = g_policy.PeerPaused(), owner = g_policy.Owner();
    const auto stats = g_policy.Stats();
    ReleaseSRWLockExclusive(&g_lock);

    if (out.send && peer)
    {
        uint8_t bytes[pause_sync::Bytes];
        if (!pause_sync::Encode(notice, bytes, sizeof(bytes)) ||
            !SteamTransport::Get().Send(peer, bytes, sizeof(bytes), P2PSend::Reliable)) ++g_sendFailed;
    }
    if (enabled || movies) session_clock::SetFrozen(out.freeze);
    if (out.action != pause_sync::Action::None)
        AIMP_INFO("pause: %s this game's pause menu (%s)", out.action == pause_sync::Action::Open ? "opening" : "closing",
                  out.action == pause_sync::Action::Open ? (g_policy.OpenPending() && peerPaused ? "the partner paused" : "requested")
                                                         : (peerPaused ? "requested" : "the partner resumed"));
    if (advertisedChanged)
        AIMP_INFO("pause: this player %s (PSE1 paused=%d)", out.advertise ? "paused the game" : "resumed", out.advertise ? 1 : 0);
    if (peerPaused != wasPeerPaused)
        AIMP_INFO("pause: the partner %s", peerPaused ? "paused" : (stats.lapses ? "pause lapsed or resumed" : "resumed"));
    if (frozenChanged)
    {
        const auto clock = session_clock::Read();
        AIMP_INFO("pause: session clock %s (owner=%d mirrored=%d partner=%d movie=%d; frozen %u ms in total)",
                  out.freeze ? "FROZEN: no session deadline advances while paused" : "running again",
                  owner ? 1 : 0, g_policy.Mirrored() ? 1 : 0, peerPaused ? 1 : 0, movie ? 1 : 0, clock.totalFrozenMs);
    }
}

bool PauseChannelReceive(uint64_t sender, const uint8_t* data, unsigned size, uint64_t admittedPeer)
{
    if (!pause_sync::IsNotice(data, size)) return false;
    pause_sync::Notice notice;
    const bool decoded = pause_sync::Decode(data, size, notice);
    AcquireSRWLockExclusive(&g_lock);
    if (!decoded) ++g_rejected;
    else if (!admittedPeer || sender != admittedPeer || !g_enabled) ++g_foreign;
    else g_policy.Receive(notice, GetTickCount64());
    ReleaseSRWLockExclusive(&g_lock);
    return true;
}

const char* PauseChannelScript(bool open)
{
    AcquireSRWLockExclusive(&g_lock);
    if (open) { g_scriptOpen = true; g_scriptClose = false; }
    else { g_scriptClose = true; g_scriptOpen = false; }
    ReleaseSRWLockExclusive(&g_lock);
    return open ? "pause_requested" : "resume_requested";
}

bool PauseChannelFrozen()
{
    AcquireSRWLockShared(&g_lock);
    const bool frozen = g_frozen;
    ReleaseSRWLockShared(&g_lock);
    return frozen;
}

std::string PauseChannelJson()
{
    const ULONGLONG now = GetTickCount64();
    AcquireSRWLockShared(&g_lock);
    const auto& s = g_policy.Stats();
    const bool peerPaused = g_policy.PeerPaused();
    const unsigned long long peerAge = g_policy.PeerHeardAt() ? now - g_policy.PeerHeardAt() : 0;
    char text[1400];
    _snprintf_s(text, sizeof(text), _TRUNCATE,
        "{\"enabled\":%s,\"connected\":%s,\"frozen\":%s,\"frozenForMs\":%llu,\"owner\":%s,\"mirrored\":%s,\"advertised\":%s,"
        "\"peer\":{\"paused\":%s,\"ageMs\":%llu,\"reason\":%u,\"heldMs\":%u,\"stream\":\"%016llX\"},"
        "\"sequence\":%u,\"openPending\":%s,\"closePending\":%s,\"lastAction\":\"%s\","
        "\"counters\":{\"ownerPauses\":%u,\"mirrorOpens\":%u,\"mirrorCloses\":%u,\"mirrorRefused\":%u,\"dismissed\":%u,"
        "\"reasserts\":%u,\"scriptOpens\":%u,\"scriptCloses\":%u,\"closeRefused\":%u,\"lapses\":%u,\"received\":%u,\"stale\":%u,"
        "\"sent\":%u,\"rejected\":%u,\"foreign\":%u,\"sendFailed\":%u,\"queueBusy\":%u},",
        g_enabled ? "true" : "false", g_connected ? "true" : "false", g_frozen ? "true" : "false",
        g_frozen && g_frozenSince ? static_cast<unsigned long long>(now - g_frozenSince) : 0ULL,
        g_policy.Owner() ? "true" : "false", g_policy.Mirrored() ? "true" : "false", g_advertised ? "true" : "false",
        peerPaused ? "true" : "false", peerAge, static_cast<unsigned>(g_policy.PeerReason()), g_policy.PeerHeldMs(),
        static_cast<unsigned long long>(g_policy.PeerStream()),
        g_policy.Sequence(), g_policy.OpenPending() ? "true" : "false", g_policy.ClosePending() ? "true" : "false",
        pause_sync::ActionName(g_lastAction),
        s.ownerPauses, s.mirrorOpens, s.mirrorCloses, s.mirrorRefused, s.dismissed, s.reasserts, s.scriptOpens, s.scriptCloses,
        s.closeRefused, s.lapses, s.received, s.stale, s.sent, g_rejected, g_foreign, g_sendFailed, g_queueBusy);
    ReleaseSRWLockShared(&g_lock);
    const auto clock = session_clock::Read();
    char clockText[240];
    _snprintf_s(clockText, sizeof(clockText), _TRUNCATE,
        "\"clock\":{\"installed\":%s,\"frozen\":%s,\"frozenForMs\":%u,\"totalFrozenMs\":%u,\"freezes\":%u,\"longestMs\":%u},",
        clock.installed ? "true" : "false", clock.frozen ? "true" : "false", clock.frozenForMs, clock.totalFrozenMs,
        clock.freezes, clock.longestMs);
    return std::string(text) + clockText + "\"screens\":" + RunningScreensJson() + ",\"native\":" + PauseNativeJson() + "}";
}

} // namespace aimp
