// The admitted pair's latch (src/net/peer_latch.h): after the load barrier
// authenticated the peer, a Steam lobby that loses the member (or its `host`
// key) is covered while the peer's P2P traffic flows; only real silence
// (session_timeouts::kPeerSilenceMs) releases it, and a different member or
// authority is never covered. Session::ApplyPeerLatch applies it each tick to
// the membership view every channel reads (m_avatarPeers, authority).
#include "net/peer_latch.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp;
using peer_latch::Result;
namespace {
constexpr uint64_t kHost = 0x0110000100000009ull, kClient = 0x0110000100000007ull, kStranger = 0x0110000100000008ull;
}
int main() {
    constexpr uint32_t silence = session_timeouts::kPeerSilenceMs;
    // Not latched: the view passes through untouched, whatever it says.
    {
        peer_latch::Latch l; std::vector<uint64_t> members; uint64_t authority = 0;
        assert(l.Apply(members, authority, 1000) == Result::Idle && members.empty() && !authority);
        l.Arm(0, kHost, 1000); l.Arm(kClient, 0, 1000); assert(!l.Armed());
    }
    // The host's view: the lobby lists the client, the authority is itself.
    {
        peer_latch::Latch l; l.Arm(kClient, kHost, 1000); assert(l.Armed() && l.peer == kClient && l.host == kHost);
        std::vector<uint64_t> members{kClient}; uint64_t authority = kHost;
        assert(l.Apply(members, authority, 2000) == Result::Present && members.size() == 1 && !l.covering);
        // Steam drops the member (backend hiccup, login elsewhere): covered.
        members.clear();
        assert(l.Apply(members, authority, 3000) == Result::Covered && members == std::vector<uint64_t>{kClient} &&
               authority == kHost && l.covering && l.covers == 1);
        // Traffic keeps flowing for longer than the silence bound: still covered.
        for (uint32_t now = 3000; now <= 3000 + 2 * silence; now += 1000) {
            l.Heard(kClient, now); l.Heard(kStranger, now + 999999);          // only the peer's traffic counts
            members.clear(); assert(l.Apply(members, authority, now) == Result::Covered && members.size() == 1);
        }
        // The lobby comes back: present again, one cover of 2 x silence counted.
        members = {kClient};
        assert(l.Apply(members, authority, 3000 + 2 * silence + 500) == Result::Present && !l.covering &&
               l.covers == 1 && l.coveredMs == 2 * silence + 500);
    }
    // The client's view: the lobby's `host` key is its authority.
    {
        peer_latch::Latch l; l.Arm(kHost, kHost, 1000);
        std::vector<uint64_t> members{kHost}; uint64_t authority = kHost;
        assert(l.Apply(members, authority, 1500) == Result::Present);
        // The client left the lobby: no members, no key (peer_steamid 0).
        members.clear(); authority = 0;
        assert(l.Apply(members, authority, 2000) == Result::Covered && members == std::vector<uint64_t>{kHost} && authority == kHost);
        // Only the key vanished: still covered, the member list untouched.
        members = {kHost}; authority = 0;
        assert(l.Apply(members, authority, 2500) == Result::Covered && members.size() == 1 && authority == kHost);
    }
    // Real silence ends it: exactly the bound is still covered, one ms more is
    // not. The released pair is never latched again (the channels end the
    // session; a stale load-barrier receipt must not re-arm it).
    {
        peer_latch::Latch l; l.Arm(kClient, kHost, 1000); l.Heard(kClient, 5000);
        std::vector<uint64_t> members; uint64_t authority = kHost;
        assert(l.Apply(members, authority, 5000 + silence) == Result::Covered);
        members.clear();
        assert(l.Apply(members, authority, 5000 + silence + 1) == Result::Silent && members.empty() && !l.Armed());
        l.Arm(kClient, kHost, 70000); assert(!l.Armed());
        assert(l.Apply(members, authority, 70000) == Result::Idle && members.empty());
        l.Arm(kStranger, kHost, 70000); assert(l.Armed() && l.peer == kStranger); // a new pair (a new load) may latch
        l.Release(); assert(!l.Armed() && !l.spentPeer);
        l.Arm(kClient, kHost, 80000); assert(l.Armed());                          // an explicit reset clears it
    }
    // A different member or authority is never covered: a third player, or a
    // new host, fails exactly as before.
    {
        peer_latch::Latch l; l.Arm(kClient, kHost, 1000);
        std::vector<uint64_t> members{kStranger}; uint64_t authority = kHost;
        assert(l.Apply(members, authority, 2000) == Result::Different && members == std::vector<uint64_t>{kStranger});
        members = {kClient, kStranger};
        assert(l.Apply(members, authority, 2100) == Result::Different && members.size() == 2);
        members = {kClient}; authority = kStranger;
        assert(l.Apply(members, authority, 2200) == Result::Different && authority == kStranger);
        members.clear(); authority = kStranger;
        assert(l.Apply(members, authority, 2300) == Result::Different && members.empty() && !l.covering);
    }
    // The host, whose lobby shows itself but not the peer: that game is gone, and the short silence is enough.
    {
        constexpr uint32_t left = session_timeouts::kPeerLeftMs;
        static_assert(left < silence && session_timeouts::kPeerLeftSeenMs < left);
        const auto run = [&](bool sound, uint32_t leftMs, uint32_t step, uint32_t missingFrom, uint32_t heardUntil) {
            peer_latch::Latch l; l.Arm(kClient, kHost, 1000);
            for (uint32_t now = 1000;; now += step) {
                if (now <= heardUntil) l.Heard(kClient, now);
                std::vector<uint64_t> members; if (now < missingFrom) members.push_back(kClient);
                uint64_t authority = kHost;
                if (l.Apply(members, authority, now, sound, leftMs) == Result::Silent) return now - heardUntil;
                assert(now < 400000);
            }
        };
        assert(run(true, left, 20, 5000, 4000) > left && run(true, left, 20, 5000, 4000) <= left + 20);
        assert(run(false, left, 20, 5000, 4000) > silence);            // our own connection is down: the list says nothing
        assert(run(true, silence, 20, 5000, 4000) > silence);          // [net] left_partner_s = 60, and every client
        // It left late: silent for 30 s in the lobby (a long load), then gone; 10 s of that must have been seen.
        const auto late = run(true, left, 20, 34000, 4000);
        assert(late >= 30000 + session_timeouts::kPeerLeftSeenMs - 20 && late <= 30000 + session_timeouts::kPeerLeftSeenMs + 40);
        // It still answers without being in the lobby (Steam lost only the lobby): never ended while it does.
        assert(run(true, left, 20, 5000, 200000) > left && run(true, left, 20, 5000, 200000) <= left + 20);
        // Three frames a second: a tick counts for 250 ms at most, so it takes a little longer and never less.
        assert(run(true, left, 333, 5000, 4000) > left && run(true, left, 333, 5000, 4000) <= left + 700);
        // A stall of our own for 40 s: that one tick is no evidence. The traffic that waited meanwhile is read next, and nothing ended.
        peer_latch::Latch l; l.Arm(kClient, kHost, 1000); std::vector<uint64_t> members; uint64_t authority = kHost;
        for (uint32_t now = 1000; now <= 4000; now += 20) { l.Heard(kClient, now); members.clear(); assert(l.Apply(members, authority, now, true, left) == Result::Covered); }
        members.clear(); assert(l.Apply(members, authority, 44000, true, left) == Result::Covered);
        l.Heard(kClient, 44000); members.clear(); assert(l.Apply(members, authority, 44020, true, left) == Result::Covered);
        // Back in the lobby: the count begins anew.
        members = {kClient}; assert(l.Apply(members, authority, 44040, true, left) == Result::Present && !l.goneMs);
    }
    // The same partner comes back after the host retired what it left: a new pair, covered like the first.
    {
        peer_latch::Latch l; l.Arm(kClient, kHost, 1000);
        std::vector<uint64_t> members; uint64_t authority = kHost;
        assert(l.Apply(members, authority, 1000 + silence + 1) == Result::Silent && !l.Armed());
        l.Arm(kClient, kHost, 70000); assert(!l.Armed());
        l.Forget(); l.Arm(kClient, kHost, 80000); assert(l.Armed());
        members.clear(); assert(l.Apply(members, authority, 80500) == Result::Covered && members.size() == 1);
    }
    // A flapping lobby right after admission (Members()
    // empty for 5 s): the channels never see the pair change.
    {
        peer_latch::Latch l; l.Arm(kClient, kHost, 0); unsigned covered = 0;
        for (uint32_t now = 0; now < 20000; now += 33) {
            l.Heard(kClient, now);
            std::vector<uint64_t> members; if (now < 2000 || now >= 7000) members.push_back(kClient);
            uint64_t authority = kHost;
            const auto r = l.Apply(members, authority, now);
            assert((r == Result::Present || r == Result::Covered) && members == std::vector<uint64_t>{kClient} && authority == kHost);
            covered += r == Result::Covered;
        }
        assert(l.covers == 1 && covered >= 150 && l.coveredMs >= 4950 && l.coveredMs <= 5050);
    }
    std::printf("peer latch: idle, host and client covers, silence release, no re-arm, different member/authority, lobby flap PASS\n");
}
