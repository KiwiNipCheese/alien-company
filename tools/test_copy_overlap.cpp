// game/copy_overlap.h: the partner's body is not drawn while it stands inside this player's own.
#include "game/copy_overlap.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace aimp::copy_overlap;
int main(){
    const float own[3]={1,2,3},same[3]={1,2,3},near_[3]={1.35f,2,3},beside[3]={1.6f,2,3},above[3]={1,4,3},nan_[3]={std::numeric_limits<float>::quiet_NaN(),2,3};
    assert(Inside(false,own,same,false));                              // an arrival on one spot
    assert(!Inside(false,own,near_,false)&&Inside(true,own,near_,false)); // no flicker between the two limits
    assert(!Inside(true,own,beside,false));                            // one of them has walked
    assert(!Inside(true,own,above,false));                             // another floor
    assert(!Inside(true,own,same,true));                               // spectating
    assert(!Inside(true,own,nan_,false));                              // a place that cannot be read: drawn
    std::puts("copy_overlap ok");
}