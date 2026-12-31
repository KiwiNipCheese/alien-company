#pragma once
// Where a client joining a host's running world arrives (game/join_arrival.h). Pure policy, no
// native calls: the navmesh is reached through `Snap` (the engine's findNearestPoly 448720 under a
// standing-player filter: admittance PLAYER, no off-mesh links, height class 0, markup Normal only,
// so vents (Backstage), crawlspaces (height 1) and closed doors' barrier polys never count).
//
// The fresh image puts the joining client's player where the host stands (inside its body, or in
// its cupboard). The host picks a point near itself instead, every point a standing player can be on:
//  1. the anchor: the host's own position snapped to the navmesh when it stands normally (not hidden,
//     not crouched), else the newest point of its own recent trail (where it last stood normally:
//     in front of the cupboard it hides in, below the vent it crawls in);
//  2. a ring around the anchor (1.5..3 m, 12 directions starting behind the host) whose straight line
//     from the anchor stays on the navmesh every StepM (no wall, gap or ledge between them);
//  3. else the newest trail point that snaps, MinHostM..MaxTrailM from the host (the host walked it);
//  4. else nothing: the client keeps the image's position.
// Every candidate is at least MinHostM (horizontal) from the host's own root.
#include <cmath>
#include <cstdint>

namespace aimp::join_arrival {
struct Vec {float x=0,y=0,z=0;};
enum class Source : uint8_t {None,Ring,Trail};
inline const char* SourceName(Source s){
    switch(s){case Source::Ring:return "ring";case Source::Trail:return "trail";default:return "none";}}
constexpr float MinHostM=1.2f;           // from the host's root, horizontally
constexpr float MaxTrailM=10.f;          // a trail point farther than this is not "near the host"
constexpr float TrailSpacingM=0.75f;     // trail points are at least this far apart
constexpr float StepM=0.25f;             // line check sample spacing
constexpr float StepRiseM=0.45f;         // the most the floor may rise or fall between two samples
constexpr float MaxRiseM=1.5f;           // candidate vs anchor height
constexpr float RingRadii[]={1.5f,2.0f,2.5f,3.0f};
constexpr unsigned RingDirections=12;
constexpr Vec AnchorExtent{0.5f,1.0f,0.5f},TrailExtent{0.3f,1.0f,0.3f},HiddenExtent{1.0f,1.5f,1.0f},
              SampleExtent{0.05f,1.0f,0.05f},CandidateExtent{0.1f,0.5f,0.1f};
constexpr unsigned TrailCapacity=32;
inline bool Finite(Vec v){return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z)&&
    std::fabs(v.x)<100000.f&&std::fabs(v.y)<100000.f&&std::fabs(v.z)<100000.f;}
inline float HDist(Vec a,Vec b){return std::hypot(a.x-b.x,a.z-b.z);}

// The host's recent standing positions, newest last. Reset on a new world (generation).
struct Trail {
    Vec points[TrailCapacity];unsigned count=0,next=0;uint32_t generation=0;
    void Reset(uint32_t g){count=next=0;generation=g;}
    const Vec& Newest(unsigned age) const {return points[(next+TrailCapacity-1-age)%TrailCapacity];} // age < count
    // A normally standing host at `p`: kept once it is TrailSpacingM from the newest point.
    bool Note(uint32_t g,Vec p){
        if(g!=generation)Reset(g);
        if(!Finite(p))return false;
        if(count&&HDist(Newest(0),p)<TrailSpacingM&&std::fabs(Newest(0).y-p.y)<0.5f)return false;
        points[next]=p;next=(next+1)%TrailCapacity;if(count<TrailCapacity)++count;return true;
    }
};

struct Result {
    Source source=Source::None;Vec point,anchor;bool anchored=false;unsigned probes=0;const char* reason="not_chosen";
};

// Snap(p, extent, out): the nearest standing-player navmesh point within the box, false if none.
template<class Snap> struct Chooser {
    Snap& snap;unsigned probes=0;
    bool At(Vec p,Vec extent,Vec& out){++probes;return snap(p,extent,out);}
    // a -> b stays on the navmesh: every StepM sample snaps within SampleExtent (horizontally on
    // the line) and the floor never jumps more than StepRiseM between samples.
    bool Line(Vec a,Vec b,Vec& end){
        const float d=HDist(a,b);const unsigned n=d<=0.f?1u:unsigned(std::ceil(d/StepM));
        Vec prev=a;
        for(unsigned i=1;i<=n;++i){const float t=float(i)/float(n);
            Vec s{a.x+(b.x-a.x)*t,prev.y,a.z+(b.z-a.z)*t},q;
            if(!At(s,SampleExtent,q)||std::fabs(q.y-prev.y)>StepRiseM)return false;
            prev=q;}
        end=prev;return true;
    }
};
template<class Snap>
Result Choose(Vec host,float hostYaw,bool hostStanding,const Trail& trail,Snap snap){
    Result r;Chooser<Snap> c{snap};
    if(!Finite(host)){r.reason="host_position_invalid";return r;}
    Vec anchor;bool anchored=false;
    if(hostStanding)anchored=c.At(host,AnchorExtent,anchor);
    for(unsigned age=0;!anchored&&age<trail.count;++age)anchored=c.At(trail.Newest(age),TrailExtent,anchor);
    if(!anchored)anchored=c.At(host,HiddenExtent,anchor);
    if(!anchored){r.probes=c.probes;r.reason="host_not_on_navmesh";return r;}
    r.anchor=anchor;r.anchored=true;
    // 2. the ring, starting behind the host, alternating sides.
    const float pi=3.14159265f,behind=std::isfinite(hostYaw)?hostYaw+pi:pi;
    for(float radius:RingRadii)
        for(unsigned k=0;k<RingDirections;++k){
            const int step=int((k+1)/2)*((k&1)?1:-1);
            const float angle=behind+float(step)*2.f*pi/float(RingDirections);
            const Vec target{anchor.x+radius*std::sin(angle),anchor.y,anchor.z+radius*std::cos(angle)};
            Vec end;
            if(!c.Line(anchor,target,end)||HDist(end,host)<MinHostM||std::fabs(end.y-anchor.y)>MaxRiseM)continue;
            r.source=Source::Ring;r.point=end;r.probes=c.probes;r.reason="ring_point_on_navmesh_line";return r;
        }
    // 3. the host's own trail.
    for(unsigned age=0;age<trail.count;++age){const Vec& p=trail.Newest(age);Vec q;
        const float d=HDist(p,host);
        if(d<MinHostM||d>MaxTrailM||!c.At(p,TrailExtent,q)||HDist(q,host)<MinHostM)continue;
        r.source=Source::Trail;r.point=q;r.probes=c.probes;r.reason="host_trail_point";return r;}
    r.probes=c.probes;r.reason="no_navmesh_point_near_host";return r;
}
}
