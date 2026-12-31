#pragma once
// npc_target.cpp's 0A3D0 detour asks npc_tension.cpp whether a read is the music's (2BCEA0); never here.
#include "game/npc_tension.h"
namespace aimp {
bool NpcTensionSelectSite(uintptr_t){return false;}
void* NpcTensionSelected(void*,void* result){return result;}
}
