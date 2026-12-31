#pragma once
#include <cstdint>
#include <cmath>

// The occupied cupboard's authored search flare in the copy's private
// Hiding_logic branch. A local hide offers it:
// intro (99446DBB).command_started -> Randomise_WhetherSearchHappens
// (E231BB5F, TriggerRandom) -> Random_1/3/4 allow, Random_2 suspend ->
// SearchFlareHidingSpotCombi_1 (F795390F, composite 34F53778: High/Low flare
// jobs, their FlareTask, job animations and filters). The Alien's HIDING_PLAYER
// job favours that flare (its task point is 1.7 m in front of the door, inside
// the kill Box_1), so it walks into the box of an exposed hider.
// The private graph's link gate (player_hiding_kill_native.cpp LinkTarget)
// allows the decision and every link inside the Combi's own subtree of the
// selected branch. The Combi's outputs to the
// branch (Alien/Human/Android_started -> StartedLockerSearch 1CB57EB8, fin ->
// EndOfSearchJob 8E885088) stay denied: on the host they would start the host's
// own breathing-QTE input monitors. They are counted as the evidence that an
// NPC searched the copy's cupboard.
namespace aimp::hiding_search_flare {
constexpr uint32_t Intro=0x99446DBBu,Randomise=0xE231BB5Fu,Combi=0xF795390Fu;
constexpr uint32_t StartedLockerSearch=0x1CB57EB8u,EndOfSearchJob=0x8E885088u;
// Output parameter ids (the source key of 4BE0D0).
constexpr uint32_t Random2=0xD9DB1E0Fu;  // -> Combi.suspend; Random_1/3/4(/5) -> allow
enum class Link { Other,Offer,Decide,Internal,Searched,Finished };
struct Node {
    uint32_t id=0;
    bool child=false;  // a direct child of the selected private branch
    bool combi=false;  // the Combi itself or a descendant of it, in that branch
};
inline Link Classify(const Node& source,const Node& target){
    if(source.child&&source.id==Intro&&target.child&&target.id==Randomise)return Link::Offer;
    if(source.child&&source.id==Randomise&&target.child&&target.id==Combi)return Link::Decide;
    if(source.combi&&target.combi)return Link::Internal;
    if(source.child&&source.id==Combi&&target.child&&target.id==StartedLockerSearch)return Link::Searched;
    if(source.child&&source.id==Combi&&target.child&&target.id==EndOfSearchJob)return Link::Finished;
    return Link::Other;
}
// The offer itself is drawn by VolumeTick (player_hiding_kill_native.cpp
// FlareOffer): in the private branch intro.command_started fires before the
// receiver publishes the hide, and a late TriggerRandom could undo the draw.
inline bool Allowed(Link link){return link==Link::Decide||link==Link::Internal;}
// The flare's native task (FlareTask, entity vt EA72E0: [[entity+24]], position
// +28, set by 356B30) keeps the world point it read when it was built. The
// private graph spawns at the identity matrix and the receiver only then places
// the branch (4BC500), so the copy's task stayed at the Combi's offset from the
// world origin, (-0.01,-1.01,1.69), 52 m from the copy: the Alien's HIDING_PLAYER job never had it as a
// candidate, so the natural locker search never happened. The task is moved to
// the flare's placed point: the FlareTask entity's own world point (4C2900) when
// it lies at the cupboard, else the branch anchor applied to the Combi's offset
// (its flare children sit at its origin).
constexpr float CombiOffset[3]{-0.00766754f,-1.00669f,1.68795f};
constexpr float kTaskReach=4.f;   // the placed flare lies within this of the hider (1.7 m in front of the door)
constexpr float kTaskMoved=.05f;  // a task this close to its placed point is current
inline float Distance(const float a[3],const float b[3]){
    const float x=a[0]-b[0],y=a[1]-b[1],z=a[2]-b[2];return std::sqrt(x*x+y*y+z*z);}
// m: a 3x4 row-major placement (translation in each row's last column).
inline void Place(const float m[12],const float local[3],float out[3]){
    for(int r=0;r<3;++r)out[r]=m[4*r]*local[0]+m[4*r+1]*local[1]+m[4*r+2]*local[2]+m[4*r+3];}
// The task's placed point; false when neither source lies at the hider's cupboard.
inline bool TaskPoint(const float entity[3],const float anchor[12],const float hider[3],float out[3]){
    for(int i=0;i<3;++i)out[i]=entity[i];
    if(Distance(out,hider)<=kTaskReach)return true;
    Place(anchor,CombiOffset,out);return Distance(out,hider)<=kTaskReach;}
inline bool TaskStale(const float task[3],const float placed[3]){return Distance(task,placed)>=kTaskMoved;}
// Walks an entity's parents (entity+8: the parent's allocation, whose +12 is
// the parent entity; entity+12: its id) up to the branch allocation.
template<class Word> Node Describe(uintptr_t entity,uintptr_t branch,Word word){
    Node n;if(!entity||!branch)return n;n.id=word(entity+12);n.child=word(entity+8)==branch;
    for(unsigned depth=0;entity&&depth<16;++depth){const auto parent=word(entity+8);
        if(!parent)break;
        if(parent==branch){n.combi=word(entity+12)==Combi;break;}
        entity=word(parent+12);}
    return n;
}
}
