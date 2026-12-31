#include "game/full_player_catalog_lifetime.h"
#include "game/catalog_lifetime_ledger.h"
#include "game/catalog_dependency_schema.h"
#include "game/character_spawn.h"
#include "game/full_player_retirement.h"
#include "game/full_player_death_retirement.h"
#include "game/full_player_copy.h"
#include "game/npc_position_native.h"
#include "core/hooks.h"
#include "core/frame_cost.h"
#include <windows.h>
#include <cstring>
#include <vector>
#include <intrin.h>

namespace aimp { namespace {
using namespace catalog_lifetime;
using Construct=uintptr_t(__thiscall*)(void*);
using Allocate=uintptr_t(__thiscall*)(void*,uint32_t,uint32_t);
using Initialize=bool(__thiscall*)(void*,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,
                                 uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t,uintptr_t);
using Free=void(__thiscall*)(void*,uintptr_t);
using Reset=void(__thiscall*)(void*,bool);
using Release=bool(__thiscall*)(void*);
using GenericAllocate=uintptr_t(__cdecl*)(uint32_t,uint32_t);
using Load=void(__thiscall*)(void*);
using Lookup=uintptr_t(__cdecl*)(const char*);
Construct originalPoolConstruct=nullptr,originalCatalogConstruct=nullptr;
Allocate originalAllocate=nullptr;Free originalFree=nullptr;Reset originalReset=nullptr;
Initialize originalInitialize=nullptr;
Release originalRelease=nullptr;GenericAllocate originalGenericAllocate=nullptr;
Load originalCatalogLoad=nullptr;Lookup originalDefinition=nullptr;
uintptr_t image=0;bool installed=false,attempted=false;
SRWLOCK proofLock=SRWLOCK_INIT;
Ledger ledger;
thread_local uint64_t loadingCatalog=0;
thread_local unsigned loadDepth=0;
struct RootAllocationScope {uintptr_t pool=0,result=0;bool entered=false,observed=false;
    const char* reason="native_pool_call_not_observed";};
thread_local RootAllocationScope* rootAllocation=nullptr;
struct RootAllocationReadback {bool attempted=false,observed=false;uint32_t generation=0;
    uintptr_t pool=0,result=0;const char* reason="not_observed";} firstRootAllocation;
FullPlayerCatalogLoadReservation lastPreparation{};
FullPlayerCatalogLoadReservation lastAttempt{};
const char* preparationReason="not_requested";
uintptr_t adapterModule=0;
struct LoadProof {
    uint64_t privateToken=0,sharedToken=0;std::vector<Allocation> privateAllocations;
    uintptr_t privateInventory=0;
    bool committed=false,ready=false,reconstructed=false,building=false,rebuildPending=false,claimed=false,consumed=false;
    bool privateUninitialized=false,initializedAfterLoad=false;
    bool nativeBuildAttempted=false,retirementAdopted=false;
    uint32_t id=0,pair[2]{};uintptr_t world=0,manager=0,pool=0,local=0;uint32_t localId=0;
    uintptr_t localProfile=0,localLink=0,localExecutor=0,localRecognition=0,localService=0,sharedInventory=0,sharedInputRoot=0;
    uint32_t localLeaf=0,localParent=0;
} loadProof;
ClosureResult lastClosure{};
FullPlayerCatalogWorldReadback worldReadback,firstWorldRefusal;
struct RebindScope {uint64_t serial;uintptr_t catalog;FullPlayerNativeContext owner;bool retirement=false;};
thread_local const RebindScope* rebinding=nullptr;
thread_local bool rebuildingPhase=false;
uint32_t Word(uintptr_t at);
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){const auto pool=Word(image+0x134EF3C);
    if(image&&Word(pool+4)){section=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(section);}}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
struct Proof {bool write;explicit Proof(bool exclusive=true):write(exclusive){
    if(write)AcquireSRWLockExclusive(&proofLock);else AcquireSRWLockShared(&proofLock);}
    ~Proof(){if(write)ReleaseSRWLockExclusive(&proofLock);else ReleaseSRWLockShared(&proofLock);}};
bool Copy(uintptr_t at,void* out,size_t count){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),count);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t value=0;Copy(at,&value,4);return value;}
bool KnownPool(uintptr_t pool){return pool&&Word(pool)==image+0xF02800;}
bool SamePoolWitness(const PoolWitness& a,const PoolWitness& b,bool generation=true){return
    a.image==b.image&&a.router==b.router&&a.arena==b.arena&&a.bytes==b.bytes&&a.alignment==b.alignment&&
    a.member==b.member&&(!generation||a.generation==b.generation);}
bool ReadDefaultPool(uintptr_t pool,PoolWitness& out){
    out={};out.image=image;out.generation=CharacterSpawnGeneration();out.router=Word(image+0x134B888);out.member=0x40C;
    if(!out.router||Word(out.router+0x40C)!=pool||Word(image+0x134B750)!=image+0x4A0570||!KnownPool(pool))return false;
    constexpr uint32_t slots[]={4,8,0xC,0x14,0x18},targets[]={0x4AA740,0x4AACC0,0x4AAD70,0x4AA5E0,0x4A9E70};
    for(unsigned n=0;n<5;++n)if(Word(image+0xF02800+slots[n])!=image+targets[n])return false;
    uint32_t arena=0;
    if(!Copy(pool+0x14,&arena,4)||!Copy(pool+4,&out.bytes,4)||!Copy(pool+8,&out.alignment,4))return false;
    out.arena=arena;
    return arena&&out.bytes>=0xD8&&uint64_t(arena)+out.bytes<=UINT32_MAX&&out.alignment==4;
}
bool ReturnedBlock(const PoolWitness& p,uintptr_t pointer,uint32_t bytes,uint32_t alignment){
    uint32_t header=0;
    return pointer>=p.arena+4&&bytes&&alignment&&!(alignment&(alignment-1))&&!(pointer&(alignment-1))&&
        uint64_t(pointer)+bytes<=uint64_t(p.arena)+p.bytes&&Copy(pointer-4,&header,4)&&!(header&1)&&
        (header&~1u)>=bytes&&uint64_t(pointer)+(header&~1u)<=uint64_t(p.arena)+p.bytes;
}
struct PoolExecution {CRITICAL_SECTION* section=nullptr;
    explicit PoolExecution(uintptr_t pool,bool needed){if(needed&&KnownPool(pool)){
        section=reinterpret_cast<CRITICAL_SECTION*>(pool+0x7C);EnterCriticalSection(section);}}
    ~PoolExecution(){if(section)LeaveCriticalSection(section);}};
uintptr_t StaticRootModule(uintptr_t pointer){
    MEMORY_BASIC_INFORMATION memory{};HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&FullPlayerCatalogLifetimeInstall),&module)||
       !VirtualQuery(reinterpret_cast<void*>(pointer),&memory,sizeof(memory))||memory.Type!=MEM_IMAGE||
       memory.AllocationBase!=module||pointer<reinterpret_cast<uintptr_t>(memory.BaseAddress)||
       pointer+0xD0<pointer||pointer+0xD0>reinterpret_cast<uintptr_t>(memory.BaseAddress)+memory.RegionSize)return 0;
    return reinterpret_cast<uintptr_t>(module);
}
Ticket Begin(uintptr_t pool,Operation op,uintptr_t allocation=0){Proof lock;return ledger.Begin(pool,op,allocation);}
bool End(const Ticket& token,bool identity=true){Proof lock;return ledger.End(token,identity);}
void ScopeFail(const char* why){if(loadingCatalog){Proof lock;ledger.CatalogFail(loadingCatalog,why);}}

uintptr_t __fastcall PoolConstruct(void* self,void*){
    const auto token=Begin(reinterpret_cast<uintptr_t>(self),Operation::Construct);
    const auto result=originalPoolConstruct(self);
    End(token,result==reinterpret_cast<uintptr_t>(self)&&KnownPool(result));return result;
}
uintptr_t PoolAllocateObserved(void* self,uint32_t bytes,uint32_t alignment,uintptr_t caller){
    const auto pool=reinterpret_cast<uintptr_t>(self);const auto catalog=loadingCatalog;
    const bool sharedRoot=!catalog&&rootAllocation&&!rootAllocation->entered&&
        bytes==0xD0&&alignment==4&&caller==image+0x4A0594;
    // An unrelated allocation cannot invalidate a live catalog allocation.
    // Exact Free and every whole-pool mutation remain observed at entry.
    if(!catalog&&!sharedRoot)return originalAllocate(self,bytes,alignment);
    if(sharedRoot){rootAllocation->entered=true;rootAllocation->pool=pool;}
    Pool prior;bool exists=false;
    {Proof lock;if(const auto* p=ledger.FindPool(pool)){prior=*p;exists=true;}}
    const bool missing=!exists||prior.origin==PoolOrigin::None;
    const bool late=prior.origin==PoolOrigin::FreshAllocationReturn;
    // The only late origin is the initial default pool.4A0690 publishes the
    // allocator callback after its synchronous Initialize has returned. Other
    // registry rows are published during initialization and cannot prove this.
    const bool candidate=missing&&sharedRoot&&CharacterSpawnGeneration()==0;
    PoolExecution execution(pool,candidate||late);
    PoolWitness before,after;bool pin=false;
    if(execution.section)pin=ReadDefaultPool(pool,before)&&(!late||SamePoolWitness(prior.witness,before,false));
    Ticket token;
    {Proof lock;
        bool first=true;for(const auto& c:ledger.catalogs)if(c.pointer){first=false;break;}
        if(candidate&&pin&&first)token=ledger.BeginFreshAllocation(pool,before);
        else if(!missing&&(!late||pin))token=ledger.Begin(pool,Operation::Allocate);}
    const auto result=originalAllocate(self,bytes,alignment);
    const bool native=KnownPool(pool);
    const bool returned=!(candidate||late)||(pin&&ReadDefaultPool(pool,after)&&SamePoolWitness(before,after)&&
        (!result||ReturnedBlock(after,result,bytes,alignment)));
    {Proof lock;const bool completed=ledger.End(token,native&&returned);
      if(sharedRoot){rootAllocation->result=result;rootAllocation->reason=!result?"native_root_allocation_returned_null":
          !native?"native_root_pool_type_changed":!returned?"native_root_pool_or_block_readback_changed":
          !token.invocation?"native_root_pool_origin_or_phase_unproved":"native_root_allocation_lifetime_changed";}
      if(result&&(catalog||sharedRoot)){
        if(!native)ledger.CatalogFail(catalog,"catalog_unknown_native_pool_return");
        else if(completed&&(!candidate||ledger.CompleteFreshAllocation(token))&&ledger.ObserveAllocation(token,result,bytes,catalog)){
            if(sharedRoot){rootAllocation->observed=true;rootAllocation->reason=candidate?"fresh_default_pool_allocation_returned":"constructed_pool_allocation_returned";}}
        else if(catalog)ledger.CatalogFail(catalog,"allocation_without_complete_native_pool_receipt",result,pool,bytes);}}
    return result;
}
uintptr_t __fastcall PoolAllocate(void* self,void*,uint32_t bytes,uint32_t alignment){
    return PoolAllocateObserved(self,bytes,alignment,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
bool __fastcall PoolInitialize(void* self,void*,uintptr_t a0,uintptr_t a1,uintptr_t a2,uintptr_t a3,uintptr_t a4,uintptr_t a5,uintptr_t a6,
                              uintptr_t a7,uintptr_t a8,uintptr_t a9,uintptr_t a10,uintptr_t a11,uintptr_t a12,uintptr_t a13){
    //4AA740 mutates the range before its two reset calls. Pinning must already
    // be invalidated at its entry; watching only the nested resets is too late.
    const auto token=Begin(reinterpret_cast<uintptr_t>(self),Operation::Initialize);
    const bool result=originalInitialize(self,a0,a1,a2,a3,a4,a5,a6,a7,a8,a9,a10,a11,a12,a13);
    End(token,KnownPool(reinterpret_cast<uintptr_t>(self)));return result;
}
void __fastcall PoolFree(void* self,void*,uintptr_t allocation){
    // Thousands of times a second. Its own time shows in the frames line as "allocation ledger": every 16th call is timed for the sixteen.
    static uint32_t calls=0;const bool timed=frame_cost::Measured()&&!(++calls&15);
    int64_t t0=timed?frame_cost::Now():0;
    const auto token=Begin(reinterpret_cast<uintptr_t>(self),Operation::Free,allocation);
    if(timed)t0=frame_cost::Now()-t0;
    originalFree(self,allocation);
    const int64_t t1=timed?frame_cost::Now():0;
    End(token,KnownPool(reinterpret_cast<uintptr_t>(self)));
    if(timed)frame_cost::Clock().Shift(frame_cost::Part::Ledger,(t0+frame_cost::Now()-t1)*16);
}
void __fastcall PoolReset(void* self,void*,bool clear){
    const auto token=Begin(reinterpret_cast<uintptr_t>(self),Operation::Reset);
    originalReset(self,clear);End(token,KnownPool(reinterpret_cast<uintptr_t>(self)));
}
bool __fastcall PoolRelease(void* self,void*){
    const auto token=Begin(reinterpret_cast<uintptr_t>(self),Operation::Release);
    const bool result=originalRelease(self);
    End(token,result&&KnownPool(reinterpret_cast<uintptr_t>(self))&&Word(reinterpret_cast<uintptr_t>(self)+0x14)==0);return result;
}
uintptr_t AlignedAllocateObserved(uint32_t bytes,uint32_t alignment,uintptr_t caller){
    const auto catalog=loadingCatalog;
    // Shared world construction3DA920 is the sole proved caller allocating the
    // catalog header. Unrelated208-byte allocations are not catalog receipts.
    RootAllocationScope root;const auto previous=rootAllocation;
    if(!catalog&&bytes==0xD0&&alignment==4&&caller==image+0x3DA922)rootAllocation=&root;
    else rootAllocation=nullptr;
    const auto result=originalGenericAllocate(bytes,alignment);
    rootAllocation=previous;
    if(!catalog&&bytes==0xD0&&alignment==4&&caller==image+0x3DA922){Proof lock;
        if(!firstRootAllocation.attempted)firstRootAllocation={true,root.observed&&root.result==result,
            CharacterSpawnGeneration(),root.pool,result,root.result==result?root.reason:"native_generic_root_return_changed"};}
    if(catalog&&result){Proof lock;const auto* a=ledger.Find(result);
        if(!a||a->bytes!=bytes||a->catalog!=catalog||!ledger.Current(*a))
            ledger.CatalogFail(catalog,"catalog_allocation_callback_without_pool_return",result,a?a->pool:0,bytes);}
    return result;
}
uintptr_t __cdecl AlignedAllocate(uint32_t bytes,uint32_t alignment){
    return AlignedAllocateObserved(bytes,alignment,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
uintptr_t __fastcall CatalogConstruct(void* self,void*){
    const auto pointer=reinterpret_cast<uintptr_t>(self);
    {Proof lock;if(auto* old=ledger.FindCatalogPointer(pointer))ledger.CatalogFail(old->constructor,"catalog_reconstruction_began");}
    const auto result=originalCatalogConstruct(self);
    const auto storage=StaticRootModule(pointer);
    {Proof lock;if(result==pointer&&Word(pointer)==image+0xEF3EA4&&Word(pointer+0x48)==0){
        const auto token=ledger.CatalogConstructed(pointer,CharacterSpawnGeneration());
        if(!ledger.PinRoot(token)&&!ledger.PinRoot(token,storage))ledger.CatalogFail(token,"catalog_root_allocation_or_static_module_unproved");
        if(storage)adapterModule=storage;}
      else ledger.Fail("native_catalog_constructor_return_unproven");}
    return result;
}
void __fastcall CatalogLoad(void* self,void*){
    const auto pointer=reinterpret_cast<uintptr_t>(self);uint64_t token=0;
    {Proof lock;auto* c=ledger.FindCatalogPointer(pointer);
        if(c&&c->loaded&&Word(pointer+0x48)){} // Native's already-loaded no-op.
        else if(c&&Word(pointer)==image+0xEF3EA4&&!Word(pointer+0x48)&&loadDepth<4&&ledger.BeginLoad(c->constructor))token=c->constructor;
        else if(c)ledger.CatalogFail(c->constructor,"catalog_load_start_not_fully_observed");}
    const auto previous=loadingCatalog;loadingCatalog=token;++loadDepth;
    originalCatalogLoad(self);
    --loadDepth;loadingCatalog=previous;
    if(token){Proof lock;auto* c=ledger.FindCatalog(token);
        ledger.EndLoad(token,c&&c->generation==CharacterSpawnGeneration()&&Word(pointer)==image+0xEF3EA4&&Word(pointer+0x48)!=0);
        if(c&&c->loaded&&!c->failed){
            static std::array<bool,MaxAllocations> visited;visited.fill(false);     // under the proof lock; too big for the loader's stack
            const auto closure=DependencyWalker<decltype(&Copy)>(ledger,image,&Copy).Check(token,&visited);
            if(!closure.complete)ledger.CatalogFail(token,closure.reason,closure.failedAddress);
            else if(!ledger.SealClosure(token,visited))ledger.CatalogFail(token,"catalog_load_closure_changed_before_seal");
        }}
}
uintptr_t __cdecl SharedDefinition(const char* name){
    const auto catalog=loadingCatalog;const auto shared=catalog?Word(Word(image+0x12F0C88)+0x40):0;
    const auto result=originalDefinition(name);
    if(catalog&&result){Proof lock;auto* source=ledger.FindCatalogPointer(shared);const auto* a=ledger.Find(result);
        if(shared!=Word(Word(image+0x12F0C88)+0x40)||!source||!a||a->catalog!=source->constructor)
            ledger.CatalogFail(catalog,"borrowed_definition_shared_catalog_not_observed",result);
        else ledger.Borrowed(catalog,result);}
    return result;
}
bool Same(const FullPlayerCatalogLoadReservation& a,const FullPlayerCatalogLoadReservation& b){return
    a.retiredSerial==b.retiredSerial&&a.host==b.host&&a.hostNonce==b.hostNonce&&a.clientNonce==b.clientNonce&&
    a.loadSequence==b.loadSequence&&a.oldGeneration==b.oldGeneration&&a.nextGeneration==b.nextGeneration&&
    a.privateCatalog==b.privateCatalog&&a.sharedCatalog==b.sharedCatalog;}
bool SameContext(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){return
    a.base==b.base&&a.body==b.body&&a.id==b.id&&a.local==b.local&&a.localId==b.localId&&a.inventory==b.inventory&&a.generation==b.generation;}
ClosureResult CheckClosure(uint64_t token){return DependencyWalker<decltype(&Copy)>(ledger,image,&Copy).Check(token);}
bool EmptyPrivateStorage(uintptr_t pointer){
    if(ledger.failed||!pointer||ledger.FindCatalogPointer(pointer)||!adapterModule||StaticRootModule(pointer)!=adapterModule)return false;
    uint8_t bytes[0xD0]{};if(!Copy(pointer,bytes,sizeof(bytes)))return false;
    for(const auto byte:bytes)if(byte)return false;
    return true;
}
bool Retired(const FullPlayerRetirementSnapshot& retired,const FullPlayerCatalogLoadReservation& key){return
    key.retiredSerial&&retired.ready&&!retired.failed&&!retired.active&&retired.consumedSerial==key.retiredSerial&&
    retired.receipt.serial==key.retiredSerial&&retired.receipt.owner.generation==key.oldGeneration&&
    retired.receipt.bodyDestroyed&&retired.receipt.executorDestroyed&&retired.receipt.serviceDestroyed&&
    retired.receipt.inventoryReset&&retired.receipt.inputDestroyed;}
bool FreshWorld(uint32_t generation,LoadProof& out,FullPlayerCatalogWorldReadback* observation=nullptr){
    FullPlayerCatalogWorldReadback row;row.attempted=true;row.atMs=GetTickCount();
    row.generation=CharacterSpawnGeneration();row.expectedGeneration=generation;
    const auto finish=[&](const char* reason,bool complete=false){row.reason=reason;row.complete=complete;
        if(observation)*observation=row;return complete;};
    if(generation!=row.generation)return finish("fresh_world_generation_changed");
    out.world=Word(image+0x12F0C88);out.manager=Word(image+0x134EF40);out.pool=Word(image+0x134EF3C);
    if(!out.world||!out.manager||!out.pool||!Word(out.pool+4))return finish("fresh_world_native_roots_unavailable");
    const auto read=[](uintptr_t at,uint32_t* value){return Copy(at,value,4);};
    out.local=npc_position_native::NativePlayer(image,read);out.localId=Word(out.local+0x50);
    row.local=out.local;row.localId=out.localId;
    if(!out.local||!out.localId||Word(out.local)!=image+0xEF5D80)return finish("fresh_world_local_player_unavailable");
    out.localProfile=Word(out.local+0x64);out.localLink=Word(out.local+0x7C8);out.localExecutor=out.local+0x3570;
    out.localRecognition=Word(out.local+0x31C);out.localService=Word(out.local+0x3AD0);out.sharedInventory=Word(out.world+0x44);
    out.sharedInputRoot=Word(image+0x1359B44);
    row.profile=out.localProfile;
    // NativePlayer resolves the original local ownership list. Its actual
    // Character profile kind is0 (request+30 -> profile+4 in371DE0).
    // Require a successful read: unreadable memory must never impersonate0.
    if(!out.localProfile||!Copy(out.localProfile+4,&row.profileKind,4))return finish("fresh_world_local_profile_unreadable");
    if(row.profileKind!=0)return finish("fresh_world_local_profile_not_original_player");
    const bool pairRead=Copy(out.local+0x54,&out.localLeaf,4)&&Copy(out.local+0x58,&out.localParent,4);
    if(!pairRead)return finish("fresh_world_local_pair_unreadable");
    if(!(Word(out.local+0x33C)&65535))return finish("fresh_world_local_player_not_living");
    if(!out.localLink||!out.localExecutor||!out.localRecognition||!out.localService||!out.sharedInventory||!out.sharedInputRoot)
        return finish("fresh_world_local_dependencies_unavailable");
    //279540 binds the inline player container+34 to this body;282320 binds
    // its service+24 to the same body. Character+34D8 belongs to the separate
    // AI component and is not this original player's action-container identity.
    uint32_t executorOwner=0;
    if(!Copy(out.localExecutor+0x34,&executorOwner,4)||executorOwner!=out.local)
        return finish("fresh_world_local_executor_owner_changed");
    if(Word(out.localService)!=image+0xEB19F0||Word(out.localService+0x24)!=out.local)
        return finish("fresh_world_local_service_owner_changed");
    const auto input=out.sharedInputRoot+0x48;
    if(Word(out.localRecognition+0x44)!=input||Word(input)!=image+0xFE3B28||Word(input+0x1054)!=41)
        return finish("fresh_world_local_input_owner_changed");
    if(Word(out.sharedInventory+0x3BC0)!=out.local)
        return finish("fresh_world_local_inventory_owner_changed");
    return finish("fresh_world_original_player_verified",true);
}
bool SameWorld(const LoadProof& expected,uint32_t generation){LoadProof fresh;return FreshWorld(generation,fresh)&&
    fresh.world==expected.world&&fresh.manager==expected.manager&&fresh.pool==expected.pool&&
    fresh.local==expected.local&&fresh.localId==expected.localId&&fresh.localProfile==expected.localProfile&&
    fresh.localLink==expected.localLink&&fresh.localExecutor==expected.localExecutor&&fresh.localRecognition==expected.localRecognition&&
    fresh.localService==expected.localService&&fresh.sharedInventory==expected.sharedInventory&&fresh.sharedInputRoot==expected.sharedInputRoot&&
    fresh.localLeaf==expected.localLeaf&&fresh.localParent==expected.localParent;}
bool Bytes(uint32_t rva,const uint8_t* expected,size_t count){uint8_t actual[12]{};return count<=sizeof(actual)&&Copy(image+rva,actual,count)&&!std::memcmp(actual,expected,count);}
}
bool FullPlayerCatalogLifetimeInstall(uintptr_t base){
    if(attempted)return installed&&image==base;attempted=true;image=base;if(!image)return false;
    const uint8_t ctor[]={0x53,0x33,0xDB,0x56,0x8B,0xF1};
    const uint8_t alloc[]={0x55,0x8B,0xEC,0x51,0x53,0x56,0x8B,0xF1};
    const uint8_t init[]={0x55,0x8B,0xEC,0x81,0xEC,0x34,0x06,0,0};
    const uint8_t free[]={0x55,0x8B,0xEC,0x83,0xEC,0x0C,0x56,0x57};
    const uint8_t reset[]={0x55,0x8B,0xEC,0x51,0x56,0x57,0x8B,0xF9};
    const uint8_t release[]={0x55,0x8B,0xEC,0x51,0x53,0x56,0x57,0x8B,0xF1};
    const uint8_t load[]={0x83,0x79,0x48,0,0x75,0x0C,0x6A,0x01};
    const uint8_t lookup[]={0x8B,0x44,0x24,0x04,0x8D,0x54,0x24,0xC0};
    uint8_t aligned[]={0x55,0x8B,0xEC,0xA1,0,0,0,0};const auto root=uint32_t(image+0x134B888);std::memcpy(aligned+4,&root,4);
    uint8_t catalog[]={0x8B,0xC1,0xC7,0,0,0,0,0,0x33,0xC9};const auto vt=uint32_t(image+0xEF3EA4);std::memcpy(catalog+4,&vt,4);
    if(!Bytes(0x4AAEC0,ctor,sizeof(ctor))||!Bytes(0x4AA740,init,sizeof(init))||!Bytes(0x4AAD70,alloc,sizeof(alloc))||!Bytes(0x4AA5E0,free,sizeof(free))||
       !Bytes(0x4A9E70,reset,sizeof(reset))||!Bytes(0x4AACC0,release,sizeof(release))||!Bytes(0x4A0570,aligned,sizeof(aligned))||
       !Bytes(0x3B55F0,catalog,sizeof(catalog))||!Bytes(0x3C4E50,load,sizeof(load))||!Bytes(0x3AEE70,lookup,sizeof(lookup)))return false;
    const FunctionHook hooks[]={
        {reinterpret_cast<void*>(image+0x4AAEC0),reinterpret_cast<void*>(&PoolConstruct),reinterpret_cast<void**>(&originalPoolConstruct)},
        {reinterpret_cast<void*>(image+0x4AA740),reinterpret_cast<void*>(&PoolInitialize),reinterpret_cast<void**>(&originalInitialize)},
        {reinterpret_cast<void*>(image+0x4AAD70),reinterpret_cast<void*>(&PoolAllocate),reinterpret_cast<void**>(&originalAllocate)},
        {reinterpret_cast<void*>(image+0x4AA5E0),reinterpret_cast<void*>(&PoolFree),reinterpret_cast<void**>(&originalFree)},
        {reinterpret_cast<void*>(image+0x4A9E70),reinterpret_cast<void*>(&PoolReset),reinterpret_cast<void**>(&originalReset)},
        {reinterpret_cast<void*>(image+0x4AACC0),reinterpret_cast<void*>(&PoolRelease),reinterpret_cast<void**>(&originalRelease)},
        {reinterpret_cast<void*>(image+0x4A0570),reinterpret_cast<void*>(&AlignedAllocate),reinterpret_cast<void**>(&originalGenericAllocate)},
        {reinterpret_cast<void*>(image+0x3B55F0),reinterpret_cast<void*>(&CatalogConstruct),reinterpret_cast<void**>(&originalCatalogConstruct)},
        {reinterpret_cast<void*>(image+0x3C4E50),reinterpret_cast<void*>(&CatalogLoad),reinterpret_cast<void**>(&originalCatalogLoad)},
        {reinterpret_cast<void*>(image+0x3AEE70),reinterpret_cast<void*>(&SharedDefinition),reinterpret_cast<void**>(&originalDefinition)},
    };
    installed=HookFunctionBatch(hooks,sizeof(hooks)/sizeof(hooks[0]));
    return installed;
}
FullPlayerCatalogLifetimeSnapshot FullPlayerCatalogLifetimeRead(uintptr_t pointer){Proof lock;
    const auto& attemptedKey=lastAttempt.retiredSerial?lastAttempt:lastPreparation;
    if(!pointer)pointer=attemptedKey.privateCatalog;
    FullPlayerCatalogLifetimeSnapshot out;out.installed=installed;out.catalog=pointer;out.failed=ledger.failed;
    if(ledger.failed)out.reason=ledger.reason;
    auto* c=ledger.FindCatalogPointer(pointer);
    out.preparingRetiredSerial=attemptedKey.retiredSerial;out.preparingGeneration=attemptedKey.nextGeneration;out.preparationReason=preparationReason;
    out.reservationCreated=lastPreparation.retiredSerial&&Same(attemptedKey,lastPreparation);
    out.sharedCatalog=attemptedKey.sharedCatalog;
    if(auto* shared=ledger.FindCatalogPointer(out.sharedCatalog)){
        out.sharedObserved=true;out.sharedLoaded=shared->loaded;out.sharedFailed=shared->failed;
        out.sharedConstructor=shared->constructor;out.sharedReason=shared->reason;
        out.sharedRootCurrent=ledger.RootCurrent(shared->constructor,adapterModule);
        out.sharedTranscriptCurrent=ledger.TranscriptCurrent(shared->constructor);
        if(const auto* p=ledger.FindPool(shared->root.pool)){
            out.sharedRootPool=p->pointer;out.sharedRootPoolLifetime=p->constructor;out.sharedRootPoolConstructorReturn=p->constructed;
            out.sharedRootAllocationObserved=p->allocationObserved;out.sharedRootArena=p->witness.arena;out.sharedRootRouter=p->witness.router;
            out.sharedRootPoolOrigin=p->origin==PoolOrigin::FreshAllocationReturn?"fresh_default_pool_allocation_return":
                p->origin==PoolOrigin::Constructor?"native_constructor_return":"unproved";}}
    out.loadCommitted=out.reservationCreated&&loadProof.committed;out.catalogsReady=out.reservationCreated&&loadProof.ready;out.reconstructed=out.reservationCreated&&loadProof.reconstructed;
    out.constructionClaimed=out.reservationCreated&&loadProof.claimed;out.rebindConsumed=out.reservationCreated&&loadProof.consumed;
    out.privateUninitialized=out.reservationCreated&&loadProof.privateUninitialized;
    out.retirementAdopted=out.reservationCreated&&loadProof.retirementAdopted;
    out.initializedAfterLoad=out.reservationCreated&&loadProof.initializedAfterLoad;
    out.dependencyClosureComplete=lastClosure.complete;out.closureNodes=lastClosure.nodes;out.closureItems=lastClosure.items;
    out.closureStrings=lastClosure.strings;out.failedDependency=lastClosure.failedAddress;out.failedList=lastClosure.failedList;
    out.reuseAllowed=out.reservationCreated&&loadProof.ready&&!loadProof.claimed&&!loadProof.building;
    out.worldReadback=worldReadback;out.firstWorldRefusal=firstWorldRefusal;
    out.rootAllocationAttempted=firstRootAllocation.attempted;out.rootAllocationObserved=firstRootAllocation.observed;
    out.rootAllocationGeneration=firstRootAllocation.generation;out.rootAllocationPool=firstRootAllocation.pool;
    out.rootAllocationResult=firstRootAllocation.result;out.rootAllocationReason=firstRootAllocation.reason;
    if(c){out.observed=true;out.constructor=c->constructor;out.generation=c->generation;out.loaded=c->loaded;
        out.rootCurrent=ledger.RootCurrent(c->constructor,adapterModule);
        out.failedAllocation=c->failedAllocation;out.failedPool=c->failedPool;out.failedBytes=c->failedBytes;
        out.failed=c->failed||ledger.failed;out.transcriptCurrent=ledger.TranscriptCurrent(c->constructor);out.reason=c->failed?c->reason:ledger.failed?ledger.reason:c->reason;
        for(const auto& a:ledger.allocations)if(a.catalog==c->constructor&&a.retained)++out.retainedAllocations;
        for(unsigned n=0;n<ledger.borrowCount;++n)if(ledger.borrows[n].catalog==c->constructor)++out.borrowedDefinitions;}
    for(const auto& p:ledger.pools){out.resetInvocations+=p.resets;out.resetReturns+=p.returns;out.inflight+=p.inflight;
        out.constructorPools+=p.origin==PoolOrigin::Constructor&&p.constructed==p.constructor&&p.constructor;
        out.allocationObservedPools+=p.origin==PoolOrigin::FreshAllocationReturn&&p.allocationObserved;}
    return out;
}
bool FullPlayerCatalogLifetimePrepareLoad(const FullPlayerCatalogLoadReservation& key){
    // Observe the current receipt before taking proofLock. No old actor or
    // world pointer is dereferenced after crossing a generation boundary.
    Execution execution;if(!execution.section)return false;
    const auto retired=FullPlayerRetirementRead();FullPlayerNativeContext active;
    const bool borrowersRetired=FullPlayerDeathRetirementAllowsConstruction()&&FullPlayerEquipmentReuseReady()&&!FullPlayerCopyContext(active,false);
    const bool privateEmpty=FullPlayerEquipmentRetiredCatalogEmpty(key.retiredSerial,key.privateCatalog,key.sharedCatalog);
    Proof lock;
    if(!installed||!Retired(retired,key)||!borrowersRetired||
       !key.host||!key.hostNonce||!key.clientNonce||!key.loadSequence||key.oldGeneration!=CharacterSpawnGeneration()||
       key.oldGeneration>=UINT32_MAX-1||
       // +2: the client's own switch first, then the host's image in the same level ([net] level_together); the world between is nobody's.
       (key.nextGeneration!=key.oldGeneration+1&&key.nextGeneration!=key.oldGeneration+2)||!key.privateCatalog||!key.sharedCatalog||!retired.receipt.owner.inventory){
        preparationReason="cross_load_retirement_or_exact_load_key_invalid";return false;}
    if(lastPreparation.retiredSerial&&(!loadProof.consumed||key.retiredSerial==lastPreparation.retiredSerial)){
        if(!Same(lastPreparation,key)){preparationReason="cross_load_foreign_reservation";return false;}
        if(loadProof.committed){preparationReason="cross_load_reservation_already_spent";return false;}}
    if(!Same(lastAttempt,key))lastClosure={};lastAttempt=key;
    const auto* own=ledger.FindCatalogPointer(key.privateCatalog);const auto* shared=ledger.FindCatalogPointer(key.sharedCatalog);
    if(!shared){preparationReason="cross_load_shared_catalog_constructor_not_observed";return false;}
    if(privateEmpty){
        const auto module=StaticRootModule(key.privateCatalog);
        if(!module||(adapterModule&&adapterModule!=module)){preparationReason="cross_load_empty_catalog_static_storage_unproved";return false;}
        adapterModule=module;
        if(!EmptyPrivateStorage(key.privateCatalog)){preparationReason="cross_load_empty_catalog_not_uninitialized";return false;}
    }else if(!own){preparationReason="cross_load_private_catalog_constructor_not_observed";return false;}
    else if(!own->staticModule||!ledger.RootCurrent(own->constructor,adapterModule)){
        preparationReason="cross_load_private_catalog_root_receipt_missing";return false;}
    if(!shared->root.serial||Word(retired.receipt.world+0x40)!=key.sharedCatalog||!ledger.RootCurrent(shared->constructor,adapterModule)){
        preparationReason="cross_load_shared_catalog_root_receipt_missing";return false;}
    if(!privateEmpty&&!ledger.TranscriptCurrent(own->constructor)){preparationReason="cross_load_private_catalog_transcript_missing";return false;}
    if(!ledger.TranscriptCurrent(shared->constructor)){preparationReason="cross_load_shared_catalog_transcript_missing";return false;}
    if(!privateEmpty){lastClosure=CheckClosure(own->constructor);
        if(!lastClosure.complete){preparationReason=lastClosure.reason;return false;}}
    const auto sharedClosure=CheckClosure(shared->constructor);if(!sharedClosure.complete){lastClosure=sharedClosure;preparationReason=lastClosure.reason;return false;}
    if(privateEmpty)lastClosure=sharedClosure;
    loadProof={};loadProof.privateUninitialized=privateEmpty;loadProof.privateToken=own?own->constructor:0;loadProof.sharedToken=shared->constructor;
    loadProof.privateInventory=retired.receipt.owner.inventory;
    if(own)for(const auto& a:ledger.allocations)if(a.catalog==own->constructor&&a.retained)loadProof.privateAllocations.push_back(a);
    if(!privateEmpty&&loadProof.privateAllocations.empty()){preparationReason="cross_load_private_catalog_has_no_owned_receipts";return false;}
    lastPreparation=key;worldReadback={};firstWorldRefusal={};
    preparationReason="exact_next_load_reserved_complete_catalog_closure";return true;
}
void FullPlayerCatalogLifetimeCancelLoad(const FullPlayerCatalogLoadReservation& key){Proof lock;
    if(Same(lastPreparation,key)&&!loadProof.committed){lastPreparation={};loadProof={};preparationReason="cancelled_exact_preparation";}}
bool FullPlayerCatalogLifetimeCommitLoad(const FullPlayerCatalogLoadReservation& key){
    Execution execution;if(!execution.section)return false;const auto retired=FullPlayerRetirementRead();
    const bool borrowers=FullPlayerDeathRetirementAllowsConstruction()&&FullPlayerEquipmentReuseReady();
    const bool privateEmpty=FullPlayerEquipmentRetiredCatalogEmpty(key.retiredSerial,key.privateCatalog,key.sharedCatalog);
    Proof lock;
    if(!Same(lastPreparation,key)||loadProof.committed||loadProof.building||!Retired(retired,key)||!borrowers||
       CharacterSpawnGeneration()!=key.oldGeneration||
       !ledger.RootCurrent(loadProof.sharedToken,adapterModule))return false;
    if(loadProof.privateUninitialized){if(!privateEmpty||!EmptyPrivateStorage(key.privateCatalog))return false;
        lastClosure=CheckClosure(loadProof.sharedToken);
    }else{if(!ledger.RootCurrent(loadProof.privateToken,adapterModule))return false;lastClosure=CheckClosure(loadProof.privateToken);}
    if(!lastClosure.complete){preparationReason=lastClosure.reason;return false;}
    loadProof.committed=true;preparationReason="exact_native_load_one_use_committed";return true;
}
bool FullPlayerCatalogLifetimeKeepFirst(const FullPlayerCatalogLoadReservation& key){
    Proof lock;
    if(!Same(lastPreparation,key)||!loadProof.committed||loadProof.ready||loadProof.building||loadProof.rebuildPending||loadProof.claimed||loadProof.consumed||
       key.nextGeneration!=key.oldGeneration+2||CharacterSpawnGeneration()!=key.oldGeneration+1)return false;
    lastPreparation.nextGeneration=key.oldGeneration+1;lastAttempt=lastPreparation;worldReadback={};firstWorldRefusal={};
    preparationReason="the_first_of_two_reserved_loads_is_kept";return true;   // FinishLoad proves this world as any other
}
bool FullPlayerCatalogLifetimeFinishLoad(const FullPlayerCatalogLoadReservation& key){
    Execution execution;if(!execution.section)return false;LoadProof fresh;
    {Proof lock(false);if(!Same(lastPreparation,key)||!loadProof.committed||loadProof.building||loadProof.claimed||loadProof.consumed)return false;}
    FullPlayerCatalogWorldReadback observed;const bool current=FreshWorld(key.nextGeneration,fresh,&observed);
    {Proof lock;if(!Same(lastPreparation,key)||!loadProof.committed||loadProof.building||loadProof.claimed||loadProof.consumed)return false;
        worldReadback=observed;
        if(!current){if(!firstWorldRefusal.attempted)firstWorldRefusal=observed;preparationReason=observed.reason;return false;}}
    const auto currentShared=Word(fresh.world+0x40);bool rebuild=false;
    {Proof lock;if(!Same(lastPreparation,key)||!loadProof.committed||loadProof.building||loadProof.claimed||loadProof.consumed)return false;
        if(loadProof.ready){
            if(!SameWorld(loadProof,key.nextGeneration)||!ledger.RootCurrent(loadProof.privateToken,adapterModule)||
               !ledger.RootCurrent(loadProof.sharedToken,adapterModule))return false;
            lastClosure=CheckClosure(loadProof.privateToken);return lastClosure.complete;
        }
        auto* shared=ledger.FindCatalogPointer(currentShared);auto* own=ledger.FindCatalog(loadProof.privateToken);
        if(!shared||!shared->root.serial||!ledger.RootCurrent(shared->constructor,adapterModule)){
            preparationReason="new_world_catalog_root_receipt_unproved";return false;}
        lastClosure=CheckClosure(shared->constructor);if(!lastClosure.complete){preparationReason=lastClosure.reason;return false;}
        if(loadProof.privateUninitialized){
            if(!EmptyPrivateStorage(key.privateCatalog)){preparationReason="new_world_empty_catalog_storage_changed";return false;}
        }else if(!own||own->pointer!=key.privateCatalog||!own->staticModule||own->staticModule!=adapterModule){
            preparationReason="new_world_catalog_root_receipt_unproved";return false;}
        bool unchanged=!loadProof.privateUninitialized&&currentShared==key.sharedCatalog&&
            shared->constructor==loadProof.sharedToken&&ledger.TranscriptCurrent(own->constructor);
        if(unchanged){lastClosure=CheckClosure(own->constructor);unchanged=lastClosure.complete;}
        if(!unchanged){
            if(loadProof.nativeBuildAttempted){preparationReason="native_catalog_construction_already_attempted";return false;}
            if(!loadProof.privateUninitialized){
                if(loadProof.privateAllocations.empty()){preparationReason="private_catalog_retirement_set_missing";return false;}
                for(const auto& a:loadProof.privateAllocations)if(!ledger.ResetRetired(a)){
                    preparationReason="private_catalog_not_wholly_retired_by_completed_native_reset";return false;}}
            if(!rebuildingPhase){loadProof.rebuildPending=true;preparationReason="waiting_native_catalog_reconstruction_phase";return false;}
            // Only static header bytes survive. No old list/item is read or
            // destroyed after the completed native reset retired its storage.
            rebuild=true;loadProof.building=true;loadProof.nativeBuildAttempted=true;loadProof.rebuildPending=false;
        }
        loadProof.world=fresh.world;loadProof.manager=fresh.manager;loadProof.pool=fresh.pool;loadProof.local=fresh.local;loadProof.localId=fresh.localId;
        loadProof.localProfile=fresh.localProfile;loadProof.localLink=fresh.localLink;loadProof.localExecutor=fresh.localExecutor;
        loadProof.localRecognition=fresh.localRecognition;loadProof.localService=fresh.localService;
        loadProof.sharedInventory=fresh.sharedInventory;loadProof.sharedInputRoot=fresh.sharedInputRoot;
        loadProof.localLeaf=fresh.localLeaf;loadProof.localParent=fresh.localParent;
    }
    if(rebuild){const auto result=CatalogConstruct(reinterpret_cast<void*>(key.privateCatalog),nullptr);
        if(result==key.privateCatalog&&Word(result)==image+0xEF3EA4&&!Word(result+0x48))
            CatalogLoad(reinterpret_cast<void*>(key.privateCatalog),nullptr);}
    {Proof lock;loadProof.building=false;
        if(!Same(lastPreparation,key)||!SameWorld(loadProof,key.nextGeneration)||Word(fresh.world+0x40)!=currentShared)return false;
        auto* own=ledger.FindCatalogPointer(key.privateCatalog);auto* shared=ledger.FindCatalogPointer(currentShared);
        if(!own||!shared||!ledger.RootCurrent(own->constructor,adapterModule)||!ledger.RootCurrent(shared->constructor,adapterModule))return false;
        lastClosure=CheckClosure(own->constructor);if(!lastClosure.complete){preparationReason=lastClosure.reason;return false;}
        loadProof.privateToken=own->constructor;loadProof.sharedToken=shared->constructor;
        loadProof.reconstructed|=rebuild&&!loadProof.privateUninitialized;
        loadProof.initializedAfterLoad|=rebuild&&loadProof.privateUninitialized;
        loadProof.ready=true;preparationReason="fresh_world_complete_catalogs_ready_for_one_constructor";return true;}
}
void FullPlayerCatalogLifetimePhase(uintptr_t module,void* manager,unsigned mode){
    if(module!=image||!installed||mode==1||mode==2||rebuildingPhase)return;
    Execution execution;if(!execution.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    FullPlayerCatalogLoadReservation key;
    {Proof lock(false);if(!loadProof.committed||!loadProof.rebuildPending||loadProof.building||loadProof.ready||loadProof.claimed)return;key=lastPreparation;}
    rebuildingPhase=true;FullPlayerCatalogLifetimeFinishLoad(key);rebuildingPhase=false;
}
bool FullPlayerCatalogLifetimeClaimConstruction(uint64_t serial,uint32_t generation,uint32_t id,const uint32_t pair[2]){
    Execution execution;if(!execution.section||!pair||!id||!pair[0]||!pair[1])return false;Proof lock;
    if(lastPreparation.retiredSerial!=serial||lastPreparation.nextGeneration!=generation||!loadProof.ready||loadProof.claimed||loadProof.building||
       !SameWorld(loadProof,generation)||!ledger.RootCurrent(loadProof.privateToken,adapterModule)||!ledger.RootCurrent(loadProof.sharedToken,adapterModule))return false;
    lastClosure=CheckClosure(loadProof.privateToken);if(!lastClosure.complete){preparationReason=lastClosure.reason;return false;}
    loadProof.claimed=true;loadProof.id=id;loadProof.pair[0]=pair[0];loadProof.pair[1]=pair[1];preparationReason="exact_next_player_constructor_claimed";return true;
}
bool FullPlayerCatalogLifetimeConstructionReady(uint64_t serial,uint32_t generation){
    Execution execution;if(!execution.section)return false;Proof lock;
    if(lastPreparation.retiredSerial!=serial||lastPreparation.nextGeneration!=generation||!loadProof.ready||loadProof.claimed||loadProof.building||
       !SameWorld(loadProof,generation)||!ledger.RootCurrent(loadProof.privateToken,adapterModule)||!ledger.RootCurrent(loadProof.sharedToken,adapterModule))return false;
    lastClosure=CheckClosure(loadProof.privateToken);return lastClosure.complete;
}
namespace {
const char* rebindRefusal="";   // under the CATHODE section: the condition that refused the last take-over, "" when it was the callback's
bool RebindCatalog(uint64_t serial,const FullPlayerNativeContext& owner,FullPlayerCatalogRebindBookkeeping commit,bool retirementOnly){
    const auto refuse=[](const char* why){rebindRefusal=why;return false;};
    Execution execution;if(!execution.section||!commit||rebinding)return refuse("catalog_native_phase_unavailable");FullPlayerNativeContext actual;
    if(!FullPlayerCopyContext(actual,!retirementOnly)||actual.base!=owner.base||actual.body!=owner.body||actual.id!=owner.id||actual.local!=owner.local||
       actual.localId!=owner.localId||actual.generation!=owner.generation||actual.inventory!=owner.inventory)return refuse("catalog_copy_context_changed");
    Proof lock;
    if(serial!=lastPreparation.retiredSerial)return refuse("catalog_load_was_not_reserved_for_this_retirement");
    if(owner.generation!=lastPreparation.nextGeneration)return refuse("catalog_reserved_for_another_generation");
    if(!loadProof.claimed)return refuse("catalog_construction_not_claimed");
    if(loadProof.consumed)return refuse("catalog_already_taken_over");
    if(owner.inventory!=loadProof.privateInventory)return refuse("catalog_private_inventory_changed");
    if(owner.id!=loadProof.id||Word(owner.body+0x54)!=loadProof.pair[0]||Word(owner.body+0x58)!=loadProof.pair[1])return refuse("catalog_claimed_for_another_copy");
    if(owner.local!=loadProof.local||owner.localId!=loadProof.localId)return refuse("catalog_own_player_replaced");
    {LoadProof now;FullPlayerCatalogWorldReadback seen;if(!FreshWorld(owner.generation,now,&seen))return refuse(seen.reason);}
    if(!SameWorld(loadProof,owner.generation))return refuse("catalog_world_or_own_player_parts_changed");
    if(!ledger.RootCurrent(loadProof.privateToken,adapterModule))return refuse("catalog_private_root_not_current");
    if(!ledger.RootCurrent(loadProof.sharedToken,adapterModule))return refuse("catalog_shared_root_not_current");
    lastClosure=CheckClosure(loadProof.privateToken);if(!lastClosure.complete){preparationReason=lastClosure.reason;return refuse(lastClosure.reason);}
    const RebindScope scope{serial,lastPreparation.privateCatalog,owner,retirementOnly};rebinding=&scope;rebindRefusal="";
    const bool committed=commit(serial,lastPreparation.privateCatalog,owner);rebinding=nullptr;
    if(!committed)return false;
    loadProof.consumed=true;loadProof.retirementAdopted=retirementOnly;
    preparationReason=retirementOnly?"exact_failed_construction_retirement_adopted":"exact_next_generation_catalog_rebind_consumed";return true;
}
}
bool FullPlayerCatalogLifetimeRebind(uint64_t serial,const FullPlayerNativeContext& owner,FullPlayerCatalogRebindBookkeeping commit){
    return RebindCatalog(serial,owner,commit,false);
}
bool FullPlayerCatalogLifetimeAdoptRetirement(uint64_t serial,const FullPlayerNativeContext& owner,FullPlayerCatalogRebindBookkeeping commit){
    return RebindCatalog(serial,owner,commit,true);
}
const char* FullPlayerCatalogLifetimeRebindRefusal(){return rebindRefusal;}
bool FullPlayerCatalogLifetimeLeave(uint64_t serial,uint32_t generation){
    Proof lock;if(!serial||lastPreparation.retiredSerial!=serial||lastPreparation.nextGeneration!=generation||!loadProof.claimed||
       loadProof.consumed||loadProof.building)return false;
    loadProof.consumed=true;preparationReason="catalog_left_by_a_copy_without_equipment";return true;
}
bool FullPlayerCatalogLifetimeStartOver(){
    Execution execution;if(!execution.section||rebinding||rebuildingPhase||loadDepth)return false;
    Proof lock;if(loadProof.building)return false;
    lastPreparation={};lastAttempt={};loadProof={};lastClosure={};worldReadback={};firstWorldRefusal={};
    // The private catalogs, in static storage, are the abandoned copies'; the next copy constructs another one.
    for(auto& c:ledger.catalogs)if(c.pointer&&c.staticModule&&!c.loading)ledger.Abandon(c.constructor);
    preparationReason="started_over_as_a_process_without_a_copy";return true;
}
bool FullPlayerCatalogLifetimeReservedFor(uint32_t generation){Proof lock(false);
    return lastPreparation.retiredSerial&&loadProof.committed&&!loadProof.consumed&&int32_t(lastPreparation.nextGeneration-generation)>=0;}
bool FullPlayerCatalogLifetimeRebindScope(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& owner){
    return rebinding&&rebinding->serial==serial&&rebinding->catalog==catalog&&SameContext(rebinding->owner,owner);
}
bool FullPlayerCatalogLifetimeRetirementScope(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& owner){
    return FullPlayerCatalogLifetimeRebindScope(serial,catalog,owner)&&rebinding->retirement;
}
}
