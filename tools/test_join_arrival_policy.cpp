// game/join_arrival_policy.h: where a client joining the host's running world arrives, against a
// small synthetic navmesh (axis-aligned floor rectangles; anything else is wall, gap or vent).
#include "game/join_arrival_policy.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <vector>
using namespace aimp::join_arrival;
namespace {
struct Floor {float x0,x1,z0,z1,y=0,slopeX=0;};  // y(x) = y + slopeX * (x - x0)
struct Mesh {
    std::vector<Floor> floors;unsigned calls=0;
    bool operator()(Vec p,Vec e,Vec& out){
        ++calls;bool found=false;float best=1e30f;
        for(const auto& f:floors){
            const float x=std::clamp(p.x,f.x0,f.x1),z=std::clamp(p.z,f.z0,f.z1),y=f.y+f.slopeX*(x-f.x0);
            if(std::fabs(x-p.x)>e.x||std::fabs(z-p.z)>e.z||std::fabs(y-p.y)>e.y)continue;
            const float d=(x-p.x)*(x-p.x)+(z-p.z)*(z-p.z)+(y-p.y)*(y-p.y);
            if(d<best){best=d;out={x,y,z};found=true;}
        }
        return found;
    }
};
bool On(const Mesh& m,Vec p){for(const auto& f:m.floors)if(p.x>=f.x0-1e-4f&&p.x<=f.x1+1e-4f&&p.z>=f.z0-1e-4f&&p.z<=f.z1+1e-4f&&
    std::fabs(p.y-(f.y+f.slopeX*(p.x-f.x0)))<1e-3f)return true;return false;}
Result Run(Mesh& m,Vec host,float yaw,bool standing,const Trail& t={}){return Choose(host,yaw,standing,t,std::ref(m));}
}
int main(){
    const float pi=3.14159265f;
    {   // Open floor: the first ring point, 1.5 m behind the host (yaw 0 faces +z here: behind is -z).
        Mesh m{{{-10,10,-10,10}}};auto r=Run(m,{0,0.05f,0},0,true);
        assert(r.source==Source::Ring&&r.anchored&&std::fabs(r.point.z+1.5f)<1e-3f&&std::fabs(r.point.x)<1e-3f&&On(m,r.point));
        assert(HDist(r.point,{0,0,0})>=MinHostM&&r.probes>1&&r.probes==m.calls);
        // Facing +x: behind is -x.
        r=Run(m,{0,0,0},pi/2,true);assert(r.source==Source::Ring&&r.point.x<-1.4f&&std::fabs(r.point.z)<1e-3f);
    }
    {   // A 1 m corridor along x: only the directions along it stay on the floor.
        Mesh m{{{-10,10,-0.5f,0.5f}}};auto r=Run(m,{2,0,0},0,true);
        assert(r.source==Source::Ring&&On(m,r.point)&&HDist(r.point,{2,0,0})>=MinHostM&&std::fabs(r.point.z)<0.5f);
    }
    {   // A wall: room A (x <= 0) and room B (x >= 0.6) are not connected. Behind the host is room B, 1.5 m away,
        // but the straight line crosses the gap: the point must be in room A.
        Mesh m{{{-4,0,-3,3},{0.6f,5,-3,3}}};auto r=Run(m,{-0.3f,0,0},-pi/2,true);
        assert(r.source==Source::Ring&&r.point.x<=0.f&&On(m,r.point)&&HDist(r.point,{-0.3f,0,0})>=MinHostM);
    }
    {   // A ledge: the floor 1 m lower right behind the host is not a ring point; a gentle ramp is.
        Mesh ledge{{{-4,0,-3,3},{0,4,-3,3,-1.f}}};auto r=Run(ledge,{-0.2f,0,0},-pi/2,true);
        assert(r.source==Source::Ring&&r.point.x<=0.f&&r.point.y==0.f);
        Mesh ramp{{{0,6,-0.4f,0.4f,0,0.3f}}};r=Run(ramp,{0.5f,0.15f,0},-pi/2,true);
        assert(r.source==Source::Ring&&r.point.x>1.9f&&std::fabs(r.point.y-0.3f*r.point.x)<1e-3f);
    }
    {   // A hidden host: its root is inside the cupboard (no navmesh), its trail ends at the cupboard front.
        Mesh m{{{-5,5,-5,1}}};Trail t;
        for(float z=-4;z<=0.81f;z+=0.4f)t.Note(7,{0,0,z});
        const Vec root{0,0.1f,1.6f};auto r=Run(m,root,0,false,t);
        assert(r.anchored&&std::fabs(r.anchor.z-t.Newest(0).z)<1e-3f);
        assert(r.source==Source::Ring&&On(m,r.point)&&HDist(r.point,root)>=MinHostM);
        // Without a trail the cupboard front is still found from the root (HiddenExtent).
        r=Run(m,root,0,false);assert(r.anchored&&r.source==Source::Ring&&HDist(r.point,root)>=MinHostM);
    }
    {   // In a vent far above any floor, with no trail: nothing (the client keeps the image's position).
        Mesh m{{{-5,5,-5,5}}};auto r=Run(m,{0,4,0},0,false);
        assert(r.source==Source::None&&!r.anchored&&!std::strcmp(r.reason,"host_not_on_navmesh"));
    }
    {   // A 1 m closet: no ring point; its own trail (the room it came from, through a door closed since)
        // gives the point; without one, nothing.
        Mesh m{{{-0.5f,0.5f,-0.5f,0.5f},{3,8,-3,3}}};auto r=Run(m,{0,0,0},0,true);
        assert(r.source==Source::None&&!std::strcmp(r.reason,"no_navmesh_point_near_host"));
        Trail t;t.Note(1,{6,0,0});t.Note(1,{4,0,0});t.Note(1,{0.2f,0,0});
        r=Run(m,{0,0,0},0,true,t);assert(r.source==Source::Trail&&std::fabs(r.point.x-4)<1e-3f);
        // Trail points beyond MaxTrailM are not "near the host".
        Trail far;far.Note(1,{11,0,0});Mesh wide{{{-0.5f,0.5f,-0.5f,0.5f},{10.5f,12,-1,1}}};
        r=Run(wide,{0,0,0},0,true,far);assert(r.source==Source::None);
    }
    {   // A hidden host whose cupboard front is a 1 m island: no ring point; the front itself (its trail's
        // newest point, 1.3 m from the root inside) is.
        Mesh m{{{-0.5f,0.5f,-0.5f,0.5f}}};Trail t;t.Note(2,{0,0,0});
        auto r=Run(m,{0,0,1.3f},0,false,t);assert(r.source==Source::Trail&&HDist(r.point,{0,0,1.3f})>=MinHostM);
        r=Run(m,{0,0,1.3f},0,false);assert(r.source==Source::None&&r.anchored);   // no trail: too close
    }
    {   // Trail bookkeeping: spacing, capacity, a new world forgets the old one.
        Trail t;assert(t.Note(1,{0,0,0})&&!t.Note(1,{0.5f,0,0})&&t.Note(1,{0.8f,0,0})&&t.count==2);
        assert(!t.Note(1,{0.8f,0.2f,0})&&t.Note(1,{0.8f,0.6f,0})&&t.count==3);   // a climb counts
        assert(!t.Note(1,{std::nanf(""),0,0}));
        for(unsigned i=0;i<100;++i)t.Note(1,{float(i)+2,0,0});
        assert(t.count==TrailCapacity&&t.Newest(0).x==101.f&&t.Newest(TrailCapacity-1).x==float(102-TrailCapacity));
        assert(t.Note(2,{0,0,0})&&t.count==1&&t.generation==2);
    }
    {   // An invalid host position chooses nothing.
        Mesh m{{{-5,5,-5,5}}};auto r=Run(m,{std::nanf(""),0,0},0,true);assert(r.source==Source::None&&!m.calls);
    }
    std::puts("join arrival policy: ring on the navmesh line, walls/ledges/ramps, hidden host from its trail, vent, closet, trail fallback PASS");
}
