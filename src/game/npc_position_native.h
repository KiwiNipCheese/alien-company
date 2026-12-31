#pragma once
#include "game/entity_path.h"
#include "game/npc_kind.h"
#include <cmath>
#include <cstring>

namespace aimp {
struct NpcPositionActor {
    entity_path::Path path;
    uint32_t id=0,generation=0,health=0,maxHealth=0;
    // Shared identity: the script pair (Character+54/+58, request +2C/+28) and
    // the engine's character kind (spec+4). Both agree across machines; the
    // numeric id and every pointer are per process.
    uint32_t kind=0,leaf=0,parent=0;
    uintptr_t body=0,entry=0,physical=0;
    float root[3]{},physics[3]{},yaw=0;
    // hidden: native visibility byte Character+2D9 (setter 38B100); mutable state.
    bool paired=false,yawValid=false,hidden=false;
};
// Read-only, Present/session-thread owner. No native calls or engine writes.
// ScopeMatches hashes installed executable/archive once after successful proof.
// Capture returns every complete unique authored binding of a generic kind
// (npc_kind.h): no roster, any species; IDs/pointers are local.
bool NpcPositionScopeMatches();
unsigned NpcPositionCapture(NpcPositionActor* out,unsigned capacity);

namespace npc_position_native {
template<class Read> uint32_t NativePlayer(uintptr_t base,Read read){
    uint32_t world=0,manager=0,count=0,array=0,player=0;
    if(!read(base+0x12F0C88,&world)||!world||!read(uintptr_t(world)+8,&manager)||!manager||
       !read(uintptr_t(manager)+0x84,&count)||!count||!read(uintptr_t(manager)+0x80,&array)||!array||
       !read(array,&player))return 0;
    return player;
}
inline bool SamePath(const entity_path::Path& a,const entity_path::Path& b) {
    if(!a.count||a.count>b.Capacity||a.count!=b.count)return false;
    for(unsigned i=0;i<a.count;++i)if(a.ids[i]!=b.ids[i])return false;
    return true;
}
struct Authored {uint32_t leaf,parent;entity_path::Path path;};
struct LogicalBinding {uint32_t entity=0,allocation=0;};
// The logical Character lookup mirrors tools/npc_path_binding.py:
// retail RVAs 5236A0 -> 564C00 -> 561BF0, existing children only.
// Its bounded journal rereads identity/ownership words. This is a rejection
// guard against replacement, not a claim of an atomic engine snapshot.
constexpr uint32_t kMaxChildren=8192;   // of one composite instance (a bound on a corrupt count, not a level's size)
template<class Read> struct Journal {
    Read read;
    struct Value {uintptr_t address;uint32_t word;};
    std::array<Value,2048> values{};unsigned count=0;
    bool operator()(uintptr_t at,uint32_t* out) {
        if(!at||at>0xfffffffbULL||count==values.size()||!read(at,out))return false;
        for(unsigned i=0;i<count;++i)if(values[i].address==at)return values[i].word==*out;
        values[count++]={at,*out};return true;
    }
    bool Recheck(){for(unsigned i=0;i<count;++i){uint32_t w=0;if(!read(values[i].address,&w)||w!=values[i].word)return false;}return true;}
};
// The script pair alone is the identity: the logical lookup resolves it to one
// CATHODE Character entity and its full authored path. A roster is optional; it
// only pins the expected path for that pair (tests, historic recordings). With
// roster==nullptr any uniquely resolved Character entity whose path ends in its
// own leaf is accepted, whatever the species.
template<class Read> bool Bind(uintptr_t base,uint32_t leaf,uint32_t parent,
        const Authored* roster,unsigned rosterCount,Read read,entity_path::Path& out,LogicalBinding* logical=nullptr,
        uint32_t expectedVtableRva=0xDD08D8) {
    out={};if(logical)*logical={};const Authored* expected=nullptr;
    for(unsigned i=0;roster&&i<rosterCount;++i)if(roster[i].leaf==leaf&&roster[i].parent==parent){if(expected)return false;expected=roster+i;}
    if(!leaf||!parent||(roster&&!expected))return false;
    Journal<Read> j{read};
    uint32_t owner=0,container=0,count=0,array=0;
    if(!j(base+0x1354678,&owner)||!owner||!j(owner,&container)||!container||
       !j(container+8,&count)||!count||count>500000||!j(container+12,&array)||!array)return false;
    uint32_t lo=0,hi=count,key=0;
    while(lo<hi){const auto mid=(lo+hi)/2;if(!j(uintptr_t(array)+mid*8+4,&key))return false;if(key<parent)lo=mid+1;else hi=mid;}
    if(lo==count||!j(uintptr_t(array)+lo*8+4,&key)||key!=parent)return false;
    if(lo&&(!j(uintptr_t(array)+(lo-1)*8+4,&key)||key>=parent))return false;
    if(lo+1<count&&(!j(uintptr_t(array)+(lo+1)*8+4,&key)||key<=parent))return false;
    uint32_t allocation=0,composite=0,vt=0,method=0,children=0,n=0,items=0;
    if(!j(uintptr_t(array)+lo*8,&allocation)||!allocation||!j(allocation+12,&composite)||!composite||
       !j(composite,&vt)||vt!=base+0xFE1D2C||!j(vt+12,&method)||method!=base+0x561EF0||
       !j(composite+0x2C,&children)||!children||!j(children+8,&n)||!n||n>kMaxChildren||
       !j(children+12,&items)||!items)return false;
    uint32_t selected=0,selectedAllocation=0;
    // Plain reads for the search, the journal only for the entity that matches: a level section holds up to ~3000
    // children (TECH_COMMS Security_Checkpoint_Section 1078), three words each, past the journal's size.
    for(unsigned i=0;i<n;++i){uint32_t ref=0,entity=0,id=0;
        if(!read(uintptr_t(items)+i*4,&ref))return false;if(!ref)continue;
        if(!read(ref+12,&entity))return false;if(!entity)continue;
        if(!read(entity+12,&id))return false;
        if(id!=leaf)continue;
        if(selected||!j(uintptr_t(items)+i*4,&ref)||!j(ref+12,&entity)||!j(entity+12,&id)||id!=leaf)return false;
        selected=entity;selectedAllocation=ref;
    }
    uint32_t parentRef=0,actualParent=0;
    if(!selected||!j(selected,&vt)||vt!=base+expectedVtableRva||!j(selected+8,&parentRef)||!parentRef||
       !j(parentRef+12,&actualParent)||actualParent!=composite)return false;
    entity_path::Path path;
    if(!entity_path::Capture(selected,[&](uintptr_t at,uint32_t* w){return j(at,w);},path)||
       (expected?!SamePath(path,expected->path):(path.count<2||path.ids[path.count-1]!=leaf))||!j.Recheck())return false;
    out=path;if(logical)*logical={selected,selectedAllocation};return true;
}
// roster!=nullptr: the historic Android-only capture (kind 2, path pinned by the
// roster). roster==nullptr: any generic kind (npc_kind::Generic) that is not a
// player body (spec+1C == 0), its path derived from its own script pair.
template<class Read> bool CaptureActor(uintptr_t base,uintptr_t entry,uint32_t generation,
        const Authored* roster,unsigned rosterCount,Read read,NpcPositionActor& out) {
    out={};if(!generation)return false;Journal<Read> j{read};
    uint32_t body=0,vt=0,id=0,profile=0,kind=0,wrapper=0,physical=0,executor=0,owner=0,
        executorId=0,leaf=0,parent=0,link=0;
    if(!j(entry,&body)||!body||!j(body,&vt)||vt!=base+0xEF5D80||!j(body+0x50,&id)||!id||
       !j(body+0x64,&profile)||!profile||!j(profile+4,&kind)||(roster?kind!=2:!npc_kind::Generic(kind))||
       !j(entry+12,&wrapper)||!wrapper||!j(wrapper+16,&physical)||!physical||
       !j(physical,&vt)||vt!=base+0x1013974||!j(body+0x34D8,&executor)||!executor||
       !j(executor,&vt)||vt!=base+0xEEDF24||!j(executor+12,&owner)||owner!=body||
       !j(executor+16,&executorId)||executorId!=id||!j(body+0x54,&leaf)||!leaf||
       !j(body+0x58,&parent)||!parent||!j(body+0x7C8,&link)||(roster&&!link))return false;
    unsigned matches=0,idMatches=0;
    for(unsigned i=0;i<18;++i){uint32_t candidate=0,otherId=0;
        if(!j(base+0x1307A48+i*0xB0,&candidate))return false;
        if(candidate==body)++matches;
        if(candidate){if(!j(candidate+0x50,&otherId))return false;if(otherId==id)++idMatches;}
    }
    if(matches!=1||idMatches!=1)return false;
    NpcPositionActor result;result.body=body;result.entry=entry;result.physical=physical;
    result.id=id;result.generation=generation;result.kind=kind;result.leaf=leaf;result.parent=parent;
    if(!Bind(base,leaf,parent,roster,rosterCount,read,result.path))return false;
    // spec+1C (player body) shares its dword with the mutable ownership byte
    // spec+1F, so it is read outside the identity journal. A player is never an NPC.
    uint32_t specFlags=0;if(!roster&&(!read(profile+0x1C,&specFlags)||(specFlags&0xFF)))return false;
    uint32_t health=0,paired=0;
    // Sample mutable state outside the identity journal: movement/health can
    // legitimately change during a read. Lifecycle changes reject the sample.
    if(!read(body+0x33C,&health)||!read(body+0x294,&paired))return false;
    result.health=health&0xffff;result.maxHealth=health>>16;result.paired=(paired>>24)!=0;
    // Visibility byte +2D9 (the Alien's backstage travel hides its body): best effort, never a refusal.
    uint32_t visibility=0;if(read(body+0x2D8,&visibility))result.hidden=((visibility>>8)&0xFF)!=0;
    for(unsigned axis=0;axis<3;++axis){uint32_t a=0,b=0;
        if(!read(body+0x70+axis*4,&a)||!read(physical+0x120+axis*4,&b))return false;
        std::memcpy(result.root+axis,&a,4);std::memcpy(result.physics+axis,&b,4);
        if(!std::isfinite(result.root[axis])||!std::isfinite(result.physics[axis])||
           std::fabs(result.root[axis])>100000||std::fabs(result.physics[axis])>100000)return false;
    }
    // Native ActionMoveInDirection (RVA EB00) consumes Character+174 as yaw;
    // the existing avatar/sight adapters read this same radians field. This is
    // observation only, not a native orientation setter. Invalid/missing yaw
    // does not erase otherwise valid position measurements.
    uint32_t yawBits=0;float yaw=0;
    if(read(body+0x174,&yawBits)){
        std::memcpy(&yaw,&yawBits,4);
        if(std::isfinite(yaw)&&std::fabs(yaw)<=100000.0f){
            result.yaw=std::remainder(yaw,6.283185307f);result.yawValid=true;
        }
    }
    if(!j.Recheck())return false;out=result;return true;
}
// Diagnostic mirror of the generic CaptureActor checks: the first one that
// refuses this registry entry ("captured" when none does). Read-only.
template<class Read> const char* CaptureRefusal(uintptr_t base,uintptr_t entry,uint32_t generation,Read read){
    uint32_t body=0,vt=0,id=0,profile=0,kind=0,wrapper=0,physical=0,executor=0,word=0,link=0,flags=0;
    if(!generation)return "no_generation";
    if(!read(entry,&body)||!body)return "empty_slot";
    if(!read(body,&vt)||vt!=base+0xEF5D80)return "character_vtable";
    if(!read(body+0x50,&id)||!id)return "id";
    if(!read(body+0x64,&profile)||!profile||!read(profile+4,&kind))return "spec";
    if(!npc_kind::Generic(kind))return "kind_not_generic";
    if(!read(entry+12,&wrapper)||!wrapper||!read(wrapper+16,&physical)||!physical||!read(physical,&vt)||vt!=base+0x1013974)return "physical";
    if(!read(body+0x34D8,&executor)||!executor||!read(executor,&vt)||vt!=base+0xEEDF24)return "executor_vtable";
    if(!read(executor+12,&word)||word!=body||!read(executor+16,&word)||word!=id)return "executor_owner";
    if(!read(body+0x54,&word)||!word||!read(body+0x58,&word)||!word)return "script_pair";
    if(!read(body+0x7C8,&link))return "link_7C8";
    unsigned matches=0,ids=0;
    for(unsigned i=0;i<18;++i){uint32_t candidate=0,other=0;if(!read(base+0x1307A48+i*0xB0,&candidate))return "registry";
        matches+=candidate==body;if(candidate&&read(candidate+0x50,&other)&&other==id)++ids;}
    if(matches!=1||ids!=1)return "registry_not_unique";
    entity_path::Path path;uint32_t leaf=0,parent=0;read(body+0x54,&leaf);read(body+0x58,&parent);
    if(!Bind(base,leaf,parent,nullptr,0,read,path))return "pair_binding";
    if(!read(profile+0x1C,&flags)||(flags&0xFF))return "player_body";
    for(unsigned axis=0;axis<3;++axis){uint32_t a=0,b=0;float fa=0,fb=0;
        if(!read(body+0x70+axis*4,&a)||!read(physical+0x120+axis*4,&b))return "position_unreadable";
        std::memcpy(&fa,&a,4);std::memcpy(&fb,&b,4);
        if(!std::isfinite(fa)||std::fabs(fa)>100000)return "root_out_of_range";
        if(!std::isfinite(fb)||std::fabs(fb)>100000)return "physics_out_of_range";}
    NpcPositionActor actor;return CaptureActor(base,entry,generation,nullptr,0,read,actor)?"captured":"journal_changed";
}
// Production binders: roster-free, any generic kind, keyed by the script pair.
template<class Read> bool CaptureGeneric(uintptr_t base,uintptr_t entry,uint32_t generation,Read read,NpcPositionActor& out){
    return CaptureActor(base,entry,generation,nullptr,0,read,out);
}
template<class Read> bool BindPair(uintptr_t base,uint32_t leaf,uint32_t parent,Read read,entity_path::Path& out,LogicalBinding* logical=nullptr){
    return Bind(base,leaf,parent,nullptr,0,read,out,logical);
}
}
}
