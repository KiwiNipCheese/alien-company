// Production adapter with explicit native-call doubles. Prepared offline source;
// this is not execution of the retail consumer or proof of native pickup UI.
#include "../src/game/pickup_native.cpp"
#include <cassert>
#include <cstdio>
namespace {
alignas(16) unsigned char image[0x1354800]{},bodies[2][0x4000]{},inventory[0x3C00]{},world[0x100]{},manager[0x100]{},players[4]{};
alignas(16) unsigned char entities[64][0x80]{},refs[64][16]{},mapOwner[4]{},mapContainer[16]{},mapRows[8]{},children[16]{},childRows[8]{};
alignas(16) unsigned char spawnedChildren[16]{},spawnedRows[8]{},temporary[0x40]{},temporaryRef[16]{},composite[0x40]{},compositeRef[16]{},spawner[0x40]{},spawnerRef[16]{};
alignas(16) unsigned char itemEntity[0x40]{},itemRef[16]{},payload[8]{},item[0x60]{},weapon[0x60]{},catalog[0xD0]{},catalogNode[12]{},trigger[0x40]{};
// A spawned source's section as large as CHSV01 Reception_Section_1 (1896 children):
// past npc_position_native::Bind's 512. Every other row is one unrelated child.
constexpr unsigned SectionRows=1896,GcipRow=1700;
alignas(16) unsigned char sectionChildren[16]{},sectionRows[4*SectionRows]{},other[0x40]{},otherRef[16]{},replacement[0x40]{};
uint32_t generation=7;unsigned originalCalls=0,releases=0;bool criticalReady=false,badPartial=false,presented=true;
unsigned callbackCalls=0;bool callbackFails=false,replaceCallbackPool=false;
unsigned entryIndex=0;aimp::FullPlayerRemoteSnapshot admission;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,uint32_t v){std::memcpy(reinterpret_cast<void*>(p),&v,4);}
void S(uintptr_t p,int16_t v){std::memcpy(reinterpret_cast<void*>(p),&v,2);}
void Held(){const auto* c=reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48);assert(P(c->OwningThread)==GetCurrentThreadId()&&c->RecursionCount>0);}
void* __fastcall AssignDouble(void* self,void*,const void* source){Held();const auto value=*static_cast<const uintptr_t*>(source);
    if(!value){++releases;assert(TryAcquireSRWLockExclusive(&aimp::lock));ReleaseSRWLockExclusive(&aimp::lock);}
    *static_cast<uintptr_t*>(self)=value;
    if(!value){assert(!aimp::PickupNativeRetireReady());assert(!aimp::PickupNativeAcknowledge(aimp::state.request.transaction));}
    return self;
}
void* __fastcall MatrixDouble(void*,void*,float* matrix){Held();std::memset(matrix,0,48);return matrix;}
void* __fastcall CallbackDouble(void* self,void*,unsigned* out,const unsigned* handle,unsigned context,unsigned bytes,const void* payloadData){
    Held();++callbackCalls;assert(P(self)==P(image)&&*handle==P(refs[0])&&context==0x4000000&&!bytes&&!payloadData);
    assert(TryAcquireSRWLockExclusive(&aimp::lock));ReleaseSRWLockExclusive(&aimp::lock);
    assert(!aimp::PickupNativeRetireReady());*out=callbackFails?0:uint32_t(P(trigger));
    if(replaceCallbackPool)W(aimp::base+0x134EF3C,uint32_t(P(trigger)+4));return out;
}
int __fastcall IndexDouble(void* self,void*,uintptr_t candidate){Held();assert(P(self)==P(inventory)&&candidate==P(item));return aimp::Word(P(inventory)+0x68)?0:-1;}
uint32_t __fastcall CountDouble(void* self,void*,int index){Held();assert(P(self)==P(inventory)&&index==0);return aimp::Word(P(inventory)+0x70);}
bool __fastcall SpaceDouble(void* self,void*,uintptr_t candidate,uint32_t quantity){Held();assert(P(self)==P(inventory)&&candidate==P(item)&&quantity==1);
    return aimp::Word(P(inventory)+0x70)<aimp::Word(P(item)+0x1C);
}
bool __fastcall AddDouble(void* self,void*,void* handle,void*){Held();++originalCalls;
    assert(P(self)==P(entities[0])+0x14&&*static_cast<uintptr_t*>(handle)==P(refs[0]));
    const auto requested=aimp::Word(P(payload)+4)&0xffff,before=aimp::Word(P(inventory)+0x70);
    const auto granted=(std::min)(requested,aimp::Word(P(item)+0x1C)-before);W(P(inventory)+0x68,uint32_t(P(item)));W(P(inventory)+0x70,before+granted);
    if(granted<requested)S(P(payload)+4,int16_t(requested-granted+(badPartial?1:0)));
    return true;
}
// spawned: a TECH_COMMS GCIP source. managed: its collection goes through the
// managed path (the product default keeps spawned sources retail, aimp::Managed).
void Setup(uint32_t amount=20,bool spawned=false,bool managed=true){
    generation=7;aimp::base=P(image);aimp::installed=true;aimp::manageSpawned=managed;
    if(!criticalReady){InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));criticalReady=true;}
    W(aimp::base+0x134EF40,uint32_t(P(image)));
    W(aimp::base+0x134EF3C,uint32_t(P(trigger)));
    aimp::assignHandle=reinterpret_cast<aimp::Assign>(&AssignDouble);aimp::assignTrigger=aimp::assignHandle;
    aimp::worldMatrix=reinterpret_cast<aimp::Matrix>(&MatrixDouble);aimp::inventoryIndex=reinterpret_cast<aimp::Index>(&IndexDouble);
    aimp::inventoryCount=reinterpret_cast<aimp::Count>(&CountDouble);aimp::inventorySpace=reinterpret_cast<aimp::Space>(&SpaceDouble);
    aimp::originalAdd=reinterpret_cast<aimp::Add>(&AddDouble);
    aimp::makeCallback=reinterpret_cast<aimp::Callback>(&CallbackDouble);
    aimp::PickupNativeClear();aimp::PickupNativePhase(aimp::base,image,0);
    originalCalls=releases=callbackCalls=0;badPartial=false;presented=true;callbackFails=replaceCallbackPool=false;
    W(P(trigger)+4,1);
    std::memset(entities,0,sizeof(entities));std::memset(refs,0,sizeof(refs));std::memset(bodies,0,sizeof(bodies));
    std::memset(item,0,sizeof(item));std::memset(payload,0,sizeof(payload));std::memset(catalogNode,0,sizeof(catalogNode));
    std::memset(temporary,0,sizeof(temporary));std::memset(temporaryRef,0,sizeof(temporaryRef));
    std::memset(composite,0,sizeof(composite));std::memset(compositeRef,0,sizeof(compositeRef));
    std::memset(spawner,0,sizeof(spawner));std::memset(spawnerRef,0,sizeof(spawnerRef));
    W(aimp::base+0x134E250,0);
    W(aimp::base+0x12F0C88,uint32_t(P(world)));W(P(world)+8,uint32_t(P(manager)));W(P(world)+0x44,uint32_t(P(inventory)));
    W(P(manager)+0x84,1);W(P(manager)+0x80,uint32_t(P(players)));W(P(players),uint32_t(P(bodies[0])));
    W(P(inventory)+0x3BC0,uint32_t(P(bodies[0])));W(P(inventory)+0x68,uint32_t(P(item)));W(P(inventory)+0x70,amount);
    for(unsigned i=0;i<2;++i){const auto b=P(bodies[i]);W(b,uint32_t(aimp::base+0xEF5D80));W(b+0x50,i+1);W(b+0x54,10+i);W(b+0x58,20+i);W(b+0x7C8,30+i);W(b+0x33C,(100<<16)|100);}
    entryIndex=0;while(aimp::pickup_catalog::Entries()[entryIndex].spawner!=spawned)++entryIndex;
    const auto& path=aimp::pickup_catalog::Entries()[entryIndex].path;
    for(unsigned i=0;i<path.count;++i){W(P(entities[i]),uint32_t(aimp::base+(i?0xFE1D2C:0xE2C278)));
        W(P(entities[i])+12,path.ids[path.count-1-i]);W(P(entities[i])+8,i+1<path.count?uint32_t(P(refs[i+1])):0);
        W(P(refs[i])+4,1);W(P(refs[i])+12,uint32_t(P(entities[i])));}
    W(P(entities[0])+0x14,uint32_t(aimp::base+0xE2BEE0));
    W(aimp::base+0xFE1D2C+12,uint32_t(aimp::base+0x561EF0));
    W(aimp::base+0x1354678,uint32_t(P(mapOwner)));W(P(mapOwner),uint32_t(P(mapContainer)));
    W(P(mapContainer)+8,1);W(P(mapContainer)+12,uint32_t(P(mapRows)));W(P(mapRows),uint32_t(P(refs[1])));W(P(mapRows)+4,aimp::ParentHash(path));
    W(P(entities[1])+0x2C,uint32_t(P(children)));W(P(children)+8,2);W(P(children)+12,uint32_t(P(childRows)));
    W(P(childRows),uint32_t(P(refs[0])));W(P(childRows)+4,uint32_t(P(itemRef)));
    W(P(itemRef)+4,1);W(P(itemRef)+12,uint32_t(P(itemEntity)));W(P(itemEntity),uint32_t(aimp::base+0xE2E978));
    W(P(itemEntity)+8,uint32_t(P(refs[1])));W(P(itemEntity)+12,0xF7A88FF5);W(P(itemEntity)+0x14,uint32_t(aimp::base+0xE2E5E0));
    W(P(itemEntity)+0x20,uint32_t(P(payload)));W(P(payload),uint32_t(P(item)));S(P(payload)+4,10);
    if(spawned){
        // Runtime shape (CHSV01 host dump): the authored GCIP_WorldPickup_N composite
        // is a native GCIP_WorldPickup entity (vtable E78A08, type 758A8A77,
        // interface E78648) in its section; no PickupSpawner_GCIP child exists. It
        // retains the spawned TemporaryEntity's handle at +2C, not its Composite.
        const auto section=P(entities[2]);W(P(entities[1])+0x2C,0);
        W(P(mapRows),uint32_t(P(refs[2])));W(P(mapRows)+4,aimp::ParentHash(aimp::NativePath(aimp::pickup_catalog::Entries()[entryIndex])));
        std::memset(spawner,0,sizeof(spawner));std::memset(replacement,0,sizeof(replacement));std::memset(other,0,sizeof(other));
        W(P(spawner),uint32_t(aimp::base+0xE78A08));W(P(spawner)+0x10,0x758A8A77);W(P(spawner)+0x14,uint32_t(aimp::base+0xE78648));
        W(P(spawner)+8,uint32_t(P(refs[2])));W(P(spawner)+12,path.ids[path.count-2]);
        W(P(spawner)+0x2C,uint32_t(P(temporaryRef)));W(P(spawnerRef)+4,1);W(P(spawnerRef)+12,uint32_t(P(spawner)));
        W(P(other),uint32_t(aimp::base+0xE78A08));W(P(other)+8,uint32_t(P(refs[2])));W(P(other)+12,0x0BADF00D);
        W(P(otherRef)+4,1);W(P(otherRef)+12,uint32_t(P(other)));
        for(unsigned i=0;i<SectionRows;++i)W(P(sectionRows)+4*i,uint32_t(i==GcipRow?P(spawnerRef):P(otherRef)));
        W(section+0x2C,uint32_t(P(sectionChildren)));W(P(sectionChildren)+8,SectionRows);W(P(sectionChildren)+12,uint32_t(P(sectionRows)));
        W(P(temporaryRef)+4,1);W(P(temporaryRef)+12,uint32_t(P(temporary)));
        W(P(temporary),uint32_t(aimp::base+0xFC8024));W(P(temporary)+12,0x10203040);W(P(temporary)+0x24,uint32_t(P(compositeRef)));
        W(P(compositeRef)+4,1);W(P(compositeRef)+12,uint32_t(P(composite)));
        W(P(composite),uint32_t(aimp::base+0xFE1D2C));W(P(composite)+8,uint32_t(P(temporaryRef)));W(P(composite)+12,0x50607080);
        W(P(composite)+0x2C,uint32_t(P(spawnedChildren)));W(P(spawnedChildren)+8,2);W(P(spawnedChildren)+12,uint32_t(P(spawnedRows)));
        W(P(spawnedRows),uint32_t(P(refs[0])));W(P(spawnedRows)+4,uint32_t(P(itemRef)));
        W(P(entities[0])+12,0xE2835CFB);W(P(entities[0])+8,uint32_t(P(compositeRef)));
        W(P(itemEntity)+8,uint32_t(P(compositeRef)));
    }
    W(P(item),uint32_t(aimp::base+0xEF40B0));W(P(item)+0x14,0x12345);W(P(item)+0x1C,100);W(P(item)+0x50,uint32_t(P(weapon)));W(P(item)+0x54,3);
    W(P(world)+0x40,uint32_t(P(catalog)));W(P(catalog),uint32_t(aimp::base+0xEF3EA4));W(P(catalog)+0x48,1);
    W(P(catalog)+4,uint32_t(P(catalogNode)));W(P(catalog)+8,uint32_t(P(catalogNode)));W(P(catalogNode),uint32_t(P(item)));
    admission={};admission.active=admission.bound=admission.baseline=true;admission.verified=1;admission.peerId=77;admission.epoch=88;admission.generation=7;
    assert(aimp::PickupNativeArm({99,111,222,3},{66,7},{88,8},77));
}
void Click(){uintptr_t handle=P(refs[0]),message=P(trigger);assert(aimp::HookAdd(reinterpret_cast<void*>(P(entities[0])+0x14),nullptr,&handle,&message));}
void Phase(){aimp::PickupNativePhase(aimp::base,image,0);}
void GrantAndPartial(){Setup();Click();assert(!aimp::PickupNativeRead().pending&&!originalCalls);
    assert(aimp::PickupNativeOpen());Click();auto request=aimp::PickupNativeRead().request;assert(aimp::PickupNativeRead().pending&&!originalCalls);
    assert(aimp::PickupNativeAuthorize(request.transaction,true));Phase();auto s=aimp::PickupNativeRead();
    assert(s.result&&!s.failed&&s.request.granted==10&&!s.request.remaining&&originalCalls==1&&releases==2);
    assert(aimp::PickupNativeAuthorize(request.transaction,true));Phase();assert(originalCalls==1);
    assert(aimp::PickupNativeAcknowledge(request.transaction));
    Setup(97);assert(aimp::PickupNativeOpen());Click();assert(aimp::PickupNativeAuthorize(aimp::state.request.transaction,true));Phase();s=aimp::PickupNativeRead();
    assert(s.result&&s.request.granted==3&&s.request.remaining==7&&(aimp::Word(P(payload)+4)&0xffff)==7);
    assert(aimp::PickupNativeAcknowledge(s.request.transaction));Click();request=aimp::PickupNativeRead().request;assert(request.requested==7);
    assert(aimp::PickupNativeAuthorize(request.transaction,true));Phase();s=aimp::PickupNativeRead();
    assert(s.result&&!s.failed&&!s.request.granted&&s.request.remaining==7); // Full inventory stays retryable.
}
void RefusalAndRetirement(){
    for(bool denied:{false,true}){Setup();assert(aimp::PickupNativeOpen());Click();const auto id=aimp::state.request.transaction;
        assert(aimp::PickupNativeAuthorize(id,!denied));if(!denied)aimp::state.request.sourceMs=GetTickCount()-251;Phase();
        const auto s=aimp::PickupNativeRead();assert(s.result&&!s.failed&&!s.request.granted&&s.request.remaining==10&&!originalCalls&&releases==2);}
    Setup();assert(aimp::PickupNativeOpen());Click();aimp::PickupNativeClear();assert(!aimp::PickupNativeRetireReady());Phase();
    assert(aimp::PickupNativeRetireReady()&&!originalCalls&&releases==2&&!aimp::PickupNativeRead().armed);
    Setup();assert(aimp::PickupNativeOpen());Click();generation=8;Phase();assert(aimp::PickupNativeRead().failed&&!aimp::PickupNativeRetireReady()&&!originalCalls&&!releases);
    generation=7;aimp::PickupNativeClear();Phase();assert(aimp::PickupNativeRetireReady()&&releases==2);
    Setup();assert(aimp::PickupNativeOpen());Click();W(aimp::base+0x134EF3C,uint32_t(P(trigger)+4));Phase();
    assert(aimp::PickupNativeRead().failed&&!aimp::PickupNativeRetireReady()&&!originalCalls&&!releases);
    W(aimp::base+0x134EF3C,uint32_t(P(trigger)));aimp::PickupNativeClear();Phase();assert(aimp::PickupNativeRetireReady());
    Setup(97);assert(aimp::PickupNativeOpen());Click();badPartial=true;assert(aimp::PickupNativeAuthorize(aimp::state.request.transaction,true));Phase();
    assert(aimp::PickupNativeRead().failed&&!aimp::PickupNativeRead().result);
}
// No host answer by the deadline (a host stall, a dead link): a retryable zero
// outcome, never a fault. A permit that arrives after it is late, not
// contradictory: consumed without a grant. The Ack of the zero result frees the
// collector for the retry. A measured relay round trip widens the permit's own
// round trip (frame_window::RoundTrip): 251 ms is no longer late at 200 ms RTT.
void PermitTimeoutAndRelayRoundTrip(){
    Setup();assert(aimp::PickupNativeOpen());Click();const auto request=aimp::state.request;
    Phase();assert(aimp::state.pending&&!aimp::state.result);              // not yet due
    aimp::pending.deadline=GetTickCount()-1;Phase();
    auto s=aimp::PickupNativeRead();
    assert(!s.failed&&s.result&&!s.pending&&!s.nativeExecuted&&!s.request.granted&&s.request.remaining==s.request.requested&&
        !std::strcmp(s.reason,"native_permit_timeout_retryable")&&!originalCalls&&releases==2);
    assert(aimp::PickupNativeAuthorize(request.transaction,true));         // the late permit
    Phase();s=aimp::PickupNativeRead();assert(!s.failed&&s.result&&!originalCalls);
    assert(!aimp::PickupNativeAuthorize(request.transaction+1,true));      // only that transaction
    assert(aimp::PickupNativeAcknowledge(request.transaction));
    Click();assert(aimp::state.pending&&aimp::state.request.transaction==request.transaction+1&&!aimp::pending.expired);
    // A permit 251 ms after the click: late at ~0 ms RTT (RefusalAndRetirement), granted at 200 ms.
    aimp::frame_window::PublishRtt(200);
    assert(aimp::PickupNativeAuthorize(aimp::state.request.transaction,true));aimp::state.request.sourceMs=GetTickCount()-251;Phase();
    s=aimp::PickupNativeRead();assert(s.result&&!s.failed&&s.nativeExecuted&&s.request.granted==10&&originalCalls==1);
    assert(aimp::PickupNativeAcknowledge(s.request.transaction));
    aimp::frame_window::PublishRtt(0);
}
void RemoteAdmission(){Setup();assert(aimp::PickupNativeOpen());Click();auto p=aimp::PickupNativeRead().request;p.source={88,8};p.target={66,7};
    uint32_t initial=0;assert(aimp::PickupNativeCheck(p,true,77,initial)&&initial==10);
    admission.inputRevoked=true;assert(!aimp::PickupNativeCheck(p,true,77,initial));admission.inputRevoked=false;
    presented=false;assert(!aimp::PickupNativeCheck(p,true,77,initial));presented=true;
    ++p.source.generation;assert(!aimp::PickupNativeCheck(p,true,77,initial));
}
void MaterialCollection(){Setup(0);W(P(item),uint32_t(aimp::base+0xEF3920));
    W(P(item)+8,uint32_t(reinterpret_cast<uintptr_t>("gel")));W(P(item)+0x1C,6);item[0x21]=1;
    assert(aimp::PickupNativeOpen());Click();assert(aimp::PickupNativeRead().pending);
    assert(aimp::PickupNativeAuthorize(aimp::state.request.transaction,true));Phase();const auto result=aimp::PickupNativeRead();
    assert(result.result&&!result.failed&&result.request.granted==6&&result.request.remaining==4&&originalCalls==1);
    assert(aimp::PickupNativeAcknowledge(result.request.transaction));
}
void SpawnedSupply(){
    Setup(97,true);aimp::Observation observed;
    assert(aimp::Identity(entryIndex,observed));
    assert(observed.owner==P(spawner)&&observed.ownerAllocation==P(spawnerRef)&&
        observed.root==P(temporary)&&observed.rootAllocation==P(temporaryRef)&&observed.rootId==0x10203040&&
        observed.composite==P(composite)&&observed.compositeAllocation==P(compositeRef)&&observed.compositeId==0x50607080&&
        observed.add==P(entities[0])&&observed.addAllocation==P(refs[0])&&observed.itemEntity==P(itemEntity));
    // Before gameplay opens the real Add must be intercepted, never fall
    // through merely because its ancestor is a TemporaryEntity.
    Click();assert(!originalCalls&&!aimp::state.pending);
    assert(aimp::PickupNativeOpen());Click();const auto request=aimp::state.request;
    assert(aimp::state.pending&&!originalCalls&&aimp::npc_position_native::SamePath(request.path,aimp::pickup_catalog::Entries()[entryIndex].path));
    assert(aimp::PickupNativeAuthorize(request.transaction,true));Phase();auto result=aimp::PickupNativeRead();
    assert(result.result&&!result.failed&&result.nativeExecuted&&result.request.granted==3&&result.request.remaining==7&&
        result.inventoryBefore==97&&result.inventoryAfter==100&&originalCalls==1&&releases==2);
    assert(aimp::PickupNativeAcknowledge(request.transaction));
    // The loot census (game/loot_seed.h) reports the first observed supply per catalog index.
    aimp::PickupNativeCensusEntry census[aimp::pickup_catalog::Capacity];
    assert(aimp::PickupNativeCensus(census,aimp::pickup_catalog::Count())==aimp::pickup_catalog::Count());
    assert(census[entryIndex].known&&census[entryIndex].key==request.itemKey&&census[entryIndex].quantity==request.requested);
    assert(aimp::PickupNativeCensus(census,1)==1&&!aimp::PickupNativeCensus(nullptr,5));
    Click();assert(aimp::state.pending&&aimp::state.request.requested==7&&!aimp::state.failed);
    assert(aimp::PickupNativeAuthorize(aimp::state.request.transaction,true));Phase();result=aimp::PickupNativeRead();
    assert(result.result&&!result.failed&&!result.request.granted&&result.request.remaining==7&&originalCalls==2);
    assert(aimp::PickupNativeAcknowledge(result.request.transaction));
}
void SpawnedIdentityRefusal(){
    Setup(20,true);aimp::Observation observed;
    W(P(temporary)+0x24,0);assert(!aimp::Identity(entryIndex,observed)); // Not spawned; never construct it here.
    W(P(temporary)+0x24,uint32_t(P(compositeRef)));W(P(composite)+8,uint32_t(P(refs[1])));
    assert(!aimp::Identity(entryIndex,observed)); // A foreign Composite is not a child of this native root.
    W(P(composite)+8,uint32_t(P(temporaryRef)));W(P(temporary),uint32_t(aimp::base+0xFE1D2C));
    assert(!aimp::Identity(entryIndex,observed)); // Do not treat the retained wrapper as a Composite.
    W(P(temporary),uint32_t(aimp::base+0xFC8024));W(P(compositeRef)+4,0);assert(!aimp::Identity(entryIndex,observed));
    W(P(compositeRef)+4,1);W(P(entities[0])+8,uint32_t(P(refs[1])));assert(!aimp::Identity(entryIndex,observed));
    W(P(entities[0])+8,uint32_t(P(compositeRef)));assert(aimp::Identity(entryIndex,observed));
    // The native GCIP_WorldPickup only: not the authored PickupSpawner class or its
    // interface, not another type, not before it spawned, and bound at the path's
    // parent (the authored path's parent composite does not exist at runtime).
    const auto authored=aimp::ParentHash(aimp::pickup_catalog::Entries()[entryIndex].path),native=aimp::Word(P(mapRows)+4);
    W(P(spawner),uint32_t(aimp::base+0xE2F398));assert(!aimp::Identity(entryIndex,observed));W(P(spawner),uint32_t(aimp::base+0xE78A08));
    W(P(spawner)+0x14,uint32_t(aimp::base+0xE2F000));assert(!aimp::Identity(entryIndex,observed));W(P(spawner)+0x14,uint32_t(aimp::base+0xE78648));
    W(P(spawner)+0x10,0x53C0126A);assert(!aimp::Identity(entryIndex,observed));W(P(spawner)+0x10,0x758A8A77);
    W(P(spawner)+0x2C,0);assert(!aimp::Identity(entryIndex,observed));W(P(spawner)+0x2C,uint32_t(P(temporaryRef)));
    assert(authored!=native);W(P(mapRows)+4,authored);assert(!aimp::Identity(entryIndex,observed));W(P(mapRows)+4,native);
    assert(aimp::Identity(entryIndex,observed)&&observed.owner==P(spawner)&&aimp::owners[entryIndex].entity==P(spawner));
    // The owner found in the section is reused while it stays the same entity; a
    // replacement behind the same allocation is found again by a fresh scan.
    std::memcpy(replacement,spawner,sizeof(spawner));W(P(spawnerRef)+12,uint32_t(P(replacement)));
    assert(aimp::Identity(entryIndex,observed)&&observed.owner==P(replacement)&&aimp::owners[entryIndex].entity==P(replacement));
    W(P(spawnerRef)+12,uint32_t(P(spawner)));assert(aimp::Identity(entryIndex,observed)&&observed.owner==P(spawner));
    W(P(other)+12,aimp::pickup_catalog::Entries()[entryIndex].path.ids[3]);W(P(spawner),0);   // stale owner, ambiguous leaf
    assert(!aimp::Identity(entryIndex,observed)&&!aimp::owners[entryIndex].entity);
    W(P(spawner),uint32_t(aimp::base+0xE78A08));assert(!aimp::Identity(entryIndex,observed));
    W(P(other)+12,0x0BADF00D);assert(aimp::Identity(entryIndex,observed));
    W(P(sectionChildren)+8,8193);aimp::owners[entryIndex]={};assert(!aimp::Identity(entryIndex,observed));
    W(P(sectionChildren)+8,SectionRows);assert(aimp::Identity(entryIndex,observed));
    assert(!originalCalls&&!aimp::state.pending);
    // Reused native addresses with a new root/Composite ID cannot inherit an
    // earlier permit. No native grant runs; exact retained refs still drain.
    for(bool root:{false,true}){Setup(20,true);assert(aimp::PickupNativeOpen());Click();
        assert(aimp::PickupNativeAuthorize(aimp::state.request.transaction,true));
        W((root?P(temporary):P(composite))+12,0x11223344);Phase();
        assert(aimp::state.failed&&!aimp::state.result&&!originalCalls&&releases==2&&aimp::PickupNativeRetireReady());}
}
// Product default (aimp::Managed): a spawned source is observed for the loot census
// (game/loot_seed.h) but its collection stays retail: the hook runs the original Add
// at once, the host refuses a request for it, the recorder and replay never use it.
void SpawnedRetailByDefault(){
    Setup(97,true,false);const auto path=aimp::pickup_catalog::Entries()[entryIndex].path;
    // The census counts complete passes over the catalog since the arm (four entries per phase).
    aimp::PickupNativeCensusEntry census[aimp::pickup_catalog::Capacity];unsigned sweeps=9;
    assert(aimp::PickupNativeCensus(census,aimp::pickup_catalog::Count(),&sweeps)==aimp::pickup_catalog::Count()&&!sweeps);
    const unsigned perSweep=(aimp::pickup_catalog::Count()+3)/4;
    for(unsigned i=0;i+1<perSweep;++i)Phase();
    aimp::PickupNativeCensus(census,aimp::pickup_catalog::Count(),&sweeps);assert(!sweeps);
    Phase();assert(aimp::PickupNativeCensus(census,aimp::pickup_catalog::Count(),&sweeps)==aimp::pickup_catalog::Count()&&sweeps==1);
    assert(census[entryIndex].known&&census[entryIndex].key==0x12345&&census[entryIndex].quantity==10&&aimp::PickupNativeRead().observed==1);
    uint32_t initial=0;assert(!aimp::PickupNativeObserve(path,0x12345,initial));
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,GetTickCount()))=="pickup_source_not_managed");
    assert(aimp::PickupNativeOpen());
    aimp::pickup_wire::Packet p;p.load={99,111,222,3};p.source={88,8};p.target={66,7};p.transaction=1;p.itemKey=0x12345;p.requested=10;p.path=path;
    assert(!aimp::PickupNativeCheck(p,true,77,initial));
    aimp::manageSpawned=true;assert(aimp::PickupNativeCheck(p,true,77,initial)&&initial==10);aimp::manageSpawned=false;
    Click();assert(originalCalls==1&&!aimp::state.pending&&!aimp::state.result&&!aimp::state.failed);   // retail grant, no request
    assert(aimp::Word(P(inventory)+0x70)==100&&(aimp::Word(P(payload)+4)&0xffff)==7);
    for(unsigned i=0;i<aimp::pickup_catalog::Count();++i)Phase();
    assert(!aimp::state.pending&&!aimp::state.failed&&aimp::PickupNativeCensus(census,aimp::pickup_catalog::Count())==aimp::pickup_catalog::Count());
    assert(census[entryIndex].known&&census[entryIndex].quantity==10); // the census keeps the supply first observed
}
void SourceCallbackIngress(){
    Setup(97,true);const auto path=aimp::pickup_catalog::Entries()[entryIndex].path;const auto start=GetTickCount();
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="pickup_requires_current_source_recording");
    assert(aimp::PickupNativeArmSource({99,111,222,3},{66,7},{88,8},77,start));assert(aimp::PickupNativeOpen());
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start+1))=="pickup_requires_current_source_recording");
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="queued_native_callback");
    assert(!aimp::PickupNativeRetireReady()&&!aimp::state.pending&&!callbackCalls&&!originalCalls);
    Phase();const auto request=aimp::state.request;
    assert(callbackCalls==1&&!originalCalls&&aimp::state.pending&&!aimp::state.retiring&&aimp::sourceCommand.transaction==request.transaction&&
        aimp::sourceCommand.dispatched&&!aimp::sourceCommand.handle&&!aimp::sourceCommand.message&&releases==2);
    // A native callback creates the normal pending request. No grant occurs
    // until the ordinary host reservation permits that exact transaction.
    Phase();assert(callbackCalls==1&&!originalCalls);
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="pickup_source_already_submitted_no_retry");
    assert(aimp::PickupNativeAuthorize(request.transaction,true));Phase();auto result=aimp::PickupNativeRead();
    assert(originalCalls==1&&callbackCalls==1&&result.nativeExecuted&&result.request.granted==3&&result.request.remaining==7&&
        result.inventoryBefore==97&&result.inventoryAfter==100&&releases==4&&aimp::PickupNativeRetireReady());
    assert(aimp::PickupNativeAcknowledge(request.transaction));
    const auto json=aimp::PickupNativeSourceJson();assert(json.find("\"nativeExecuted\":true")!=std::string::npos&&
        json.find("\"acknowledged\":true")!=std::string::npos&&json.find("\"granted\":3")!=std::string::npos);
    Phase();assert(callbackCalls==1&&originalCalls==1);
}
void SourceRefusalAndCancellation(){
    auto arm=[](){const auto start=GetTickCount();assert(aimp::PickupNativeArmSource({99,111,222,3},{66,7},{88,8},77,start));
        assert(aimp::PickupNativeOpen());return start;};
    Setup();auto start=arm();auto path=aimp::pickup_catalog::Entries()[entryIndex].path;
    float outsideReach=3.001f;std::memcpy(bodies[0]+0x70,&outsideReach,4);
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="pickup_out_of_reach"&&!callbackCalls);
    outsideReach=0;std::memcpy(bodies[0]+0x70,&outsideReach,4);W(P(inventory)+0x70,100);
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="pickup_inventory_full"&&!callbackCalls);
    W(P(inventory)+0x70,20);
    assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="queued_native_callback");
    aimp::PickupNativeClear();assert(aimp::PickupNativeRetireReady());Phase();assert(!callbackCalls&&!originalCalls&&!releases);
    for(unsigned failure=0;failure<5;++failure){
        Setup(20,true);start=arm();path=aimp::pickup_catalog::Entries()[entryIndex].path;
        assert(std::string(aimp::PickupNativeQueueSource(path,generation,start))=="queued_native_callback");
        if(failure==0)aimp::sourceCommand.requestedAt=GetTickCount()-251;
        if(failure==1)W(P(composite)+12,0x12345678);
        if(failure==2){outsideReach=3.001f;std::memcpy(bodies[0]+0x70,&outsideReach,4);}
        if(failure==3)callbackFails=true;
        if(failure==4)replaceCallbackPool=true;
        Phase();assert(aimp::sourceCommand.failed&&!aimp::sourceCommand.queued&&!originalCalls);
        assert(callbackCalls==(failure>=3?1u:0u));
        if(failure==4){assert(!aimp::PickupNativeRetireReady()&&!releases);
            W(aimp::base+0x134EF3C,uint32_t(P(trigger)));aimp::PickupNativeClear();Phase();}
        assert(aimp::PickupNativeRetireReady());
    }
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return generation;}
bool NpcPositionScopeMatches(){return true;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out={base,P(bodies[1]),P(bodies[0]),0,7,2,1};return true;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return admission;}
bool FullPlayerCopyPresentedInput(uintptr_t body,full_player_input::Frame& out){out={};return body==P(bodies[1])&&presented;}
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
}
int main(){
    const aimp::entity_path::Path checkpoint{6,{0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xEFB85693,0xB4A90731,0x11C160BD}};
    assert(aimp::ParentHash(checkpoint)==0xCE06491E); // Independent earlier native parent-map proof.
    // Every spawned catalog source is a GCIP_WorldPickup_N/PickupSpawner_GCIP path; it binds the native
    // GCIP_WorldPickup at the parent (CHSV01 host dump: parent hash of
    // .../Security_Checkpoint_Section_1/GCIP_WorldPickup_6 is absent from the composite map, its section's is not).
    for(const auto& e:aimp::pickup_catalog::Entries())if(e.spawner){assert(e.path.count==5&&e.path.ids[4]==0xEE103184);
        const auto native=aimp::NativePath(e);assert(native.count==4&&!native.ids[4]&&native.ids[3]==e.path.ids[3]);}
    assert(aimp::ParentHash(aimp::pickup_catalog::Entries()[0].path)==0x0F7F6F4B);
    assert(!aimp::manageSpawned); // product default: spawned sources are observed, their collection stays retail
    GrantAndPartial();RefusalAndRetirement();PermitTimeoutAndRelayRoundTrip();RemoteAdmission();MaterialCollection();SpawnedSupply();SpawnedIdentityRefusal();
    SpawnedRetailByDefault();SourceCallbackIngress();SourceRefusalAndCancellation();
    std::puts("pickup native adapter: typed spawned (native GCIP_WorldPickup) and static ancestry, spawned sources observed but retail by default, ammo/material readback, partial payload, duplicate permit, late refusal, retryable permit timeout, relay round trip, exact retirement and peer input admission PASS (native doubles)");}
