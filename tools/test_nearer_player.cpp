// Nearer-player rules (src/game/nearer_player_policy.h): which of the host's
// player and the client's copy answers the inline players[0] reads at 325829
// (sight-ray priority, 20 m), 2D717B (NPC prey relevance, 10 m) and the idle
// fallback 00C291 (2 m hysteresis). Retail is the host-only answer.
#include "game/nearer_player_policy.h"
#include <cassert>
#include <limits>

namespace np = aimp::nearer_player;

int main() {
    const float host[3] = {0, 0, 0};
    const float copy[3] = {50, 0, 0};   // the friend 50 m away (joe_notice_far_client)

    // Sight: observer and target both beside the friend, 30 m apart from each other's
    // reach of the host. Retail: priority 0 (both > 20 m from the host, pair 4 m apart -> 1).
    {
        const float a[3] = {48, 0, 0}, b[3] = {52, 0, 0};
        const auto c = np::Sight(a, b, host, copy);
        assert(c.copy && c.priority && c.retailPriority);   // the pair itself is within 20 m
    }
    {
        // A Joe 25 m from the friend sighting it: pair 25 m, retail priority 0, nearer player 0 m.
        const float joe[3] = {50, 0, 25}, friendBody[3] = {50, 0, 0};
        const auto c = np::Sight(joe, friendBody, host, copy);
        assert(c.copy && c.priority && !c.retailPriority);
    }
    {
        // Rays beside the host stay the host's.
        const float a[3] = {1, 0, 0}, b[3] = {-30, 0, 0};
        const auto c = np::Sight(a, b, host, copy);
        assert(!c.copy && c.priority && c.retailPriority);
    }
    {
        // Far from both: priority 0 either way.
        const float a[3] = {25, 0, 40}, b[3] = {25, 0, -40};
        const auto c = np::Sight(a, b, host, copy);
        assert(!c.retailPriority && !c.priority);
    }
    // Ties keep the host (retail).
    {
        const float a[3] = {25, 0, 0}, b[3] = {25, 0, 0};
        assert(!np::Sight(a, b, host, copy).copy);
    }
    assert(np::SightPriority(500.f, 399.f) && np::SightPriority(399.f, 500.f) && !np::SightPriority(400.f, 400.f));

    // Prey: an NPC victim 6 m from the friend stays relevant (retail: 44 m from the host, dropped).
    {
        const float victim[3] = {44, 0, 0};
        const auto c = np::Prey(victim, host, copy);
        assert(c.copy && c.relevant && !c.retailRelevant);
    }
    {
        const float victim[3] = {9, 0, 0};
        const auto c = np::Prey(victim, host, copy);
        assert(!c.copy && c.relevant && c.retailRelevant);
    }
    {
        const float victim[3] = {25, 0, 30};
        const auto c = np::Prey(victim, host, copy);
        assert(!c.relevant && !c.retailRelevant);
    }

    // Idle: switches only when the other player is 2 m nearer, both ways.
    {
        const float npc[3] = {26, 0, 0};    // 26 m from the host, 24 m from the copy
        assert(!np::IdleCopy(false, npc, host, copy));
        const float npc2[3] = {27.5f, 0, 0}; // 27.5 vs 22.5
        assert(np::IdleCopy(false, npc2, host, copy));
        assert(np::IdleCopy(true, npc, host, copy));   // keeps the copy within the band
        const float npc3[3] = {23.5f, 0, 0}; // 23.5 vs 26.5: host 3 m nearer
        assert(!np::IdleCopy(true, npc3, host, copy));
    }
    const float bad[3] = {0, std::numeric_limits<float>::infinity(), 0};
    assert(!np::Finite(bad) && np::Finite(host));
    return 0;
}
