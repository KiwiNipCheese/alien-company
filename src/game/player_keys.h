#pragma once
#include <cstdint>
#include <string>
// Keys that help a player who is stuck ([debug] player_keys, default 1, each PC for itself; the development keys are [debug] hotkeys):
//   Ctrl+F5  to the partner            Ctrl+F6  the partner to me (PKY1: its game moves its own player)
//   Ctrl+F7  fly through walls on/off  Ctrl+F8  back to the last safe place, again: further back     Ctrl+F9  full health, and up again
//   press     Present thread (PlayerKeysPoll), only with the game in front; twin-key:<name> comes in at the same place
//   decide    frame pass 52CE20 (PlayerKeysPhase): what the player is in, where to, the words on the screen, one line in the log
//   move      end of the physics phase 4031B0 (player_keys_gate.h physics): the engine's own reset 3ECCA0 with the wanted place, each step. It moves
//             the body without a sweep, clears "airborne" (+266), the fall time (+1D0) and the speed, and makes the next step's velocity zero (entry
//             +AA, read by 3F6890). So nothing falls and no falling action begins. One that runs already (EAC1C0) counts its height from +98
//             (2588A0): that goes along, so its landing costs nothing.
//   partner   PKY1 Flies: its copy is put where its owner is by the same reset (full_player_copy.cpp), without a correction
// Policy, message and words: game/player_keys_policy.h.
namespace aimp {
void PlayerKeysPoll();
void PlayerKeysPhase(uintptr_t base,void* manager,unsigned mode);
void PlayerKeysTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay);
bool PlayerKeysReceive(uint64_t sender,const uint8_t* data,unsigned size);
std::string PlayerKeysNotice();                  // render/hud_notice.cpp; empty: nothing to say
bool PlayerKeysFlies();
const char* PlayerKeysTwinCommand(const std::string& command);   // twin-key:<teleport|bring|fly|back|heal> | twin-key:move:<right>,<up>,<forward>,<ms>
std::string PlayerKeysJson();
}
