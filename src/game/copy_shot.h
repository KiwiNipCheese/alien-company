#pragma once
#include <cstdint>
#include <string>
// What a hit on the partner's copy, and a hit by it, is worth. Retail AI.exe dde66521..., RVAs.
//
// 1. The shot finds its victim by script pair. 3C92E0 (one HITD record a pellet) asks 5236A0 -> 4B4760 twice: in 39E800 for the hit
//    point (it is local to a bone; the range follows from it) and at 3C967E for the damage. Nobody there: the point counts as a world
//    point, so the range is the distance to the origin of the level, and the damage is the column for lifeless things (ammo row +14).
//    The copy resolves only where the level has an identity composite (full_player_identity.h). Everywhere else its pair is made up,
//    and an NPC's pistol took 3 health instead of 320 (TECH_HUB). The four gates below answer the copy for its own
//    exact pair, and only where the engine found nobody: 39E800, 3C92E0, and 3A0B20 / 3A0E50, which place the impact.
// 2. 390EB0 scales by difficulty. The bonus of a player against an NPC asks for an attacker with spec+1C and spec+1F; the copy's +1F is
//    0 when a hit is applied, so the friend's blows and bullets were worth 1/1.45 of the host's against a Joe (500 for 725, 1070 for
//    1551). The copy's ownership window is open around that one call.
// 3. 346900 is this machine's own feedback (rumble, camera, screen). The player's reaction 3B4990 calls it for any player's body, so
//    this player felt what struck the partner. It is silent while a hit on the copy is being received.
namespace aimp { namespace copy_shot {
// Who is named as the source of a B25 (bullet, blast, script) or B26 (pellets) that reached the copy.
enum class Source : uint8_t { Nobody, HostNpc, ReplicaNpc, Self, OtherPlayer, Unknown };
inline const char* SourceName(Source s) {
    switch (s) {
    case Source::Nobody: return "nobody";
    case Source::HostNpc: return "npc";
    case Source::ReplicaNpc: return "npc_replica";
    case Source::Self: return "itself";
    case Source::OtherPlayer: return "other_player";
    default: return "unknown";
    }
}
// Whether the hit costs the copy health. An NPC simulated here: always. Its own blast, a script's damage and a blast without a known
// thrower name the victim itself, as retail does for its one player: only on the host, which decides the health of both. Nobody at
// all: a B25 only (3CDCF0 reads the source's place without a test). The other player: never, there is no friendly fire.
inline bool Hurts(bool host, bool pellets, Source s) {
    if (s == Source::HostNpc) return true;
    if (!host) return false;
    return s == Source::Self || (s == Source::Nobody && !pellets);
}
// 390EB0: the copy strikes somebody who is no player.
inline bool LendsBonus(uintptr_t copy, uintptr_t attacker, uintptr_t victim, bool victimIsPlayer) {
    return copy && attacker == copy && victim && victim != copy && !victimIsPlayer;
}
// One line a hit on a player: what the engine took, to be read after a live session.
struct Hit {
    uint32_t tick = 0, shooter = 0;
    uint16_t ammo = 0, amount = 0, before = 0, after = 0;
    int8_t row = -1;                   // range row of the ammo, -1 none
    bool copy = false, pellets = false;
    Source source = Source::Unknown;
};
}
void CopyShotInstall(uintptr_t base);
// Around a hit receiver that has the copy as its victim.
class CopyStruckScope {
public:
    explicit CopyStruckScope(bool copy);
    ~CopyStruckScope();
    CopyStruckScope(const CopyStruckScope&) = delete;
    CopyStruckScope& operator=(const CopyStruckScope&) = delete;
private:
    bool on_;
};
void CopyShotRecord(const copy_shot::Hit& hit);
std::string CopyShotJson();
}
