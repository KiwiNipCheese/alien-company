#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// What host-run creatures say, heard on the client (net/npc_voice_wire.h NVC1).
//
// Host: detours on the Alien's "play vocal type" 384230 and the squad dialogue
// notify 2DF220 capture every line a locally owned NPC (spec+1F = 1) says while
// a client's copy is bound, keyed by the speaker's script pair. Client: the
// same detours drop lines a held replica (spec+1F = 0) would say by itself (the
// host is the only voice), and the 52CE20 frame pass (trigger_phase.h) replays
// the host's lines on the replica of that pair when the presentation clock
// reaches them: 384230(replica+11A0, type) for a vocal, the squad monitor
// message through 530640 for a bark. A bark addressed to the client's copy on
// the host is a bark addressed to the client's own player here.
// Status block "voice" (twin builds).
void NpcVoiceInstall();
void NpcVoiceTick(uint64_t authority,const uint64_t* admitted,unsigned count);
bool NpcVoiceReceive(uint64_t sender,const uint8_t* data,unsigned size);
void NpcVoiceReset();
void NpcVoiceTriggerPhase(uintptr_t base,void* manager,unsigned mode);
// 0 off, 1 host (relay armed toward a bound client), 2 client (armed to its host).
int NpcVoiceRole();
// Host: the copy's "first Joe to notice the player" began/ended on the Joe of
// this script pair (npc_notice.h); relayed as an NVC1 notice (wire version 2).
void NpcVoiceNoticeCapture(uint32_t leaf,uint32_t parent,bool begin);
std::string NpcVoiceJson();
}
