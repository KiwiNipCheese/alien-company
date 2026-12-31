#include "game/clone_velocity.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
int main() {
    using namespace aimp;
    float origin[3]={10,2,-30}, p[3]={10,2,-30}, native[4]={0,-0.1f,0,123};
    float axis[2]={1,0}, out[4]={77,77,77,77};
    assert(CloneVelocity(1000,0.016f,origin,p,native,axis,out)==VelocityDecision::Observe);
    assert(out[0]==77);
    for(unsigned ms=2000;ms<10000;ms+=16) {
        assert(CloneVelocity(ms,0.016f,origin,p,native,axis,out)==VelocityDecision::Drive);
        assert(std::hypot(out[0],out[2])<=0.40001f);
        assert(out[1]==native[1] && out[3]==native[3]);
        p[0]+=out[0]*0.016f; p[2]+=out[2]*0.016f;
        assert(std::fabs(p[0]-origin[0])<0.7f && p[2]==origin[2]);
    }
    assert(std::fabs(p[0]-origin[0])<0.02f);
    assert(CloneVelocity(10000,0.016f,origin,p,native,axis,out)==VelocityDecision::Stop);
    assert(CloneVelocity(2500,0,origin,p,native,axis,out)==VelocityDecision::Stop);
    assert(CloneVelocity(2500,0.5f,origin,p,native,axis,out)==VelocityDecision::Stop);
    p[0]=origin[0]+2;
    assert(CloneVelocity(2500,0.016f,origin,p,native,axis,out)==VelocityDecision::Stop);
    p[0]=origin[0]; p[1]=origin[1]+0.6f;
    assert(CloneVelocity(2500,0.016f,origin,p,native,axis,out)==VelocityDecision::Stop);
    p[1]=origin[1]; axis[0]=3;
    assert(CloneVelocity(2500,0.016f,origin,p,native,axis,out)==VelocityDecision::Stop);
    axis[0]=1; native[0]=std::numeric_limits<float>::quiet_NaN();
    assert(CloneVelocity(2500,0.016f,origin,p,native,axis,out)==VelocityDecision::Stop);
    puts("clone velocity: bounded out-and-back, unchanged Y/W, deadline, dt/identity-independent numeric guards PASS");
}
