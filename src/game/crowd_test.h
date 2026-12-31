#pragma once
#include <cstdint>
#include <string>

// Twin only: fills a level with its own androids (scenarios spawn_burst_*, spawn_full_join; game/spawn_guard.h).
//   twin-crowd:<n>          the level's next n androids that are not there yet, all in one frame, through their own spawn flag (retail's way, 91D60), round this player
//   twin-crowd-remove:<n>   n of those that have come go again by their own despawn, the newest first
namespace aimp::crowd_test {
const char* Command(const std::string& command);
bool Place(uint32_t leaf, uint32_t parent, float (&at)[3]);      // character_spawn.cpp
void Phase(void* manager, void* entityAssign, void* triggerAssign, void* callback);   // game thread, second_alien.cpp
std::string Json();
}
