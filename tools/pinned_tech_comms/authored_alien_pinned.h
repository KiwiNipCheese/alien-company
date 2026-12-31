#pragma once
// FROZEN copy of the hand-pinned TECH_COMMS table this file replaced, kept only for
// tools/test_level_manifest.cpp, which asserts the generated TECH_COMMS manifest reproduces it byte for byte.
#include "game/npc_position_native.h"
namespace aimp::pinned::authored_alien {
// Direct M07 Xenomorph, not the explicitly backstage or later M30 actors.
// Verified TECH_COMMS full hierarchy; hash uses native ShortGuid.Combine.
inline constexpr npc_position_native::Authored Candidate{0xB360341C,0x183B2F86,
    {6,{0x4AF05BFE,0x7560F209,0x6B437243,0x0E1D6202,0xDD350CAA,0xB360341C}}};
// [spawn] alien_entry = reception (config.h): TECH_COMMS's own front-stage Alien entry next to the
// CHSV01 arrival, the authored transform of MISSIONS_Comms_2/M30_Pt01/Xenomorph_NPC_3 (BF29B64F,
// position <4.5022, 13.7521, -21.0939>, yaw -180 deg): M30 spawns its hunting Alien there (LogicOnce_45),
// out of the Iris_1 vent. The M07 Xenomorph's own authored position is the world origin, which at
// CHSV01 lies outside the players' area. x, y, z, yaw (radians).
inline constexpr float ReceptionEntry[4]{4.5022f,13.7521f,-21.0939f,-3.14159265f};
}
