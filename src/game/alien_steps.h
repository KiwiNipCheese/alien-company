#pragma once
#include <cstdint>

// The Alien's footsteps (alien_steps.cpp). Retail AI.exe dde66521..., RVAs:
//   3C71B0  every frame, every character: a foot of the animation comes down -> 39FA90 (copy_steps_policy.h). For an Alien (spec+4 == 1) that is
//   3918E0  one footfall, two posts at once: 19 PLAY_ALIEN_FOOTSTEP and 1A FOOTSTEPS_ALIEN with the ground. So footfalls are counted here, not posts.
// Nothing sends an Alien's step to the friend: each machine makes them from the animation its own Alien body plays.
namespace aimp {
void AlienStepsInstall(uintptr_t base);
void AlienStepsFrame();                                                  // Present, once per frame
void AlienStepsPosted(uint32_t event, uintptr_t object, uint32_t playing, uintptr_t caller);   // every sound post (full_player_audio.cpp)
}
