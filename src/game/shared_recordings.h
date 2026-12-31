#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// What one player plays at a terminal, a recorder or a Nostromo log, the other hears as well ([net] share_recordings; net/recording_wire.h, REC1).
// Read out of the game's dialogue manager, played here on an object of the mod's own in the sound engine: the same event, never further than 2 m from
// the listener, with its subtitles. A recording of this player's own always wins; no archive entry is made (it would count for a Steam achievement).
void SharedRecordingsBefore(uint32_t event);                        // the same, before the engine has it: an own recording ends the partner's
void SharedRecordingsPosted(uint32_t event, uint32_t playing);      // full_player_audio.cpp PostHook: every event the engine has taken
void SharedRecordingsPhase();                                       // door_trace.cpp ProcessTriggers (game thread): the subtitle
void SharedRecordingsTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool SharedRecordingsReceive(uint64_t sender, const uint8_t* data, unsigned size);
void SharedRecordingsReset();
std::string SharedRecordingsJson();
}  // namespace aimp
