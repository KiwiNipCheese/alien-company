#pragma once
#include <cstdint>
#include <string>
// The glass, the lamp housing and the backpack's small lights of the space suit on the partner ([spawn] remote_suit). They are no part of
// the body: the level hangs Required_Assets\\Helmets\\Spacesuit_LV426_NPC_Visor (1D6BC584: models only, no script) on each NPC's TORSO node, and
// has none to spare. So the copy gets an instance of its own (private_hiding_graph lease, like the torch's) that is put at the drawn torso
// bone every frame with 4BC500, the call the engine moves the player's whole torch with. Only on the suited Taylor (CharacterSpawnCopySuited): the flashback's suits stay as they are.
namespace aimp {
void CopyVisorPhase(uintptr_t base,void* manager,unsigned mode);   // the CATHODE frame pass, beside FullPlayerTorchPhase
void CopyVisorForget(bool newWorld);                               // game/partner_leftovers.h
bool CopyVisorRetired();
std::string CopyVisorJson();
}
