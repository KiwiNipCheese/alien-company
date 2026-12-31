#pragma once
#include <cstdint>
#include <string>
// Whether a player has to stand up where it fell (stand_inside_policy.h, [net] stand_up_inside). Frame pass, CATHODE section held.
namespace aimp {
enum class StandInside : uint8_t { None, Looking, No, Yes };
void StandInsideWatch(uintptr_t base, void* manager);                                   // every pass: which doors become locked
StandInside StandInsideAsk(uintptr_t base, void* manager, const float fell[3], const float partner[3]);   // again until it is No or Yes; Looking for some seconds at most
void StandInsideForget();                                                             // the next question is a new one
// Host: a friend's body was lost here and nobody is back yet. Its way in is looked at every 10 s; Place: the point the friend has to come back to instead of beside the host.
void StandInsideLost(uintptr_t base, void* manager, const float* place, const float own[3]);
bool StandInsidePlace(float out[3]);
std::string StandInsideJson();
}
