#pragma once
#include <cstdint>
#include <string>

// Cleans what a kill leaves behind when nobody dies of it, and what a save has kept of one ([net] after_kill, default 1; after_kill_policy.h): the sound engine's
// kill mix and death music, the kill camera's blur, the pause of a save station that a load begins anew. It looks at the state itself, not at what
// led to it: so it serves the victim and the watcher, every way down, and every load of a save that already carries it.
namespace aimp {
void AfterKillInstall(uintptr_t base);
void AfterKillPosted(uint32_t event);                          // full_player_audio.cpp: a sound event the engine has taken
void AfterKillPhase(uintptr_t base, void* manager, unsigned mode);   // frame pass (door_trace.cpp), after SpectatePhase
void AfterKillOutput(uintptr_t entity, uint32_t key);          // every script output (player_hiding_native.cpp), CATHODE lock held: a save station is used
bool AfterKillLoses(uintptr_t entity);                         // twin only ([twin] fault = station_timer): this output is swallowed
std::string AfterKillJson();
}