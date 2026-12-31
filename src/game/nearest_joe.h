#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>
#include <limits>
namespace aimp {
struct JoeTarget {uintptr_t body=0;uint32_t id=0;float position[3]={};float distance=0;};
// Read-only selection from the loaded native registry. Profile kind2 is Android.
// This admits an observation target; it grants no ownership over native requests.
template<class Read> bool FindNearestJoe(uintptr_t base,uintptr_t player,Read read,JoeTarget& out){
    out={};uint32_t registered=0,table=0;
    if(!player||!read(base+0x1307A48,&registered)||registered!=player||
       !read(player,&table)||table!=base+0xEF5D80)return false;
    auto root=[&](uintptr_t body,float (&p)[3]){
        for(unsigned axis=0;axis<3;++axis){uint32_t bits=0;if(!read(body+0x70+4*axis,&bits))return false;
            memcpy(&p[axis],&bits,4);if(!std::isfinite(p[axis])||std::fabs(p[axis])>100000)return false;}
        return true;
    };
    float origin[3];if(!root(player,origin))return false;
    double best=std::numeric_limits<double>::max();
    for(unsigned slot=1;slot<18;++slot){
        uint32_t body=0,id=0,profile=0,kind=0,health=0;
        if(!read(base+0x1307A48+slot*0xB0,&body)||!body||body==player||
           !read(body,&table)||table!=base+0xEF5D80||!read(body+0x50,&id)||!id||
           !read(body+0x64,&profile)||!profile||!read(profile+4,&kind)||kind!=2||
           !read(body+0x33C,&health)||!(health&0xffff))continue;
        unsigned matches=0;
        for(unsigned other=1;other<18;++other){uint32_t candidate=0;
            if(read(base+0x1307A48+other*0xB0,&candidate)&&candidate==body)++matches;}
        if(matches!=1)continue;
        float p[3];if(!root(body,p))continue;double squared=0;
        for(unsigned axis=0;axis<3;++axis){const double delta=double(p[axis])-origin[axis];squared+=delta*delta;}
        if(squared>=best)continue;
        // Reject a body replacement during these non-atomic reads.
        uint32_t again=0,currentId=0;
        if(!read(base+0x1307A48+slot*0xB0,&again)||again!=body||!read(body+0x50,&currentId)||currentId!=id)continue;
        best=squared;out.body=body;out.id=id;memcpy(out.position,p,sizeof(p));out.distance=float(std::sqrt(squared));
    }
    if(!read(base+0x1307A48,&registered)||registered!=player){out={};return false;}
    return out.body!=0;
}
}
