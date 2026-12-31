#pragma once
#include <cstdint>

namespace aimp::remote_equipment {
// Local native identities only. These are NEVER wire fields. A producer must
// hold its independently instantiated weapon graph alive throughout Apply.
struct Actor {
    uint32_t body=0,id=0,link=0,leaf=0,parent=0,generation=0;
};
struct Weapon {
    uint32_t entity=0,allocation=0,native=0,leaf=0,parent=0;
};
struct Context {
    uint32_t base=0,generation=0,player=0,playerId=0,playerLink=0;
};
enum class Result {
    InvalidContext, StaleActor, LocalPlayer, WrongProfile, MissingController,
    SharedController, StaleWeapon, AlreadyOwned, InvalidSlot, OccupiedSlot,
    ControllerBusy, Ready, SubmittedNotApplied, Applied, LocalStateChanged
};
struct Prepared {uint32_t controller=0,slot=0;};
// Internal engine-phase entry, not a network or arbitrary-pointer command.
// Caller owns admission, exact graph lease and expiry; no producer is connected
// until independent graph initialization/teardown is verified.
Result NativeApplyInTriggerPhase(uintptr_t module,void* scriptManager,unsigned mode,
                                const Context&,const Actor&,const Weapon&);

// Same ShortGuid fold as tools/npc_path_binding.py / retail RVA4BF3D0.
// entity+10 is the TYPE, not its parent's instance identity (RVA4C3360).
inline uint32_t Combine(uint32_t ancestor,uint32_t child){
    if(!child)return ancestor;if(!ancestor)return child;
    uint64_t v=uint64_t(ancestor)|(uint64_t(child)<<32);
    v=~v+v*262144;v=(v^(v>>31))*21;v=(v^(v>>11))*65;
    return uint32_t((v>>22)^v);
}
template<class Read> bool ParentIdentity(uintptr_t entity,Read read,uint32_t& out){
    out=0;uintptr_t visited[64]{};unsigned n=0;
    while(entity){
        if(n==64)return false;
        for(unsigned i=0;i<n;++i)if(visited[i]==entity)return false;
        visited[n++]=entity;
        uint32_t allocation=0,parent=0,id=0;
        if(!read(entity+8,&allocation))return false;
        if(!allocation)return n>1;
        if(!read(uintptr_t(allocation)+12,&parent)||!parent||!read(uintptr_t(parent)+12,&id)||!id)return false;
        out=Combine(id,out);entity=parent;
    }
    return false;
}

// The native consumer at RVA3D7B70 has NO slot upper bound, controller-null
// check or non-player guard in its same-item/ammo-transfer branch. Narrow the
// first adapter to a fresh, unowned aimed weapon and an empty non-local slot.
template<class Read> Result Check(const Context& c,const Actor& a,const Weapon& w,
                                  Read read,Prepared& out) {
    out={};
    auto eq=[&](uintptr_t at,uint32_t expected){uint32_t value=0;return read(at,&value)&&value==expected;};
    auto get=[&](uintptr_t at,uint32_t& value){return at&&read(at,&value);};
    if(!c.base||!c.generation||!c.player||!c.playerId||!c.playerLink||
       !eq(c.player,c.base+0xEF5D80)||!eq(c.player+0x50,c.playerId)||!eq(c.player+0x7C8,c.playerLink))return Result::InvalidContext;
    if(!a.body||!a.id||!a.link||!a.leaf||!a.parent||a.generation!=c.generation||
       !eq(a.body,c.base+0xEF5D80)||!eq(a.body+0x50,a.id)||!eq(a.body+0x7C8,a.link)||
       !eq(a.body+0x54,a.leaf)||!eq(a.body+0x58,a.parent))return Result::StaleActor;
    if(a.body==c.player||a.id==c.playerId)return Result::LocalPlayer;
    uint32_t profile=0,flags=0,kind=0,health=0,paired=0;
    if(!get(a.body+0x64,profile)||!profile||!get(profile+4,kind)||
       kind>7||kind==1||kind==2||kind==5||kind==7||!get(profile+0x1C,flags)||
       (flags&0xff)||!(flags>>24)||!get(a.body+0x33C,health)||!(health&0xffff)||
       !get(a.body+0x294,paired)||(paired>>24))return Result::WrongProfile;
    uint32_t controller=0,localController=0,action=0,localAction=0;
    if(!get(a.body+0x1100,controller)||!controller||!eq(controller+0x1528,a.body)||
       !eq(controller+0x1500,c.base+0xEF7228)||!get(controller+0x152C,action)||!action)return Result::MissingController;
    if(!get(c.player+0x1100,localController)||!localController||controller==localController||
       !eq(localController+0x1528,c.player)||!get(localController+0x152C,localAction)||
       !localAction||localAction==action)
        return Result::SharedController;
    // Native population identity check covers all 18 slots, including holes.
    unsigned actors=0,ids=0;
    for(unsigned i=0;i<18;++i){uint32_t body=0,id=0;
        if(!get(c.base+0x1307A48+i*0xB0,body))return Result::StaleActor;
        if(body){if(!get(body+0x50,id))return Result::StaleActor;
            actors+=body==a.body;ids+=id==a.id;}}
    if(actors!=1||ids!=1)return Result::StaleActor;
    uint32_t refs=0,parent=0;
    // AIMED_WEAPON main entity / interface +14 / native pointer +20.
    if(!w.entity||!w.allocation||!w.native||!w.leaf||!w.parent||
       !eq(w.allocation+12,w.entity)||!get(w.allocation+4,refs)||!refs||
       !eq(w.entity,c.base+0xE23DD8)||!eq(w.entity+0x14,c.base+0xE23A40)||
       !eq(w.entity+0x20,w.native)||!eq(w.entity+12,w.leaf)||
       !ParentIdentity(w.entity,read,parent)||parent!=w.parent)return Result::StaleWeapon;
    uint32_t owner=0,slot=0;
    if(!get(w.native+0x28,owner)||owner)return Result::AlreadyOwned;
    if(!get(w.native+0x48,slot)||slot>=11)return Result::InvalidSlot;
    if(!eq(controller+slot*4,0))return Result::OccupiedSlot;
    // Do not replace/holster a competing weapon or enter an active fire cycle.
    uint32_t firing=0,enabled=0;
    if(!get(controller+0x1510,enabled)||(enabled&0xff)||!get(controller+0xA0,firing)||firing||
       !eq(controller+0xA4,0))return Result::ControllerBusy;
    out={controller,slot};return Result::Ready;
}

// Invoke only in the existing CATHODE trigger phase under its native critical
// section, with admitted authority and a retained independent graph lease.
// Native receives the logical weapon pair, not a pointer supplied by a peer.
// The callback MUST be retail RVA3A3040 (equipment manager, actor, pair, true).
// Initial equip is holstered: drawing/firing are separate owned transitions.
template<class Read,class NativeGive> Result Apply(const Context& c,const Actor& a,
        const Weapon& w,Read read,NativeGive give) {
    Prepared p;const auto check=Check(c,a,w,read,p);if(check!=Result::Ready)return check;
    const uintptr_t offsets[]={0x1100,0x31C,0x3AD0};uint32_t local[3]{};
    for(unsigned i=0;i<3;++i)if(!read(c.player+offsets[i],local+i))return Result::InvalidContext;
    uint32_t world=0,scene=0,sharedOwner=0,input=0;
    if(!read(c.base+0x12F0C88,&world)||!world||!read(world+0x44,&scene)||!scene||
       !read(scene+0x3BC0,&sharedOwner)||sharedOwner!=c.player||
       !read(c.base+0x1359B44,&input)||!input)return Result::InvalidContext;
    const uint32_t pair[]={w.leaf,w.parent};give(a.body,pair,true);
    uint32_t after=0;
    for(unsigned i=0;i<3;++i)if(!read(c.player+offsets[i],&after)||after!=local[i])return Result::LocalStateChanged;
    if(!read(scene+0x3BC0,&after)||after!=sharedOwner||
       !read(c.base+0x1359B44,&after)||after!=input)return Result::LocalStateChanged;
    // A native dispatch return is not proof of attachment. No rollback through
    // a replacement actor; the producer must retain/reconcile its own lease.
    if(!read(a.body,&after)||after!=c.base+0xEF5D80||
       !read(a.body+0x50,&after)||after!=a.id||!read(a.body+0x7C8,&after)||after!=a.link||
       !read(a.body+0x54,&after)||after!=a.leaf||!read(a.body+0x58,&after)||after!=a.parent||
       !read(a.body+0x1100,&after)||after!=p.controller||
       !read(p.controller+p.slot*4,&after)||after!=w.native||
       !read(w.native+0x28,&after)||after!=a.body||!read(w.native+0x2C,&after)||after!=a.id)
        return Result::SubmittedNotApplied;
    return Result::Applied;
}
}
