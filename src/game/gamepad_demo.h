#pragma once
#include <cstdint>
#include "game/character_spawn.h"
namespace aimp {
struct NpcIdleSnapshot {
    bool available=false,active=false; const char* state="idle";
    uint32_t id=0,generation=0,remainingMs=0,branchHits=0;
    uintptr_t body=0;
};
const char* NpcIdleBegin(uintptr_t actor,uint32_t id,uint32_t generation);
void NpcIdleStop();
NpcIdleSnapshot NpcIdleRead();
struct GamepadDemoSnapshot {
    bool active=false,pending=false; const char* state="idle";
    uint32_t id=0,branches=0,actions=0,remainingMs=0; float distance=0;
};
void GamepadDemoInstall();
const char* GamepadDemoStart(const CharacterSpawnSnapshot& spawn);
void GamepadDemoStop();
void GamepadDemoTick(uintptr_t actor);
void GamepadDemoPoll();
bool GamepadDemoBusy();
GamepadDemoSnapshot GamepadDemoRead();
}
