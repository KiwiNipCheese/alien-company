#pragma once
#include <cstdint>

// Host: the Alien kills a person or a Joe ([net] npc_kill_picture). Nothing of that is an encounter for the friend (npc_paired_wire.h names only the two
// players), but the state said "paired" of the Alien, so its replica stood still without the host's pose, and "health 0" of the victim from the first
// moment of the hold on (27631B), so that one stood in its neutral stance: seen for 17 of 23 people. Both poses are sent all the same. So the
// friend is shown the picture: the Alien is said to be free, and its victim to be alive until the host's own body drops. No new wire. Pure, tested offline.
namespace aimp::npc_kill_picture {
constexpr uint32_t MostMs=6000;      // a hold that never ends does not keep a dead body up
struct Prey {
    uint32_t id=0,since=0;bool over=false;
    // The health the friend is told. held: the victim's own half of the Alien's attack still plays and its ragdoll has not begun.
    uint32_t Tell(uint32_t actor,uint32_t health,bool held,uint32_t now){
        if(id!=actor){id=actor;since=0;over=false;}
        if(health){since=0;over=false;return health;}
        if(over||!held){over=true;return 0;}
        if(!since)since=now?now:1;
        if(uint32_t(now-since)>=MostMs){over=true;return 0;}
        return 1;
    }
};
}
