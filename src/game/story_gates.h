#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Story gates on VariableThePlayer ([ownership] story_gate_copy, host only).
//
// M07's conversation gates read "the player" through VariableThePlayer entities: the front-desk
// and corridor Thinkers' PositionDistance (NPC to VariableThePlayer <= 3 m starts / pauses the
// SpeechScript), Convo membership (FrontDesk, FrontDesk_1) and the corridor Joe's CMD_Idle
// target_to_face. Every read of such an entity goes through the VariableThePlayer providers
// 931A0/93220/93240/93450 -> 3866E0 (the host's own user), so on the host they only ever saw the
// host's player. Each entity of the generated story_gate_catalog.h (one consumer each, no bind,
// Speech line or teleport) answers here the player nearer to its NPC: the host's player or the
// client's copy (0.5 m hysteresis, so a Convo member never flaps). The full_player_thrown.cpp
// provider scope (BeginProvider, the view-cone pattern) asks this for every VariableThePlayer it
// does not own; false = retail.
//
// The volumes that start those Thinkers are trigger class SE (trigger_policy.h): with the switch
// on the copy's enter passes on the host and is relayed, and the client replays it with its own
// player, so its own script gates the same conversation on its own player.
bool StoryGatePlayer(uintptr_t entity,uintptr_t& body);
std::string StoryGatesJson();
// The answer for one read: `copy` the current one, distances to the gate's nearest NPC (no host
// player: a huge host distance). Switches only past the hysteresis.
constexpr float kStoryGateHysteresisM=0.5f;
inline bool StoryGateCopyNearer(bool copy,float hostDistance,float copyDistance){
    return copy?!(hostDistance+kStoryGateHysteresisM<copyDistance):copyDistance+kStoryGateHysteresisM<hostDistance;
}
}
