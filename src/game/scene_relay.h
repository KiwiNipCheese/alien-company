#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Host-decided story scenes ([net] scene_relay, SCN1 net/scene_wire.h; scene_catalog.h).
//
// A CAGEAnimation (object 0x50 bytes: primary vtable EA8BF8, interface EA8840 at +1C; factory type
// [1352070], creator 248210 -> 241080) starts through its interface's start method +28C = 242AF0
// (thiscall: interface, TriggerInfo handle*, message*; ret 8; false while +38 (its animation resource) is
// -1 or the playing instance +44 refuses). The hook observes every start; a catalog "host" scene (its
// start reached from an NPC command chain only the host runs, e.g. M07_Scene01) is, with scene_relay on:
//   host:   started natively (its own script), then relayed with the beat's leader (story_triggers.h
//           StoryTriggersLeader: the player whose story volume of the scene's composite fired last);
//   client: started from the relay in the 52CE20 frame pass through the same +28C with an owned callback
//           (526FF0 kind 0x4000000) bound to the scene itself, as a script link would; its own native
//           start of a scene the host already started is refused (one run per machine).
// Camera: each machine passes the scene's camera outputs (scene_catalog.h cameras: every link a camera)
// only when its own player led the beat or stood within 12 m of the leader at the start; otherwise the
// 4BE0D0 output hook (player_hiding_native.cpp PrivateOutput) drops them, so a far player's view is never
// taken. Status block "scenes": per scene starts, outputs, the camera decision, entity state, relay.
void SceneRelayInstall();
// From the 4BE0D0 output hook: true drops that output (a camera output of a scene not this player's).
bool SceneRelayOutput(uintptr_t entity,uint32_t key);
// Census of how a host scene's start reads the player (full_player_thrown.cpp: 3866E0 callers and the
// VariableThePlayer provider entities read while a host scene's start runs on this thread).
bool SceneRelayStarting();
// VariableThePlayer provider scope (full_player_thrown.cpp BeginProvider): a running scene that is not this machine's
// player's answers its player tracks (and every reader of the same VariableThePlayer, e.g. its weapon holster binds)
// with the leader's copy, so its timeline animates the copy, never this machine's own player.
bool SceneRelayPlayer(uintptr_t variable,uintptr_t& body);
// The next start of this scene (within a second and a half) is the partner's: its body plays the player's part. Without a partner's body it does not start at all.
void SceneRelayPartnerPlays(uint32_t leaf,uint32_t parent);
// The same scope, every read: tells a scene that has this machine's player (watched to its end, see Watch) from a prop's.
void SceneRelayPlayerRead(uintptr_t variable);
void SceneRelayNotePlayerRead(uint32_t callerRva,uintptr_t variable);
void SceneRelayTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay);
bool SceneRelayReceive(uint64_t sender,const uint8_t* data,unsigned size);
void SceneRelayReset();
// 52CE20 after-original, outside immediate triggers: the client's relayed starts.
void SceneRelayPhase(uintptr_t base,void* manager,unsigned mode);
std::string SceneRelayJson();
const char* SceneRelayRunning();   // the name of a host-decided story scene that plays here, for its own length; nullptr: none
}  // namespace aimp
