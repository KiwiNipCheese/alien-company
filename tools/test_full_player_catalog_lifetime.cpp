// The actual API/ledger/walker, explicit native
// boundary doubles. This fixture is not native acceptance or hook installation.
#include "game/full_player_catalog_lifetime.cpp"
#include <cassert>
#include <cstdio>
#include <algorithm>

namespace fixture {
uintptr_t base=0;uint32_t generation=7;
unsigned constructs=0,initializes=0,allocates=0,frees=0,resets=0,releases=0,loads=0,lookups=0,constructCatalogs=0,commits=0;
bool nestedReset=false,insideReset=false,unobservedPool=false,equipmentReady=true,deathReady=true,copyPresent=false,commitResult=true;
uintptr_t expectPendingReset=0;
unsigned scratchCount=0;bool uncoveredDuringLoad=false;
bool skipPrivate=false,emptyEvidence=true,expectRetirementScope=false;
bool startupDefault=false,skipInitialCatalogs=false,poolLockInitialized=false;
unsigned allocationFault=0;
alignas(16) unsigned char pool[0x200]{},stringPool[0x200]{},root[0x500]{},world[0x80]{},own[0xD0]{};
unsigned char* sharedBacking=nullptr;unsigned char* shared=nullptr;
unsigned char cathodePool[16]{},manager[16]{},characters[0x90]{},local[0x3B00]{},profile[16]{},remoteBody[0x3B00]{},inventory[16]{};
unsigned char localRecognition[0x50]{},localService[0x40]{},localInventory[0x3BD0]{},localInputRoot[0x1100]{};
uint32_t playerArray[1]{};
struct Store {alignas(16) unsigned char prefix[16]{},rows[9000][256]{};unsigned next=0;} sharedStore,privateStore,strings;
aimp::catalog_lifetime::Allocation lastScratchPin;
uintptr_t sharedItem=0,privateItem=0,sharedName=0,privateName=0;
uintptr_t unrelatedAllocation=0;
aimp::FullPlayerRetirementSnapshot retired;
aimp::FullPlayerNativeContext context;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,unsigned offset,uint32_t value){std::memcpy(reinterpret_cast<void*>(p+offset),&value,4);}
uintptr_t __fastcall ConstructPool(void* self,void*){++constructs;W(P(self),0,uint32_t(base+0xF02800));return P(self);}
uintptr_t __fastcall Allocate(void* self,void*,uint32_t bytes,uint32_t alignment){
    ++allocates;assert((self==pool||self==stringPool)&&bytes<=256&&(alignment==16||(bytes==0xD0&&alignment==4)));
    W(P(self),0x74,aimp::Word(P(self)+0x74)+bytes+8);
    if(!aimp::loadingCatalog){assert(bytes==0xD0);
        if(allocationFault==1)aimp::PoolReset(self,nullptr,false);
        if(allocationFault==2)W(P(self),0x14,aimp::Word(P(self)+0x14)+4);
        if(allocationFault==3)++generation;
        if(allocationFault==4)W(P(root),0x40C,uint32_t(P(stringPool)));
        const auto result=unrelatedAllocation?unrelatedAllocation:P(shared);W(result-4,0,allocationFault==5?0xD1:0xD0);
        return allocationFault==6?0:result;}
    const auto* c=aimp::ledger.FindCatalog(aimp::loadingCatalog);assert(c);
    auto& store=self==stringPool?strings:c->pointer==P(shared)?sharedStore:privateStore;
    assert(store.next<9000);auto pointer=P(store.rows[store.next++]);std::memset(reinterpret_cast<void*>(pointer),0,256);
    W(pointer-4,0,bytes);return pointer;
}
void __fastcall Free(void* self,void*,uintptr_t allocation){++frees;assert(self==pool||self==stringPool);
    const auto* a=aimp::ledger.Find(allocation);assert(!a||!a->alive);
    assert(aimp::ledger.PoolCurrent(*aimp::ledger.FindPool(P(self)))); // Only this allocation was invalidated.
    assert(aimp::FullPlayerCatalogLifetimeRead(P(own)).inflight>=1); // Original callback is outside proof lock.
}
void __fastcall Reset(void* self,void*,bool){++resets;assert(self==pool||self==stringPool);
    assert(!aimp::ledger.PoolCurrent(*aimp::ledger.FindPool(P(self))));
    if(expectPendingReset){const auto* a=aimp::ledger.Find(expectPendingReset);assert(a&&!aimp::ledger.ResetRetired(*a));}
    if(nestedReset&&!insideReset){insideReset=true;aimp::PoolReset(self,nullptr,false);insideReset=false;}
    W(P(self),0x74,aimp::Word(P(self)+0x74)+8);
}
bool __fastcall Release(void* self,void*){++releases;assert(!aimp::ledger.FindPool(P(self))->live);W(P(self),0x14,0);return true;}
bool __fastcall Initialize(void* self,void*,uintptr_t a0,uintptr_t a1,uintptr_t a2,uintptr_t a3,uintptr_t a4,uintptr_t a5,uintptr_t a6,
                           uintptr_t a7,uintptr_t a8,uintptr_t a9,uintptr_t a10,uintptr_t a11,uintptr_t a12,uintptr_t a13){
    ++initializes;assert(self==pool&&a0==1&&a13==14);(void)a1;(void)a2;(void)a3;(void)a4;(void)a5;(void)a6;
    (void)a7;(void)a8;(void)a9;(void)a10;(void)a11;(void)a12;
    assert(!aimp::ledger.PoolCurrent(*aimp::ledger.FindPool(P(pool))));
    aimp::PoolReset(pool,nullptr,false);aimp::PoolReset(pool,nullptr,false);return true;
}
uintptr_t __cdecl Aligned(uint32_t bytes,uint32_t alignment){
    if(unobservedPool)return P(privateStore.rows[31]);
    return aimp::PoolAllocateObserved(pool,bytes,alignment,base+0x4A0594);
}
uintptr_t __fastcall ConstructCatalog(void* self,void*){++constructCatalogs;std::memset(self,0,0xD0);
    constexpr unsigned headers[]={0,0xC,0x18,0x24,0x30,0x3C,0x4C,0x58,0x64,0x70,0x7C,0x88,0x94,0xA0,0xAC,0xB8,0xC4};
    for(auto h:headers)W(P(self),h,uint32_t(base+0xEF3EA4));return P(self);
}
uintptr_t __cdecl Definition(const char* name){++lookups;assert(!std::strcmp(name,"weapon"));return sharedItem;}
void __fastcall LoadCatalog(void* self,void*){
    ++loads;if(aimp::Word(P(self)+0x48))return;
    const bool sharedLoad=self==shared;const auto item=aimp::AlignedAllocate(sharedLoad?0x5C:0x58,16);
    if(unobservedPool)return; // Unknown allocator refuses before dereferencing its result.
    const auto node=aimp::AlignedAllocate(12,16);const auto name=aimp::PoolAllocate(stringPool,nullptr,16,16);
    std::memcpy(reinterpret_cast<void*>(name),sharedLoad?"weapon":"ammo",sharedLoad?7:5);
    W(item,0,uint32_t(base+(sharedLoad?0xEF4108:0xEF40B0)));W(item,0xC,sharedLoad?1:5);
    W(item,4,uint32_t(name));W(item,8,uint32_t(name));W(item,0x44,uint32_t(name)); // Aliases, one allocation.
    if(sharedLoad){sharedItem=item;sharedName=name;}
    else{privateItem=item;privateName=name;W(item,0x50,uint32_t(aimp::SharedDefinition("weapon")));}
    W(node,0,uint32_t(item));W(P(self),4,uint32_t(node));W(P(self),8,uint32_t(node));W(P(self),0x48,1);
    for(unsigned n=0;n<scratchCount;++n){const auto temporary=aimp::AlignedAllocate(16,16);
        assert(temporary);const auto* observed=aimp::ledger.Find(temporary);assert(observed);lastScratchPin=*observed;}
    if(uncoveredDuringLoad){W(P(self),0x28,uint32_t(node));W(P(self),0x2C,uint32_t(node));}
}
void FreshLocal(){
    W(base+0x134EF3C,0,uint32_t(P(cathodePool)));W(P(cathodePool),4,1);W(base+0x134EF40,0,uint32_t(P(manager)));
    W(base+0x12F0C88,0,uint32_t(P(world)));W(P(world),8,uint32_t(P(characters)));W(P(world),0x40,uint32_t(P(shared)));
    W(P(characters),0x80,uint32_t(P(playerArray)));W(P(characters),0x84,1);playerArray[0]=uint32_t(P(local));
    W(P(local),0,uint32_t(base+0xEF5D80));W(P(local),0x50,10);W(P(local),0x54,111);W(P(local),0x58,222);
    W(P(local),0x64,uint32_t(P(profile)));W(P(profile),4,0);W(P(local),0x33C,100);W(P(local),0x7C8,0x100);
    W(P(local),0x34D8,0);W(P(local),0x35A4,uint32_t(P(local)));
    W(P(local),0x31C,uint32_t(P(localRecognition)));W(P(local),0x3AD0,uint32_t(P(localService)));
    W(P(localService),0,uint32_t(base+0xEB19F0));W(P(localService),0x24,uint32_t(P(local)));
    W(P(world),0x44,uint32_t(P(localInventory)));W(P(localInventory),0x3BC0,uint32_t(P(local)));
    W(base+0x1359B44,0,uint32_t(P(localInputRoot)));W(P(localRecognition),0x44,uint32_t(P(localInputRoot)+0x48));
    W(P(localInputRoot),0x48,uint32_t(base+0xFE3B28));W(P(localInputRoot),0x48+0x1054,41);
}
void Setup(){using namespace aimp;
    if(!base){base=P(VirtualAlloc(nullptr,0x1360000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(base);
        InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));}
    if(!sharedBacking){sharedBacking=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x1000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        assert(sharedBacking);shared=sharedBacking+16;}
    std::memset(&ledger,0,sizeof(ledger));ledger.reason="fixture_empty";
    if(poolLockInitialized)DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(pool+0x7C));
    std::memset(pool,0,sizeof(pool));std::memset(stringPool,0,sizeof(stringPool));
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(pool+0x7C));poolLockInitialized=true;
    sharedStore.next=privateStore.next=strings.next=0;unrelatedAllocation=0;
    image=base;installed=true;attempted=true;loadingCatalog=0;loadDepth=0;rootAllocation=nullptr;lastPreparation={};lastAttempt={};loadProof={};lastClosure={};
    worldReadback={};firstWorldRefusal={};
    firstRootAllocation={};
    adapterModule=0;retired={};context={};generation=startupDefault?0:7;preparationReason="fixture_empty";allocationFault=0;
    constructs=initializes=allocates=frees=resets=releases=loads=lookups=constructCatalogs=commits=0;
    nestedReset=insideReset=unobservedPool=copyPresent=expectRetirementScope=false;expectPendingReset=0;equipmentReady=deathReady=commitResult=true;
    W(base+0x134B888,0,uint32_t(P(root)));W(P(root),0,uint32_t(P(pool)));W(P(root),0x404,uint32_t(P(pool)));
    W(P(root),0x40C,uint32_t(P(pool)));W(base+0x134B750,0,uint32_t(base+0x4A0570));FreshLocal();
    constexpr unsigned slots[]={4,8,0xC,0x14,0x18},targets[]={0x4AA740,0x4AACC0,0x4AAD70,0x4AA5E0,0x4A9E70};
    for(unsigned n=0;n<5;++n)W(base+0xF02800,slots[n],uint32_t(base+targets[n]));
    const auto arena=(std::min)(P(sharedBacking),(std::min)(P(&sharedStore),P(&privateStore)));
    const auto end=(std::max)(P(sharedBacking)+0x1000,(std::max)(P(&sharedStore)+sizeof(sharedStore),P(&privateStore)+sizeof(privateStore)));
    W(P(pool),0x14,uint32_t(arena));W(P(pool),4,uint32_t(end-arena));W(P(pool),8,4);
    originalPoolConstruct=reinterpret_cast<Construct>(&ConstructPool);
    originalInitialize=reinterpret_cast<aimp::Initialize>(&fixture::Initialize);
    originalAllocate=reinterpret_cast<aimp::Allocate>(&fixture::Allocate);originalFree=reinterpret_cast<aimp::Free>(&fixture::Free);
    originalReset=reinterpret_cast<aimp::Reset>(&fixture::Reset);originalRelease=reinterpret_cast<aimp::Release>(&fixture::Release);
    originalGenericAllocate=&Aligned;originalCatalogConstruct=reinterpret_cast<Construct>(&ConstructCatalog);
    originalCatalogLoad=reinterpret_cast<Load>(&LoadCatalog);originalDefinition=&Definition;
    if(startupDefault)ConstructPool(pool,nullptr);else PoolConstruct(pool,nullptr);
    PoolConstruct(stringPool,nullptr);
    if(skipInitialCatalogs)return;
    assert(AlignedAllocateObserved(0xD0,4,base+0x3DA922)==P(shared)); // Exact world-root allocation caller.
    CatalogConstruct(shared,nullptr);CatalogLoad(shared,nullptr);
    if(skipPrivate)std::memset(own,0,sizeof(own));
    else{CatalogConstruct(own,nullptr);CatalogLoad(own,nullptr);
        assert(CheckClosure(ledger.FindCatalogPointer(P(own))->constructor).complete);}
}
aimp::FullPlayerCatalogLoadReservation Reserve(){
    retired.ready=true;retired.consumedSerial=retired.receipt.serial=19;retired.receipt.owner.generation=generation;
    retired.receipt.world=P(world);retired.receipt.owner.inventory=P(inventory);
    retired.receipt.bodyDestroyed=retired.receipt.executorDestroyed=retired.receipt.serviceDestroyed=retired.receipt.inventoryReset=retired.receipt.inputDestroyed=true;
    return {19,11,22,33,4,generation,generation+1,P(own),P(shared)};
}
bool Commit(uint64_t serial,uintptr_t catalog,const aimp::FullPlayerNativeContext& owner) noexcept {
    ++commits;assert(serial==19&&catalog==P(own)&&owner.body==P(remoteBody));
    assert(aimp::FullPlayerCatalogLifetimeRebindScope(serial,catalog,owner));
    assert(aimp::FullPlayerCatalogLifetimeRetirementScope(serial,catalog,owner)==expectRetirementScope);return commitResult;
}
void NewCopy(){copyPresent=true;context={base,P(remoteBody),P(local),P(inventory),generation,20,10};
    W(P(remoteBody),0x54,333);W(P(remoteBody),0x58,444);}
void ReloadShared(){using namespace aimp;
    sharedStore.next=0;assert(AlignedAllocateObserved(0xD0,4,base+0x3DA922)==P(shared));
    CatalogConstruct(shared,nullptr);CatalogLoad(shared,nullptr);
}
void StartupDefaultAllocationOrigin(){using namespace aimp;using namespace catalog_lifetime;
    startupDefault=true;skipInitialCatalogs=true;Setup();
    assert(!ledger.FindPool(P(pool))&&generation==0);
    // The earlier current-pool snapshot may differ; actual native self is the
    // selected pool. Only the completed published default origin is admitted.
    W(P(root),0x404,uint32_t(P(stringPool)));
    const auto calls=allocates;
    assert(AlignedAllocateObserved(0xD0,4,base+0x3DA922)==P(shared)&&allocates==calls+1);
    const auto* p=ledger.FindPool(P(pool));assert(p&&p->origin==PoolOrigin::FreshAllocationReturn&&
        !p->constructed&&p->constructor&&p->allocationObserved&&ledger.PoolCurrent(*p));
    assert(p->witness.router==P(root)&&p->witness.member==0x40C&&p->witness.generation==0);
    CatalogConstruct(shared,nullptr);CatalogLoad(shared,nullptr);
    CatalogConstruct(own,nullptr);CatalogLoad(own,nullptr);
    auto key=Reserve();assert(FullPlayerCatalogLifetimePrepareLoad(key));
    const auto read=FullPlayerCatalogLifetimeRead();
    assert(read.sharedRootCurrent&&read.sharedTranscriptCurrent&&read.dependencyClosureComplete&&
        read.allocationObservedPools==1&&read.constructorPools==1&&!read.sharedRootPoolConstructorReturn&&
        read.sharedRootAllocationObserved&&read.sharedRootPool==P(pool)&&read.rootAllocationAttempted&&read.rootAllocationObserved&&
        !read.rootAllocationGeneration&&read.rootAllocationPool==P(pool)&&read.rootAllocationResult==P(shared));
    const auto oldRoot=*ledger.Find(P(shared)),oldItem=*ledger.Find(privateItem);
    assert(FullPlayerCatalogLifetimeCommitLoad(key));++generation;
    PoolReset(pool,nullptr,false);PoolReset(stringPool,nullptr,false);strings.next=0;ReloadShared();
    assert(ledger.ResetRetired(oldRoot)&&ledger.ResetRetired(oldItem)&&!ledger.Matches(oldRoot));
    assert(!FullPlayerCatalogLifetimeFinishLoad(key));
    FullPlayerCatalogLifetimePhase(base,manager,0);
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&loadProof.reconstructed);
    uint32_t pair[2]={333,444};assert(FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));NewCopy();
    assert(FullPlayerCatalogLifetimeRebind(19,context,&Commit));

    for(unsigned fault=1;fault<=6;++fault){Setup();allocationFault=fault;
        const auto count=allocates;const auto result=AlignedAllocateObserved(0xD0,4,base+0x3DA922);
        assert(allocates==count+1&&(fault==6?!result:result==P(shared)));
        assert(!ledger.Find(P(shared)));
        p=ledger.FindPool(P(pool));assert(!p||!ledger.PoolCurrent(*p));}
    // Missed initial constructor is not permission for ordinary, wrong-phase,
    // unknown nondefault or arbitrary208-byte allocation adoption.
    for(unsigned denied=0;denied<5;++denied){Setup();
        if(denied==0)generation=1;
        if(denied==1)W(P(root),0x40C,uint32_t(P(stringPool)));
        if(denied==2)W(base+0x134B750,0,0);
        if(denied==3)ledger.CatalogConstructed(P(own),0);
        const auto caller=base+(denied==4?0x3DA923:0x3DA922);
        assert(AlignedAllocateObserved(0xD0,4,caller)==P(shared)&&!ledger.Find(P(shared)));
        p=ledger.FindPool(P(pool));assert(!p||!ledger.PoolCurrent(*p));}
    Setup();const auto pending=ledger.Begin(P(pool),Operation::Initialize);
    assert(pending.invocation&&ledger.FindPool(P(pool))->invalidating==1);
    assert(AlignedAllocateObserved(0xD0,4,base+0x3DA922)==P(shared)&&!ledger.Find(P(shared)));
    assert(ledger.End(pending)&&!ledger.PoolCurrent(*ledger.FindPool(P(pool))));
    CatalogConstruct(shared,nullptr);assert(ledger.FindCatalogPointer(P(shared))->failed); // Never retro-enroll old bytes.
    // A future exact free invalidates the observed root at entry.
    Setup();assert(AlignedAllocateObserved(0xD0,4,base+0x3DA922)==P(shared));
    const auto retained=*ledger.Find(P(shared));CatalogConstruct(shared,nullptr);
    PoolFree(pool,nullptr,P(shared));assert(!ledger.Matches(retained)&&FullPlayerCatalogLifetimeRead(P(shared)).failed);
    startupDefault=skipInitialCatalogs=false;
}
void OriginalPlayerWorldIdentity(){using namespace aimp;
    Setup();auto key=Reserve();
    assert(FullPlayerCatalogLifetimePrepareLoad(key)&&FullPlayerCatalogLifetimeCommitLoad(key));++generation;
    const auto nativeConstructions=constructCatalogs,nativeLoads=loads;
    for(const uint32_t kind:{9u,1u,2u}){
        W(P(profile),4,kind);assert(!FullPlayerCatalogLifetimeFinishLoad(key));
        const auto read=FullPlayerCatalogLifetimeRead();
        assert(read.worldReadback.attempted&&!read.worldReadback.complete&&read.worldReadback.profileKind==kind&&
            read.worldReadback.local==P(local)&&read.worldReadback.localId==10&&read.worldReadback.profile==P(profile)&&
            read.worldReadback.generation==generation&&read.worldReadback.expectedGeneration==generation&&
            !std::strcmp(read.worldReadback.reason,"fresh_world_local_profile_not_original_player"));
        assert(read.firstWorldRefusal.profileKind==9&&read.firstWorldRefusal.local==P(local));
    }
    const auto first=FullPlayerCatalogLifetimeRead().firstWorldRefusal;
    W(P(local),0x64,1);assert(!FullPlayerCatalogLifetimeFinishLoad(key));
    assert(!std::strcmp(FullPlayerCatalogLifetimeRead().worldReadback.reason,"fresh_world_local_profile_unreadable"));
    W(P(local),0x64,uint32_t(P(profile)));W(P(profile),4,0);
    const auto refuse=[&](uintptr_t object,unsigned offset,uint32_t replacement,const char* reason){
        const auto old=Word(object+offset);W(object,offset,replacement);
        assert(!FullPlayerCatalogLifetimeFinishLoad(key));const auto read=FullPlayerCatalogLifetimeRead();
        assert(!read.worldReadback.complete&&!std::strcmp(read.worldReadback.reason,reason));
        assert(read.firstWorldRefusal.atMs==first.atMs&&read.firstWorldRefusal.profileKind==9&&
            !std::strcmp(read.firstWorldRefusal.reason,first.reason));
        W(object,offset,old);
    };
    refuse(P(local),0x35A4,uint32_t(P(remoteBody)),"fresh_world_local_executor_owner_changed");
    refuse(P(localService),0x24,uint32_t(P(remoteBody)),"fresh_world_local_service_owner_changed");
    refuse(P(localService),0,uint32_t(base+0x1234),"fresh_world_local_service_owner_changed");
    refuse(P(localRecognition),0x44,uint32_t(P(localInputRoot)+0x4C),"fresh_world_local_input_owner_changed");
    refuse(P(localInputRoot),0x48,uint32_t(base+0x1234),"fresh_world_local_input_owner_changed");
    refuse(P(localInputRoot),0x48+0x1054,40,"fresh_world_local_input_owner_changed");
    refuse(P(localInventory),0x3BC0,uint32_t(P(remoteBody)),"fresh_world_local_inventory_owner_changed");
    assert(constructCatalogs==nativeConstructions&&loads==nativeLoads&&!loadProof.ready&&!loadProof.claimed);
    const auto current=FullPlayerCatalogLifetimeRead().worldReadback;
    auto foreign=key;++foreign.hostNonce;assert(!FullPlayerCatalogLifetimeFinishLoad(foreign));
    assert(FullPlayerCatalogLifetimeRead().worldReadback.reason==current.reason);
    FullPlayerCatalogLifetimeCancelLoad(key); // A committed lease cannot be cancelled or erase its first refusal.
    assert(FullPlayerCatalogLifetimeRead().firstWorldRefusal.atMs==first.atMs);
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&loadProof.localExecutor==P(local)+0x3570);
    assert(FullPlayerCatalogLifetimeRead().worldReadback.complete&&FullPlayerCatalogLifetimeRead().firstWorldRefusal.profileKind==9);
    // The separate AI-component field is not a player action-container pin.
    assert(!Word(P(local)+0x34D8)&&FullPlayerCatalogLifetimeConstructionReady(19,generation));
    W(P(local),0x34D8,0x3D7C308C);assert(FullPlayerCatalogLifetimeConstructionReady(19,generation));
    uint32_t pair[2]={333,444};W(P(local),0x35A4,uint32_t(P(remoteBody)));
    assert(!FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair)&&!loadProof.claimed);
    W(P(local),0x35A4,uint32_t(P(local)));
    assert(FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));NewCopy();
    W(P(localService),0x24,uint32_t(P(remoteBody)));assert(!FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&!commits);
    W(P(localService),0x24,uint32_t(P(local)));
    assert(FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&loadProof.consumed);
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return fixture::retired;}
bool FullPlayerEquipmentReuseReady(){return fixture::equipmentReady;}
bool FullPlayerEquipmentRetiredCatalogEmpty(uint64_t serial,uintptr_t own,uintptr_t shared){return
    fixture::skipPrivate&&fixture::emptyEvidence&&serial==fixture::retired.consumedSerial&&serial&&
    own==fixture::P(fixture::own)&&shared==fixture::P(fixture::shared)&&fixture::equipmentReady;}
bool FullPlayerDeathRetirementAllowsConstruction(){return fixture::deathReady;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=fixture::context;return fixture::copyPresent;}
bool HookFunction(void*,void*,void**){return false;}
bool HookFunctionBatch(const FunctionHook*,std::size_t){return false;}
}
int main(){using namespace aimp;using namespace fixture;
    StartupDefaultAllocationOrigin();
    OriginalPlayerWorldIdentity();
    // Two full native loader invocations share the fixed arena. Completed
    // typed closure drops only unreachable loader scratch, so the second
    // load does not require a larger registry. Native records/roots remain.
    scratchCount=8300;Setup();
    assert(!ledger.failed&&FullPlayerCatalogLifetimeRead(P(own)).transcriptCurrent);
    unsigned rows=0;for(const auto& a:ledger.allocations)rows+=a.pointer!=0;
    assert(rows==7&&!ledger.Find(lastScratchPin.pointer)&&!ledger.Matches(lastScratchPin));
    const auto rootPin=*ledger.Find(P(shared));const auto serial=rootPin.serial,ledgerSerial=ledger.serial;
    const auto allocationCalls=allocates;
    for(unsigned n=0;n<catalog_lifetime::MaxAllocations+1;++n){unrelatedAllocation=P(privateStore.rows[8500+n%300]);
        assert(AlignedAllocateObserved(0xD0,4,base+0x3DA923)==unrelatedAllocation&&!ledger.Find(unrelatedAllocation));}
    unrelatedAllocation=0;
    assert(!ledger.failed&&ledger.Matches(rootPin)&&ledger.Find(P(shared))->serial==serial&&ledger.serial==ledgerSerial);
    assert(allocates==allocationCalls+catalog_lifetime::MaxAllocations+1); // Original once, no unscoped ledger traffic.
    scratchCount=0;Setup();scratchCount=3;uncoveredDuringLoad=true;
    CatalogConstruct(own,nullptr);CatalogLoad(own,nullptr);
    assert(ledger.Find(lastScratchPin.pointer)&&FullPlayerCatalogLifetimeRead(P(own)).failed);
    assert(!std::strcmp(FullPlayerCatalogLifetimeRead(P(own)).reason,"catalog_reserved_list_nonempty"));
    // An incomplete schema walk is not permission to prune any allocation.
    scratchCount=0;uncoveredDuringLoad=false;
    Setup();auto view=FullPlayerCatalogLifetimeRead(P(own));
    assert(constructs==2&&loads==2&&allocates==7&&lookups==1);
    assert(view.loaded&&!view.failed&&view.transcriptCurrent&&view.retainedAllocations==3&&view.borrowedDefinitions==1);
    // A completed exact allocation is valid while another non-destructive
    // allocation on that pool is still running. Real native loading is not
    // globally quiescent; whole-pool invalidation remains a hard fence.
    {
        using namespace catalog_lifetime;
        const auto token=ledger.FindCatalogPointer(P(own))->constructor;
        auto* cat=ledger.FindCatalog(token);cat->loaded=false;cat->loading=true;
        const auto other=ledger.Begin(P(pool),Operation::Allocate);
        const auto ours=ledger.Begin(P(pool),Operation::Allocate);
        assert(ledger.End(ours)&&ledger.ObserveAllocation(ours,P(privateStore.rows[30]),16,token));
        assert(ledger.PoolCurrent(*ledger.FindPool(P(pool)))&&ledger.Matches(*ledger.Find(privateItem)));
        assert(ledger.End(other));cat->loading=false;cat->loaded=true;
        auto unrelated=ledger.Begin(P(pool),Operation::Free,P(privateStore.rows[29]));
        assert(ledger.TranscriptCurrent(token)&&ledger.RootCurrent(token,adapterModule));assert(ledger.End(unrelated));
        cat->loaded=false;cat->loading=true;
        const auto beforeReset=ledger.Begin(P(pool),Operation::Allocate);
        const auto reset=ledger.Begin(P(pool),Operation::Reset);
        assert(ledger.End(beforeReset)&&!ledger.ObserveAllocation(beforeReset,P(privateStore.rows[29]),16,token));
        assert(!ledger.PoolCurrent(*ledger.FindPool(P(pool)))&&ledger.End(reset));
        assert(!ledger.ObserveAllocation(beforeReset,P(privateStore.rows[29]),16,token));
    }
    Setup();
    auto prior=*ledger.Find(privateItem);const auto resetBefore=ledger.FindPool(P(pool))->resetInvoked;
    W(P(pool),0x74,0x123456);assert(ledger.Matches(prior)&&ledger.FindPool(P(pool))->resetInvoked==resetBefore);
    expectPendingReset=prior.pointer;nestedReset=true;PoolReset(pool,nullptr,false);const auto p=*ledger.FindPool(P(pool));
    assert(resets==2&&p.resets==2&&p.returns==2&&p.resetInvoked==p.resetReturned&&!p.inflight);
    assert(!ledger.Matches(prior)&&ledger.ResetRetired(prior)&&!FullPlayerCatalogLifetimeRead(P(own)).transcriptCurrent);
    assert(!ledger.Find(prior.pointer)); // Reclaimed only after completed nested native reset.

    Setup();prior=*ledger.Find(privateItem);PoolFree(pool,nullptr,privateItem);
    assert(frees==1&&!ledger.Matches(prior)&&FullPlayerCatalogLifetimeRead(P(own)).failed&&!ledger.ResetRetired(prior));
    privateStore.next=0;CatalogConstruct(own,nullptr);CatalogLoad(own,nullptr);assert(!ledger.Matches(prior));

    Setup();prior=*ledger.Find(privateItem);PoolInitialize(pool,nullptr,1,2,3,4,5,6,7,8,9,10,11,12,13,14);
    assert(initializes==1&&resets==2&&!ledger.Matches(prior)&&ledger.ResetRetired(prior));
    Setup();prior=*ledger.Find(privateItem);PoolRelease(pool,nullptr);assert(releases==1&&ledger.ResetRetired(prior));
    PoolConstruct(pool,nullptr);assert(!ledger.Matches(prior)&&!ledger.ResetRetired(prior)); // No old reset-history substitution.

    Setup();unobservedPool=true;CatalogConstruct(own,nullptr);CatalogLoad(own,nullptr);assert(FullPlayerCatalogLifetimeRead(P(own)).failed);
    const auto failure=FullPlayerCatalogLifetimeRead(P(own));
    assert(failure.failedAllocation==P(privateStore.rows[31])&&!failure.failedPool&&failure.failedBytes==0x58);
    ledger.CatalogFail(failure.constructor,"later_secondary_failure");assert(!std::strcmp(FullPlayerCatalogLifetimeRead(P(own)).reason,failure.reason));
    // The first failed reservation must expose both real catalog identities;
    // it must not fabricate a successful reservation or hide the private fault.
    auto failedKey=Reserve();assert(!FullPlayerCatalogLifetimePrepareLoad(failedKey));
    auto failedView=FullPlayerCatalogLifetimeRead();assert(failedView.catalog==P(own)&&failedView.observed&&failedView.failed&&
        failedView.sharedCatalog==P(shared)&&failedView.sharedObserved&&failedView.sharedLoaded&&!failedView.reservationCreated);
    Setup();failedKey=Reserve();*ledger.FindCatalogPointer(P(shared))={};
    assert(!FullPlayerCatalogLifetimePrepareLoad(failedKey));failedView=FullPlayerCatalogLifetimeRead();
    assert(failedView.observed&&!failedView.sharedObserved&&!failedView.reservationCreated&&
        !std::strcmp(failedView.preparationReason,"cross_load_shared_catalog_constructor_not_observed"));
    Setup();const auto target=*ledger.Find(sharedItem);PoolReset(stringPool,nullptr,false);
    assert(ledger.Matches(target)&&!FullPlayerCatalogLifetimeRead(P(own)).transcriptCurrent); // Object survives, name does not.

    Setup();auto ownToken=ledger.FindCatalogPointer(P(own))->constructor;
    W(privateItem,0,uint32_t(base+0x1234));assert(!CheckClosure(ownToken).complete);
    Setup();ownToken=ledger.FindCatalogPointer(P(own))->constructor;
    W(P(own),0x28,Word(P(own)+4));W(P(own),0x2C,Word(P(own)+8));
    const auto unknown=CheckClosure(ownToken);assert(!unknown.complete&&!std::strcmp(unknown.reason,"catalog_reserved_list_nonempty"));
    Setup();ownToken=ledger.FindCatalogPointer(P(own))->constructor;W(privateItem,0x44,0x1234);
    assert(!CheckClosure(ownToken).complete); // Composite string is owned, not a literal.

    Setup();auto key=Reserve();deathReady=false;
    assert(!FullPlayerCatalogLifetimePrepareLoad(key)&&!lastPreparation.retiredSerial);
    deathReady=true;assert(FullPlayerCatalogLifetimePrepareLoad(key));
    auto foreign=key;++foreign.hostNonce;FullPlayerCatalogLifetimeCancelLoad(foreign);assert(lastPreparation.retiredSerial==19);
    assert(!FullPlayerCatalogLifetimePrepareLoad(foreign));FullPlayerCatalogLifetimeCancelLoad(key);assert(!lastPreparation.retiredSerial);
    assert(FullPlayerCatalogLifetimePrepareLoad(key));deathReady=false;
    assert(!FullPlayerCatalogLifetimeCommitLoad(key)&&!loadProof.committed);
    deathReady=true;assert(FullPlayerCatalogLifetimeCommitLoad(key));
    assert(!FullPlayerCatalogLifetimeCommitLoad(key));FullPlayerCatalogLifetimeCancelLoad(key);assert(loadProof.committed);
    ++generation;W(P(local),0x54,0);W(P(local),0x58,0); // A readable zero native local pair is legitimate.
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&loadProof.ready&&!loadProof.reconstructed);
    const auto previousLink=Word(P(local)+0x7C8);W(P(local),0x7C8,previousLink+1);
    assert(!FullPlayerCatalogLifetimeFinishLoad(key));W(P(local),0x7C8,previousLink);
    uint32_t pair[2]={333,444};assert(FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));
    assert(!FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));NewCopy();
    auto wrong=context;++wrong.generation;assert(!FullPlayerCatalogLifetimeRebind(19,wrong,&Commit)&&!commits);
    commitResult=false;assert(!FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&!loadProof.consumed);
    commitResult=true;assert(FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&loadProof.consumed);
    assert(!FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&commits==2);

    Setup();key=Reserve();assert(FullPlayerCatalogLifetimePrepareLoad(key)&&FullPlayerCatalogLifetimeCommitLoad(key));
    ++generation;PoolReset(pool,nullptr,false);PoolReset(stringPool,nullptr,false);strings.next=0;ReloadShared();
    privateStore.next=0;const auto before=constructCatalogs;
    assert(!FullPlayerCatalogLifetimeFinishLoad(key)&&loadProof.rebuildPending&&constructCatalogs==before);
    FullPlayerCatalogLifetimePhase(base,manager,1);assert(constructCatalogs==before);
    FullPlayerCatalogLifetimePhase(base,reinterpret_cast<void*>(1),0);assert(constructCatalogs==before);
    FullPlayerCatalogLifetimePhase(base,manager,0);
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&loadProof.reconstructed&&constructCatalogs==before+1);
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&constructCatalogs==before+1); // No repeated native construction.

    Setup();key=Reserve();assert(FullPlayerCatalogLifetimePrepareLoad(key)&&FullPlayerCatalogLifetimeCommitLoad(key));
    ++generation;PoolReset(pool,nullptr,false);ReloadShared();assert(!FullPlayerCatalogLifetimeFinishLoad(key));
    assert(!std::strcmp(preparationReason,"private_catalog_not_wholly_retired_by_completed_native_reset"));

    // An early player failure can retire a body before its first equipment
    // catalog exists. Exact empty evidence permits first native construction
    // after the coordinated load, never a fabricated old constructor receipt.
    skipPrivate=true;Setup();key=Reserve();emptyEvidence=false;
    assert(!FullPlayerCatalogLifetimePrepareLoad(key));emptyEvidence=true;
    own[0]=1;assert(!FullPlayerCatalogLifetimePrepareLoad(key));own[0]=0;
    assert(FullPlayerCatalogLifetimePrepareLoad(key)&&loadProof.privateUninitialized&&!loadProof.privateToken);
    emptyEvidence=false;assert(!FullPlayerCatalogLifetimeCommitLoad(key));emptyEvidence=true;
    assert(FullPlayerCatalogLifetimeCommitLoad(key));++generation;
    const auto emptyBefore=constructCatalogs;
    assert(!FullPlayerCatalogLifetimeFinishLoad(key)&&loadProof.rebuildPending&&constructCatalogs==emptyBefore);
    FullPlayerCatalogLifetimePhase(base,manager,1);assert(constructCatalogs==emptyBefore);
    FullPlayerCatalogLifetimePhase(base,manager,0);
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&constructCatalogs==emptyBefore+1&&loadProof.initializedAfterLoad&&!loadProof.reconstructed);
    assert(FullPlayerCatalogLifetimeRead().privateUninitialized&&FullPlayerCatalogLifetimeRead().initializedAfterLoad);
    assert(FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));NewCopy();
    assert(FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&!FullPlayerCatalogLifetimeRebind(19,context,&Commit));

    Setup();key=Reserve();CatalogConstruct(own,nullptr);
    assert(!FullPlayerCatalogLifetimePrepareLoad(key)); // A partial constructor is not empty.
    Setup();key=Reserve();assert(FullPlayerCatalogLifetimePrepareLoad(key)&&FullPlayerCatalogLifetimeCommitLoad(key));
    ++generation;assert(!FullPlayerCatalogLifetimeFinishLoad(key));unobservedPool=true;
    FullPlayerCatalogLifetimePhase(base,manager,0);unobservedPool=false;const auto failedConstructors=constructCatalogs;
    assert(!FullPlayerCatalogLifetimeFinishLoad(key));FullPlayerCatalogLifetimePhase(base,manager,0);
    assert(constructCatalogs==failedConstructors&&!loadProof.ready); // Failed first load is never retried or retagged empty.
    skipPrivate=false;
    // A claimed real copy may fail before any physical baseline. Cleanup can
    // consume the same exact construction once, without any gameplay receipt.
    for(bool first:{false,true}){
        skipPrivate=first;Setup();key=Reserve();
        assert(FullPlayerCatalogLifetimePrepareLoad(key)&&FullPlayerCatalogLifetimeCommitLoad(key));++generation;
        if(!FullPlayerCatalogLifetimeFinishLoad(key))FullPlayerCatalogLifetimePhase(base,manager,0);
        assert(FullPlayerCatalogLifetimeFinishLoad(key));NewCopy();expectRetirementScope=true;
        assert(!FullPlayerCatalogLifetimeAdoptRetirement(19,context,&Commit)&&!commits);
        assert(FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));
        W(P(remoteBody),0x58,445);assert(!FullPlayerCatalogLifetimeAdoptRetirement(19,context,&Commit));W(P(remoteBody),0x58,444);
        const auto savedType=Word(privateItem);W(privateItem,0,uint32_t(base+0x1234));
        assert(!FullPlayerCatalogLifetimeAdoptRetirement(19,context,&Commit));W(privateItem,0,savedType);
        auto foreign=context;++foreign.id;assert(!FullPlayerCatalogLifetimeAdoptRetirement(19,foreign,&Commit));
        commitResult=false;assert(!FullPlayerCatalogLifetimeAdoptRetirement(19,context,&Commit)&&!loadProof.consumed);
        commitResult=true;assert(FullPlayerCatalogLifetimeAdoptRetirement(19,context,&Commit));
        const auto cleanup=FullPlayerCatalogLifetimeRead();assert(cleanup.retirementAdopted&&cleanup.rebindConsumed);
        assert(!FullPlayerCatalogLifetimeAdoptRetirement(19,context,&Commit)&&!FullPlayerCatalogLifetimeRebind(19,context,&Commit));
        assert(!FullPlayerCatalogLifetimeConstructionReady(19,generation));
    }
    // A copy that goes without ever taking the catalog over spends its one use: the next load can be reserved again.
    skipPrivate=false;Setup();key=Reserve();assert(FullPlayerCatalogLifetimePrepareLoad(key)&&FullPlayerCatalogLifetimeCommitLoad(key));++generation;
    assert(FullPlayerCatalogLifetimeFinishLoad(key)&&!FullPlayerCatalogLifetimeLeave(19,generation));   // nothing was built for it yet
    assert(FullPlayerCatalogLifetimeClaimConstruction(19,generation,20,pair));NewCopy();
    auto other=context;++other.localId;assert(!FullPlayerCatalogLifetimeRebind(19,other,&Commit)&&!std::strcmp(FullPlayerCatalogLifetimeRebindRefusal(),"catalog_copy_context_changed"));
    W(P(remoteBody),0x58,445);assert(!FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&!std::strcmp(FullPlayerCatalogLifetimeRebindRefusal(),"catalog_claimed_for_another_copy"));W(P(remoteBody),0x58,444);
    commitResult=false;assert(!FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&!*FullPlayerCatalogLifetimeRebindRefusal());commitResult=true;
    assert(!FullPlayerCatalogLifetimeLeave(18,generation)&&!FullPlayerCatalogLifetimeLeave(19,generation+1)&&!loadProof.consumed);
    assert(FullPlayerCatalogLifetimeLeave(19,generation)&&loadProof.consumed&&!FullPlayerCatalogLifetimeLeave(19,generation));
    assert(!FullPlayerCatalogLifetimeRebind(19,context,&Commit)&&!std::strcmp(FullPlayerCatalogLifetimeRebindRefusal(),"catalog_already_taken_over"));
    skipPrivate=false;
    std::puts("prepared catalog closure/load/one-use cases passed (native boundaries only)");
}
