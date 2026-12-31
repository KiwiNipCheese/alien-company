#pragma once
#include <string>

// PROGRESSION.ais, the one file all campaigns of an account share (settings, what is unlocked, statistics, the newest slot). The game reads it once, at its start
// (save manager states 4, 5, 0), and writes it out of memory (39AF70) with every save. A friend that has played in the host's world and then goes on alone in the
// same process must not write what that world changed: the game does here what it does at its start when the player presses A at the title (38C6B0). It lists the saves
// of the account (states 1 to 4), reads PROGRESSION (5: 3C2CC0 checks its sum and version) and empties and fills every part of it in memory (3B90E0). The list matters as much:
// a friend that was taken into the host's world from the title has never pressed that A, and without the list "Continue Game" and "Load Game" stay grey.
namespace aimp {
enum class OwnProfile { Idle, Reading, Read, Failed };
// Session thread, in the main menu, the save manager at rest. "asked", or why not (then Failed).
const char* OwnProfileReadBack();
// Every session tick until it says true: the mod may load its first world. With [net] read_profile_first the game runs that same beginning before it, once, on both
// sides (progress_guard.h Start): the host's list of saves and newest slot are true then, and both play with their own settings.
bool OwnProfileBeforeFirstLoad();
OwnProfile OwnProfileState();        // follows the reading
bool OwnProfileRests();              // the save manager is there and does nothing
const char* OwnProfileTwinCommand(const std::string& command);   // twin only: twin-profile:mark (a value no file has), twin-profile:skip (the control: nothing is read back), twin-profile:list
std::string OwnProfileJson();
}
