#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Squad idle chatter near the friend ([ownership] npc_chatter_copy, host).
//
// Retail 2DF340 (thiscall(squad dialogue), a callback 2F24B0 stores at 2F260F, +40) runs when its
// next-line time (+4 last line, +10 delay) has passed: 33B200(squad = [this]) picks the
// squad member nearest "the player" (338790(squad, 38BAF0() at 33B211, 0.0): members
// +1C (stride 44h, body +4), count +20). A kind-6 speaker in director state 2 within
// [DBBD84] of "the player" (38BAF0 at 2DF543) says 0x1C, every other one 0x18/0x19
// (2CAAB0 availability, then 530640 event 6/14h to the squad's monitors +354/+358 with the
// speaker's own pair; the host's NVC1 bark relay carries the line to the client).
//
// Host: inside 2DF340 both 38BAF0 reads (return sites 33B216, 2DF548) answer the player
// nearer to the squad (the smaller distance to its nearest member): the host's player or
// the client's copy. Nothing else of the pass changes.
void NpcChatterInstall();
// alien_perception.cpp's 38BAF0 detour: true with the chosen player at a chatter site.
// `ebp` is the caller's ebp (2DF543: the 33B200 record, speaker [ebp+4]).
bool NpcChatterPlayerForCaller(uintptr_t callerRva,uintptr_t ebp,uintptr_t& body);
std::string NpcChatterJson();
}
