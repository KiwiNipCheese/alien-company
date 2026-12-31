#pragma once
#include <cstdint>
#include <string>

// The host's own player loads a save while a partner is connected. For a while that ended the session and restarted the
// host's game. 38C910 is the native function that reads a checkpoint (by name; 39AED0 calls it), and 3A8F60 is
// the menus' "load the last save", which mostly restores it from memory instead. Its request waits here, some frames long, until the partner's copy is removed and its catalogs are reserved for the
// next world (load_channel.cpp Suspended); then it runs as it came, and the partner joins again in the loaded world.
namespace aimp {
void OwnLoadInstall(uintptr_t base);
void OwnLoadPolicy(bool hold);       // every session tick: this process is a host with a partner, or still removes its copy
bool OwnLoadHeld(uint32_t* heldMs = nullptr);
// The game's own session is over ([[12F0C88]+48]+8 = 5: a death or the level's GameOver entity): its menu asks for the last save.
bool OwnLoadGameOver();
bool OwnLoadRun(const char* why);    // the held request runs now; false: none, or the save manager refused it
// The way to the title waits in the same place: "Quit to Main Menu" (393880) and the end of the campaign (the CATHODE interface's own request, 10FD70). Until 0.10.29
// the level went with the partner's copy in it: the copy could not be removed in the menu any more, and the next load stood still.
// No world follows it: OwnLoadTitle() says so while it is held.
bool OwnLoadTitle();
bool OwnLoadTitleGiveUp(const char* why);   // the copy never goes: this player stays in the world. False: nothing held, or the credits, which have no world to stay in
uint32_t OwnLoadMenuQuits();         // how often this player has asked for the main menu by its own hand, held or not
void OwnLoadTitlePolicy(bool hold);  // the same for the way to the title alone: on the friend's machine, too, as long as the partner's copy is there
bool OwnLoadHoldCredits(void* levels, void (*go)(void*));   // false: nothing to wait for, the request passes
void OwnLoadPhaseLate();             // Session tick: no such pass has come for a second (a world something still holds): it runs from here
// The other checkpoint slot than `current`, if this game has written both itself since the title was last left: an earlier save of the same campaign. -1: not known.
int OwnLoadOlderSlot(int current);
void OwnLoadPhase();                 // the scripts' own thread: a title request that may go runs here
std::string OwnLoadJson();
}
