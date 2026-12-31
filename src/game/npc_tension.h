#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Tension music for the friend (net/npc_tension_wire.h NTS1).
//
// Retail 2BCEA0 (music manager, from 2BEB10) feeds the threat RTPCs (+1BC from
// +1D4, +1C4 from +1D8, through 455810) and the Alien states (456920 0x13..0x16)
// from two reads about the LOCAL player: which non-Alien NPC selects it (0A3D0
// at 2BCF82) and how aware the director's agents are of it (2E0460 at 2BD436).
// On the client the Joes are held replicas whose selection and director entry
// never run, so the friend's music never hears a Joe hunting them.
//
// Census (both sides, status block "tension"): every 2BCEA0 run, its 0A3D0
// reads and their answers, the 2E0460 result, every 455810/456920 call it makes
// (slot and value, event id) and the fields it leaves (+190 state, +1D4, +1D8).
// Host: the same two reads for the client's copy ("copy view"), and per NPC its
// selection / director entry role, sent as NTS1 snapshots (5 Hz) while a copy is
// bound. Client ([ownership] tension_mirror, default 1): while a fresh snapshot
// exists, 0A3D0 at 2BCF82 answers for a held replica with the host's selection
// mapped here (the copy -> the local player, the host's player -> the copy of
// it, else nobody), and 2E0460 at 2BD436 with the host's awareness of the copy.
// Then 2BCEA0 computes, posts and stores natively.
//
// The Alien branch ([ownership] tension_alien_mirror, client, default 0): with the
// nearest Alien not hidden (+11A4, the sound component's copy of body+2DA, which
// the host drives on the replica) 2BCEA0 is in state 1 and plays the Alien's
// awareness of its selected record: 0128E0(alien+34A8) at 2BD3DD, 2D5270(record,2,7)
// at 2BD3FA. The host sends per Alien its selected-record awareness and its
// awareness of its record of the copy (NTS1 v2); the client answers 2BD3DD with a
// stand-in record (or none) and 2D5270 on it with the host's awareness of the friend
// (npc_tension_wire.h AlienAwarenessAnswer). The path distance (+18C, 2BBC40) and
// the emitter distances stay local: they are geometry of replicated positions.
//
// Awareness monitors ([ownership] awareness_monitor_mirror, client, default 0):
// NPC_Highest_Awareness_Monitor (09BC60) and the squad monitors (09CCE0, 09D250)
// read the director entry of each NPC through 2D46B0 (+30 target), 2D47B0 (+58
// state, by entry index) and 2D4730 (+5C peak). For a held replica those answer the
// host's entry (target mapped like the selection). The monitors re-evaluate only on
// the director's message 6 (31AFE0 posts it while +78 is set; 30DE60 sets it with
// +7C = the body); the client sets that latch in its 31AFE0 detour whenever the
// host's view changes (MonitorSignature).
void NpcTensionInstall();
void NpcTensionTick(uint64_t authority,const uint64_t* admitted,unsigned count);
bool NpcTensionReceive(uint64_t sender,const uint8_t* data,unsigned size);
void NpcTensionReset();
// npc_target.cpp's 0A3D0 detour: a call returning to 2BCF82's successor inside
// 2BCEA0 is the music's read; returns the answer (result when none applies).
bool NpcTensionSelectSite(uintptr_t returnAddress);
void* NpcTensionSelected(void* system,void* result);
// Client: the host's alertness of this NPC ([Character+34CC]+8; 2 aggressive); FF: unknown or too old.
uint8_t NpcTensionHostAlert(uint32_t leaf,uint32_t parent);
std::string NpcTensionJson();
}
