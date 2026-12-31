#pragma once
#include "net/level_state.h"
#include <string>

// The native side of the shadow run (net/level_state.h): the game's own save and load functions for the three things a level takes
// over from the last one, called in the frame trigger phase directly before the game is asked for its next level (39A650), under the
// CATHODE section, with the image buffer, its writer/reader state and the save counter put back afterwards (as fresh_checkpoint.cpp
// does with the buffer). Emulated on two dumps:
namespace aimp::level_state {
bool NativeAvailable();
// Session thread, before the switch is queued: what AtSwitch is to do. One of the two; a new switch replaces an older order.
void ArmCapture();                    // host: write this game's state
void ArmApply(Frozen&& state);        // friend: take the host's over
void Disarm();
// session_guards.cpp RunTransitionSwitch, section held, the destination found, 39A650 not called yet.
// destination: its name as the level manager has it.
void AtSwitch(uintptr_t base,const char* destination);
// Same place, before AtSwitch, on both sides: no picture of another level is restored into `destination` (mission_picture.h).
void PictureAtSwitch(uintptr_t base,const char* destination);
std::string PictureJson();
// Same place, after PictureAtSwitch and before AtSwitch, for a switch whose exit script did not run in this game: the arrival number
// (Global.SpawnPositionNumber) for the way from `from` to `destination` (arrival_numbers.h). With one the next level has no place for,
// nobody is ever spawned there and the load never ends.
void ArrivalByName(uintptr_t base,const char* from,const char* destination);
bool TakesOverState();                // friend: AtSwitch will write the host's table, and the host's number with it
// Session thread: the host's captured state, once.
bool TakeCaptured(Frozen& out);
// What became of the last order: "idle", "armed", "captured", "applied", "applied_but_differs", or why not.
const char* NativeState();
// Any time, read only: this game's own values as they are now.
bool ReadRaw(Raw& out);
}