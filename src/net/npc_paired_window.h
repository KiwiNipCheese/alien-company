#pragma once
#include "net/npc_position_wire.h"
namespace aimp::npc_paired {
// When a held player can press. The Joe's own action opens the prompt (+BF) at a word of its animation (276890, about 1.7 s in), or, if that word is not heard,
// when the intro of the hold is through (263A10, about 4.1 s), and it strangles only from then on (2632E0): in retail the first tick and the prompt are one
// moment. Here each game hears its own animations, and they differ by chance: the friend was strangled for up to 2.3 s before it could press (corpse trap).
// So the host tells the friend that its Joe strangles (Kind::Window), and the friend's prompt opens then at the latest. It is only ever opened, never held
// shut: without the word (an older host, the switch off, a lost row) the friend's own animations open it, as before.
struct Window {
    npc_position::Epoch epoch;uint64_t action=0;
    // Told with every state of the grab; again, late or out of turn makes no difference.
    void Told(const npc_position::Epoch& from,uint64_t encounter){if(from.Valid()&&encounter&&(!(epoch==from)||encounter>action)){epoch=from;action=encounter;}}
    // running: the pair of exactly this encounter still holds the victim here, and no End of it waits.
    bool Opens(const npc_position::Epoch& now,uint64_t encounter,bool running,bool open)const{return running&&!open&&encounter&&action==encounter&&now.Valid()&&epoch==now;}
};
}
