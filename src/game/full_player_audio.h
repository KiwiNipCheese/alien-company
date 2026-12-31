#pragma once
#include <cstdint>
#include <string>

// The other player's native copy as a sound source on this PC ([spawn] remote_sound).
//
// The copy is a THE_PLAYER body. Its sound component was built as the local player's
// (Character_Type PLAYER1: footsteps, foley, breathing and death stings authored 2D,
// several carrying SetState/RTPC actions on the listener's mix), so the partner was
// heard inside your head at any distance and flipped your crouch/hiding/death mix.
//
// positional (default):
//  * At creation the copy's component takes Character_Type PLAYER2, the value the
//    engine's own constructor 391030 gives a player it does not own: footsteps resolve
//    to the NPC branch, positioned and occluded at the copy.
//  * Events posted on the copy's sound objects pass only if the generated table
//    (full_player_audio_events.h, tools/gen_copy_sound_events.py) lists them: 3D
//    content and object-scoped actions. 2D player content and mix setters are dropped.
//  * Sound, SoundSetState and global SoundSetRTPC entities of the copy's private
//    hiding graphs (receiver and hiding kill) do not reach the listener.
//  * Sound entities of the copy's private weapon/tool slot graphs play what an armed
//    NPC plays (their object is switched to Security_Guard by the script, since
//    FilterIsLocalPlayer rejects the copy); the player's 2D-only weapon foley
//    (reload, shell drop) and Weapon_Type-style mix setters are dropped.
// native: unchanged engine behaviour.
// See full_player_audio_policy.h for the retail evidence.
namespace aimp {
// Once, from FullPlayerCopyInstall. Never required by the copy itself.
bool FullPlayerAudioInstall(uintptr_t base);
// Full native factory return of the copy (FullPlayerCopyFactoryExit), before the
// ownership windows attach: applies PLAYER2 to its component.
void FullPlayerAudioCopyCreated(uintptr_t body);
// One positioned event of the generated table on the copy's BODY object, for a sound the copy's own animation has only in 2D (the partner's
// cupboard). Goes to the sound engine alone: what the AI hears is published elsewhere (1772F0, 574D0). The playing id; 0: nothing plays.
// control (twin evidence): an id no bank has, which must give 0, so that a playing id proves the event's bank is loaded.
// flat: a 2D event is wanted all the same, one recording without mix actions, for a partner close by (locker_presentation.h Voice::Authored).
uint32_t FullPlayerAudioPostOnCopy(uint32_t event, bool control = false, bool flat = false);
std::string FullPlayerAudioJson();
// A Sound entity about to be started for the partner's use of a device (full_player_traversal.cpp): for the next seconds its plays are
// counted, and whether the sound engine took them (a playing id). Changes nothing about the sound.
void FullPlayerAudioWatch(uintptr_t soundEntity);
// This Sound entity stays silent for `ms` from now, whoever starts it (container_doors.cpp: a 2D recording of a partner far off). 0: no longer.
void FullPlayerAudioSilence(uintptr_t soundEntity, uint32_t ms);
struct FullPlayerAudioWatched { uint32_t plays = 0, posted = 0, lastEvent = 0; };
FullPlayerAudioWatched FullPlayerAudioWatchedPlays();
}
