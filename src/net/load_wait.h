#pragma once
#include <cstdint>
#include <string>

// [net] wait_for_friend (host): the policy is net/load_wait_policy.h, the native halt PauseNativeHalt (game/pause_native.h).
namespace aimp {
// Load channel, every tick on the host: whether its world should stand still for the friend's load.
void LoadWaitAsk(bool wait);
// This game entered a level that is being carried by image (host: switched; client: loaded): the world time that passes
// until both play is counted (status loadWait.worldRanMs).
void LoadWaitLevelEntered();
// Session::Tick, every Present, before any early return.
void LoadWaitTick(bool gameplayReady);
bool LoadWaitHolding();
uint32_t LoadWaitMs();     // for how long (0: not)
// twin-load-wait-cancel: the host player's key.
const char* LoadWaitCancel();
std::string LoadWaitJson();
}
