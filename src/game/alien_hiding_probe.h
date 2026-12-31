#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// What the host's Alien does while it hunts a hidden player (read-only twin
// evidence).
//
// The HIDING_PLAYER job (type 6, vtable ED7458) picks its next search task in
// its selection step 36E2A0 (vt+3C, the wrapper of the systematic search core
// 36B9B0). The probe hooks that step (after the original) and records, per
// local Alien (spec+4 == 1, spec+1F): the selected task (its kind +10, its
// point +28), the candidates it chose from (the area list +A30: node+4 the
// task, node+10 the job's visit table index), the job's kind-6 timer (+94,
// expiry +98) and its age (+B8). The Alien's own tree visit (npc_target.cpp)
// adds job changes ([[[body+34DC]+424]+4], type +C), action changes (body+36C
// vtable) and logic-flag changes (body+423C). Status block "alienHiding".
void AlienHidingProbeInstall();
void AlienHidingProbeVisit(uintptr_t executor,uint32_t argument);
std::string AlienHidingProbeJson();
}
