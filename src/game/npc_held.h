#pragma once
#include <cstdint>
#include <string>

// Characters a level holds in their place with one endless animation until the story lets them go. Mission 7 (SCI_ANDROIDLAB, M11_Pt01): the Working Joe
// who fetches the compression cylinder stands in his machine (CMD_PlayAnimation_1, given once, when he has spawned) until the players have hacked it.
// Until 0.10.37 a level change threw that animation away on the host (npc_replica_ai.cpp, [net] npc_host_runs), he walked about, and the save kept him so.
// Such a world is put right again here ([net] npc_held_again): as long as the hack has not come, he is given his animation once more. It converges on its own
// marker, so he stands in the machine 0.1 s later. Not while he plays anything else, dies or is in somebody's hands; with a player beside him only after a
// while, so that he is not taken from in front of a face at once. On the machine that decides him only: a replica follows its host.
namespace aimp {
namespace npc_held {
struct Look { bool there = false, own = false, released = false, holds = false, busy = false; float playerM = 1e9f; };   // own: this machine decides him; released: the story has let him go
constexpr uint32_t kSettleMs = 3000, kBesideMs = 10000, kAgainMs = 5000; constexpr float kBesideM = 8.f;
struct Policy {
    uint32_t since = 0, askedAt = 0; unsigned asked = 0;
    bool Tick(const Look& l, uint32_t now) {
        if (!l.there || !l.own || l.released || l.holds || l.busy) { since = 0; if (l.holds) askedAt = 0; return false; }
        if (!since) { since = now ? now : 1; return false; }
        if (now - since < (l.playerM < kBesideM ? kBesideMs : kSettleMs) || (askedAt && now - askedAt < kAgainMs)) return false;
        askedAt = now ? now : 1; ++asked; return true;
    }
};
}
void NpcHeldInstall(uintptr_t base);
void NpcHeldPhase(uintptr_t base, void* manager, unsigned mode);     // frame trigger phase, door_trace.cpp
std::string NpcHeldJson();
}
