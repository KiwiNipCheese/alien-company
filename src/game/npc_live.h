#pragma once
#include <cstdint>
#include "game/npc_live_observation.h"
namespace aimp {
struct NpcLiveSnapshot {
    bool installed=false,active=false;const char* state="idle";
    uintptr_t body=0;uint32_t id=0,generation=0,remainingMs=0;
    uint64_t schedulerCalls=0,arg0=0,arg1=0,argOther=0,contextSamples=0,readFailures=0,changes=0;
    NpcObservation before{},after{};
};
void NpcLiveInstall();
const char* NpcLiveBegin(uintptr_t actor,uint32_t id,uint32_t generation);
void NpcLiveStop();
void NpcLivePoll();
NpcLiveSnapshot NpcLiveRead();
}
