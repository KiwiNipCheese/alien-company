// The copy's occupied-spot search flare gate and the director's exposure math.
#include "game/hiding_search_flare_policy.h"
#include "game/alien_director_policy.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>

namespace {
// A tiny entity graph: allocation +12 -> entity, entity +8 -> parent allocation, +12 -> id.
std::map<uintptr_t,uint32_t> memory;
uint32_t Word(uintptr_t at){const auto i=memory.find(at);return i==memory.end()?0:i->second;}
void Node(uintptr_t allocation,uintptr_t entity,uintptr_t parent,uint32_t id){memory[allocation+12]=uint32_t(entity);memory[entity+8]=uint32_t(parent);memory[entity+12]=id;}
}
int main(){
    namespace h=aimp::hiding_search_flare;
    // branch (alloc 0x1000) -> intro, Randomise, Combi -> High flare -> anim; StartedLockerSearch.
    Node(0x1000,0x1100,0x0900,0x57E3ABD8);
    Node(0x2000,0x2100,0x1000,h::Intro);Node(0x3000,0x3100,0x1000,h::Randomise);Node(0x4000,0x4100,0x1000,h::Combi);
    Node(0x5000,0x5100,0x4000,0xF95ACB65);Node(0x6000,0x6100,0x5000,0xFC67532B);Node(0x7000,0x7100,0x1000,h::StartedLockerSearch);
    Node(0x8000,0x8100,0x1000,h::EndOfSearchJob);Node(0x9000,0x9100,0x0900,h::Combi);  // the unselected branch's Combi
    auto d=[](uintptr_t e){return h::Describe(e,0x1000,Word);};
    assert(d(0x4100).child&&d(0x4100).combi&&!d(0x6100).child&&d(0x6100).combi&&d(0x5100).combi&&!d(0x2100).combi);
    assert(!d(0x9100).child&&!d(0x9100).combi&&!d(0x1100).combi);
    assert(h::Classify(d(0x2100),d(0x3100))==h::Link::Offer&&!h::Allowed(h::Link::Offer));
    assert(h::Classify(d(0x3100),d(0x4100))==h::Link::Decide&&h::Allowed(h::Link::Decide));
    assert(h::Classify(d(0x6100),d(0x5100))==h::Link::Internal&&h::Allowed(h::Link::Internal));
    assert(h::Classify(d(0x5100),d(0x4100))==h::Link::Internal);
    assert(h::Classify(d(0x4100),d(0x7100))==h::Link::Searched&&!h::Allowed(h::Link::Searched));
    assert(h::Classify(d(0x4100),d(0x8100))==h::Link::Finished&&!h::Allowed(h::Link::Finished));
    // Never into the other branch, never from the Combi's inside to the branch.
    assert(h::Classify(d(0x6100),d(0x9100))==h::Link::Other&&h::Classify(d(0x6100),d(0x7100))==h::Link::Other);
    assert(h::Classify(d(0x2100),d(0x4100))==h::Link::Other);

    // The private flare task's placed point (the task at the Combi's offset from
    // the world origin, 52 m from the copy in the CHSV01 start cupboard).
    {const float copy[3]{-23.64f,12.73f,-43.09f},stale[3]{-0.01f,-1.01f,1.69f};
     // The branch anchor (world-aligned axes, translation).
     const float anchor[12]{1,0,0,-23.66f, 0,1,0,13.76f, 0,0,1,-43.40f};
     float placed[3]{};
     // The FlareTask entity still reads the origin frame: the anchor decides.
     assert(h::TaskPoint(stale,anchor,copy,placed));
     assert(std::abs(placed[0]-(-23.668f))<.01f&&std::abs(placed[1]-12.753f)<.01f&&std::abs(placed[2]-(-41.712f))<.01f);
     assert(h::Distance(placed,copy)<2.f&&h::TaskStale(stale,placed)&&!h::TaskStale(placed,placed));
     // The entity's own world point at the cupboard wins.
     const float entity[3]{-23.67f,12.75f,-41.70f};float own[3]{};
     assert(h::TaskPoint(entity,anchor,copy,own)&&own[0]==entity[0]&&own[2]==entity[2]);
     // A yawed anchor rotates the offset: 180 degrees about y puts the flare behind the branch origin.
     const float yawed[12]{-1,0,0,0, 0,1,0,0, 0,0,-1,0};float behind[3]{};h::Place(yawed,h::CombiOffset,behind);
     assert(std::abs(behind[2]-(-1.68795f))<1e-4f&&std::abs(behind[0]-.00766754f)<1e-4f);
     // Neither source at the cupboard (an unplaced branch): no point.
     const float identity[12]{1,0,0,0, 0,1,0,0, 0,0,1,0};assert(!h::TaskPoint(stale,identity,copy,placed));}

    namespace a=aimp::alien_director;
    const float forward[3]{0,0,1},eye[3]{0,1.6f,0},ahead[3]{0,.75f,3},side[3]{3,.75f,0},behind[3]{0,.75f,-3};
    assert(a::Faces(forward,eye,ahead)&&!a::Faces(forward,eye,side)&&!a::Faces(forward,eye,behind));
    const float zero[3]{};assert(!a::Faces(zero,eye,ahead)&&!a::Faces(forward,eye,eye));
    // dt (1-k) / fill, less what the local camera added; decay (<0) counts as nothing added.
    assert(std::abs(a::TopUp(.03f,.25f,2.25f,0)-.01f)<1e-6f&&std::abs(a::TopUp(.03f,.25f,2.25f,-.5f)-.01f)<1e-6f);
    assert(std::abs(a::TopUp(.03f,.25f,2.25f,.004f)-.006f)<1e-6f&&a::TopUp(.03f,.25f,2.25f,.02f)==0);
    assert(a::TopUp(0,.25f,2.25f,0)==0&&a::TopUp(.03f,1.5f,2.25f,0)==0&&a::TopUp(.03f,.25f,0,0)==0&&a::TopUp(2,.25f,2.25f,0)==0);
    std::puts("search flare gate and director exposure math passed");
}
