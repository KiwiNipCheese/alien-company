#pragma once
#include <cstdint>
namespace aimp {
struct NpcObservation {
    uint32_t contexts[3]{},topNode[3]{},topState[3]{};
    uint32_t requests[2]{},idleRequests=0,movementRequests=0,barriers=0;
    uint32_t fingerprint=2166136261u;
};
// Pure bounded reader. No context-specific tails, virtual calls, or ownership changes.
template<class Read> bool ReadNpcObservation(uint32_t base,uint32_t actor,uint32_t id,
        uint32_t executor,Read read,NpcObservation& out) {
    bool ok=true; auto word=[&](uint32_t at){uint32_t n=0;if(!read(at,&n))ok=false;return n;};
    if(!actor||!id||!executor||word(actor)!=base+0xEF5D80||word(actor+0x50)!=id||
       word(actor+0x34D8)!=executor||word(executor)!=base+0xEEDF24||
       word(executor+0xC)!=actor||word(executor+0x10)!=id||word(actor+0x2CD0)!=actor||!ok)return false;
    NpcObservation v;auto mix=[&](uint32_t x){v.fingerprint=(v.fingerprint^x)*16777619u;};
    for(uint32_t i=0;i<3;++i){
        auto vec=word(executor+0x44+i*4);if(!vec)return false;
        auto first=word(vec),last=word(vec+4);
        if(last<first||(last-first)%4||(last-first)/4>64||(!first&&last)||!ok)return false;
        v.contexts[i]=(last-first)/4;mix(v.contexts[i]);
        for(uint32_t at=first;at<last;at+=4){
            auto context=word(at);if(!context)return false;
            auto state=word(context+4),node=word(context+0x10);if(!node)return false;
            auto vt=word(node);if(vt<base)return false;
            mix(context);mix(state);mix(vt);v.topNode[i]=vt-base;v.topState[i]=state;
        }
    }
    const auto manager=actor+0x2CD0;
    for(uint32_t list=0;list<2;++list){
        auto sentinel=word(manager+4+list*12),count=word(manager+8+list*12);
        if(!sentinel||count>64||!ok)return false;
        auto node=word(sentinel);v.requests[list]=count;mix(count);
        uint32_t visited[64]{};
        for(uint32_t i=0;i<count;++i){
            if(!node||node==sentinel)return false;
            for(uint32_t j=0;j<i;++j)if(visited[j]==node)return false;
            visited[i]=node;auto req=word(node+8);if(!req)return false;
            auto state=word(req+0xC),type=word(req+0x10);
            if(word(req+0x14)!=manager)return false;
            mix(req);mix(state);mix(type);
            v.idleRequests+=type==3;v.movementRequests+=type==9;v.barriers+=type==10;
            node=word(node);
        }
        if(node!=sentinel)return false;
    }
    if(!ok||word(actor+0x34D8)!=executor||word(executor+0xC)!=actor||
       word(executor+0x10)!=id||!ok)return false;
    out=v;return true;
}
}
