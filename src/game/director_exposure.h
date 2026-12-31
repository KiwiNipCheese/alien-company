#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// The friend's own exposure to the host's Alien ("DXP1"; net/director_exposure_wire.h).
//
// Client probe: the menace manager update 2FBEB0 also runs on the client's held
// replica of the Alien, where it feeds
// nothing. From that update (alien_perception.cpp MenaceUpdate) the probe runs
// retail's exposure leaves for the client's own player and camera on a private
// shadow menace object (+1D0 = the replica body, its own three ray handles
// +190..+198, poll stamp +1E8, latch +1F0, sticky +1F3, seen stamp +1EC):
// 2CEC00 range (k = d^2/64, 8 m), 2CEC70 frustum (three points of the Alien in
// the local camera), 2CEFA0 (poll the three async rays) and 2CF080 (issue them
// from the local camera), in 2FBEB0's order. The replica's own menace object is
// never touched. Session tick: the result goes to the host as DXP1.
//
// Host: the latest DXP1 report per Alien script pair, from the bound copy's peer.
void DirectorExposureProbe(uintptr_t replicaMenace);
struct DirectorExposureReport {
    bool live=false,fresh=false,seen=false,inRange=false,onScreen=false,raysClear=false;
    float k=1.f;uint32_t ageMs=0;
};
DirectorExposureReport DirectorExposureLatest(uint32_t pair0,uint32_t pair1);
void DirectorExposureTick(uint64_t authority,const uint64_t* admitted,unsigned count);
bool DirectorExposureReceive(uint64_t sender,const uint8_t* data,unsigned size);
void DirectorExposureReset();
std::string DirectorExposureJson();
}
