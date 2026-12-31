#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>
#include "net/session_timeouts.h"

// After admission the session's peer and authority stop depending on the
// Steam lobby.
//
// Before admission the lobby is the only place a host learns its joiner and a
// joiner its host (`host` lobby data). Afterwards it is a liability: a Steam
// backend hiccup, a login elsewhere or Steam's own lobby cleanup removes a
// member while the P2P session is fine, and every channel then read "peer or
// authority lost" and ended the session at once (load_channel.cpp
// authority_or_peer_lost_restart_required). So the
// first authenticated load-barrier message from the peer latches the pair, the
// way the relaunch record already carries it (core/relaunch_model.h). While the
// lobby lacks the latched peer or its `host` key, the latch stands in for it as
// long as that peer's traffic keeps arriving; only real silence
// (session_timeouts::kPeerSilenceMs, or kPeerLeftMs on a host whose lobby says
// that the peer left) releases it, and the unchanged channels then end the
// session as before. A DIFFERENT member or authority is never
// covered: a third player or a new host still fails exactly as before.
namespace aimp::peer_latch {

enum class Result : uint8_t {
    Idle,        // not latched: the membership view is used as it is
    Present,     // latched, and the lobby still shows the pair
    Covered,     // latched; the lobby lost the pair and the latch stands in
    Different,   // latched, but the lobby shows another member or authority: not covered
    Silent,      // the lobby lost the pair and the peer was silent too long: released
};

inline const char* Name(Result r) {
    switch (r) {
    case Result::Idle: return "idle";
    case Result::Present: return "present";
    case Result::Covered: return "covered";
    case Result::Different: return "different";
    case Result::Silent: return "silent";
    }
    return "unknown";
}

struct Latch {
    uint64_t peer = 0, host = 0;       // the admitted pair; 0 = not latched
    uint32_t armedAt = 0, lastHeard = 0, coveredSince = 0;
    bool covering = false;
    uint32_t covers = 0, coveredMs = 0;   // diagnostics: lobby losses covered, total covered time
    // A pair released for silence is never latched again in this session: the
    // channels end it, and a stale load-barrier receipt must not re-arm it.
    uint64_t spentPeer = 0, spentHost = 0;
    // How long the lobby has been without the peer while it still showed ourselves, counted in ticks that ran: a stall of our own is no evidence.
    uint32_t goneMs = 0, appliedAt = 0;
    static constexpr uint32_t kTickMs = 250;

    bool Armed() const { return peer != 0; }
    // The load barrier authenticated this pair (first message from peer).
    void Arm(uint64_t admittedPeer, uint64_t authority, uint32_t now) {
        if (!admittedPeer || !authority) return;
        if (peer == admittedPeer && host == authority) return;
        if (admittedPeer == spentPeer && authority == spentHost) return;
        const auto keepPeer = spentPeer, keepHost = spentHost;
        *this = Latch{};
        spentPeer = keepPeer; spentHost = keepHost;
        peer = admittedPeer; host = authority; armedAt = lastHeard = now;
    }
    void Release() { *this = Latch{}; }
    // The host has retired what that pair left behind and waits for a partner: the same one coming back is a new pair.
    void Forget() { spentPeer = spentHost = 0; }
    // Any packet from the latched peer is P2P traffic flowing.
    void Heard(uint64_t sender, uint32_t now) { if (peer && sender == peer) lastHeard = now; }

    // Applies the latch to this tick's membership view (members: the lobby or
    // configured peers, ourselves excluded; authority: the lobby `host` key or
    // the configured role, 0 when unknown). lobbySound: the view comes from a lobby that shows this machine itself, so a missing peer has left
    // it; leftMs: the silence that is enough then.
    Result Apply(std::vector<uint64_t>& members, uint64_t& authority, uint32_t now, bool lobbySound = false,
                 uint32_t leftMs = session_timeouts::kPeerSilenceMs) {
        if (!peer) return Result::Idle;
        const uint32_t step = appliedAt ? (std::min)(uint32_t(now - appliedAt), kTickMs) : 0;
        appliedAt = now ? now : 1;
        const bool listed = std::find(members.begin(), members.end(), peer) != members.end();
        bool other = false;
        for (uint64_t m : members) if (m && m != peer) other = true;
        if (other || (authority && authority != host)) { End(now); return Result::Different; }
        goneMs = !listed && lobbySound ? goneMs + step : 0;
        if (listed && authority == host) { End(now); return Result::Present; }
        const uint32_t bound = goneMs >= session_timeouts::kPeerLeftSeenMs ? (std::min)(leftMs, session_timeouts::kPeerSilenceMs)
                                                                           : session_timeouts::kPeerSilenceMs;
        if (uint32_t(now - lastHeard) > bound) {
            const auto silentPeer = peer, silentHost = host;
            Release(); spentPeer = silentPeer; spentHost = silentHost;
            return Result::Silent;
        }
        if (!covering) { covering = true; coveredSince = now; ++covers; }
        if (!listed) members.push_back(peer);
        authority = host;
        return Result::Covered;
    }

private:
    void End(uint32_t now) {
        if (!covering) return;
        covering = false; coveredMs += now - coveredSince;
    }
};

} // namespace aimp::peer_latch
