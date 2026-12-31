#pragma once
#include <cstdint>
#include <string>

// The other player's flashlight on its native copy.
//
// The local torch is CATHODE script: 1AC390 writes the local player's body+2BA from
// the global input singleton, and the light is Required_Assets\Player_Torch_Light,
// the whole player-torch system (global torch events, Master_1, battery drain,
// VariableThePlayer attachment). The copy's controller+156C IS the local player's
// light (its create request is the local recipe, request +4 -> 39DE70 param_3[0]),
// so the copy's own TorchOn/TorchOff must never run: its body+2BA stays untouched.
//
// Instead the source's body+2BA travels as a level bit in the PLR State (byte 125)
// and, in the CATHODE frame pass (52CE20, trigger_phase.h), this module keeps a
// private instance of Required_Assets\Helmets\Alien_Lights (three LightReference
// spots, no script; private_hiding_graph lease owned by the local player). Its spots
// are lit from the moment they exist and ignore light_switch_on/off, so the switch is
// the placement (4BC500, the setter 3ABFB0 ends with; 3x4 = the transposed D3D
// matrix 62EBE0 builds): the warm spot sits 0.30 m in front of and 0.15 m below the
// copy's replicated eye, pointing along the replicated aim, while the partner's torch
// is on; otherwise every spot is parked 5 km below the level.
// Twin: the host's view +15.8 mean luma with the
// client's torch on (its own torch +3.1).
//
// NPC perception: the director's torch reads (31B140 at 31B332, 331BE0 at
// 33203F) both take the selected player from 38BAF0, the local player only.
// They are not changed here.
namespace aimp {
// CATHODE frame pass only (door_trace.cpp ProcessTriggers, deferred phases).
void FullPlayerTorchForget(bool newWorld);   // game/partner_leftovers.h: a light that failed for good is left where it is, the next copy gets its own
bool FullPlayerTorchRetired();   // no private light of a copy is alive or being retired
void FullPlayerTorchPhase(uintptr_t base,void* manager,unsigned mode);
std::string FullPlayerTorchJson();
}
