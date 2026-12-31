#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Story and world volume triggers with two players (game/trigger_policy.h, net/trigger_wire.h).
//
// Census (every process, read-only): every volume enter/exit 530640 receives from the phantom
// callbacks (return addresses 3F1EEF/3F1FFF) with the volume pair, the subject role (this
// process's own player, the other player's copy, an NPC, other), the catalog class and the
// policy's decision; and every volume output that really fired (fire helpers 4C5D50/4C5D80
// PlayerTriggerBox, 4C5DB0/4C5DE0/4C5E10 PlayerUseTriggerBox, 4C5AB0 Box, 4CDB00/4CDB30
// TriggerVolumeFilter) with the subject read from its TriggerInfo. Status block "triggers".
//
// Policy ([net] trigger_policy, default 1) while a connected session is in gameplay: the host
// decides story/world volumes for both players and relays them (TRG1, reliable); the client
// drops its own native events for those and replays the host's through 530640 in the
// 52CE20 frame pass (trigger_phase.h); presentation volumes ignore the copy on both machines.
void StoryTriggersInstall();
// From the sole 530640 detour (alien_replica_owner.cpp): false drops the event.
// standIn (two words, zeroed by the caller): the pair to put in place of source (trigger_policy.h StandsIn).
bool StoryTriggersAllowEvent(uintptr_t manager,const uint32_t* target,const uint32_t* source,uint32_t flags,
                             uint32_t a,uint32_t b,uintptr_t returnAddress,uint32_t* standIn);
void StoryTriggersSetEventHook(bool installed);
// Session: tick (authority = the host's id; gameplay = admitted and playing), ingress, reset.
void StoryTriggersTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay);
bool StoryTriggersReceive(uint64_t sender,const uint8_t* data,unsigned size);
void StoryTriggersReset();
// Host: a friend's image was just taken; what fires from now on it gets after its admission (trigger_policy.h Fired).
void StoryTriggersImageTaken();
// 52CE20 after-original, outside immediate triggers: refresh who is who, replay host events.
void StoryTriggersPhase(uintptr_t base,void* manager,unsigned mode);
std::string StoryTriggersJson();
// An output of the level's script (CATHODE section held). True: drop it: a wall vent's barrier stays away while the copy passes (vent_passage.h).
bool StoryVentOutput(uintptr_t entity,uint32_t key);
// twin-exit-early:<leaf>:<parent>:<ms>: the friend's game gets the host's exit of this volume that long after its own player's next
// animation of the level began, and the real one no more (exit_waits.h).
const char* StoryTriggersTwinExit(const std::string& command);
// The player who led a beat of composite instance `parent`: the newest catalog story/world volume
// (not P/L/native) of that parent entered within `withinMs` whose output fired, with a player as its
// subject on this process (copy: the other player's copy). game/scene_relay.cpp names a scene's leader.
bool StoryTriggersLeader(uint32_t parent,uint32_t withinMs,bool& copy,uint32_t& ageMs);
}
