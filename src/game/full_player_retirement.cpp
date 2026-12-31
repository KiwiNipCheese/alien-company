#include "game/full_player_retirement.h"
#include "game/npc_lifecycle_native.h"
#include "game/full_player_catalog_lifetime.h"
#include "game/character_spawn.h"
#include "game/player_hiding_native.h"
#include "game/player_hiding_kill_native.h"
#include "core/hooks.h"
#include "core/log.h"
#include "net/session_timeouts.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <atomic>
#include <initializer_list>

namespace aimp { namespace {
using NativeVoid=void(__thiscall*)(void*);
using InputDestroy=uintptr_t(__thiscall*)(void*,unsigned);
uintptr_t retirementBase=0;
bool retirementInstalled=false,retirementAttempted=false;
NativeVoid originalReleaseBody=nullptr,originalDestroyBody=nullptr;
NativeVoid originalDestroyExecutor=nullptr,originalDestroyService=nullptr;
NativeVoid nativeResetInventory=nullptr;
InputDestroy nativeDestroyInput=nullptr;
SRWLOCK retirementLock=SRWLOCK_INIT;
INIT_ONCE retirementExecutionOnce=INIT_ONCE_STATIC_INIT;
CRITICAL_SECTION retirementExecutionFence;
BOOL CALLBACK RetirementInitializeFence(PINIT_ONCE,void*,void**){InitializeCriticalSection(&retirementExecutionFence);return TRUE;}
FullPlayerRetirementSnapshot retirement;
uint64_t retirementSerial=0;
thread_local uint64_t destructorScope=0,executorScope=0;
thread_local unsigned retirementNativeDepth=0;
std::atomic<unsigned> retirementNativeActive{0};
bool retirementCommitActive=false; // Protected by the recursive execution fence.
bool RetirementCopy(uintptr_t at,void* out,size_t count){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),count);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t RetirementWord(uintptr_t at){uint32_t value=0;RetirementCopy(at,&value,4);return value;}
bool RetirementZero(uintptr_t at){uint32_t value=1;return RetirementCopy(at,&value,4)&&value==0;}
bool SameOwner(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){
    return a.base==b.base&&a.body==b.body&&a.local==b.local&&a.inventory==b.inventory&&
        a.generation==b.generation&&a.id==b.id&&a.localId==b.localId;
}
bool SameReceipt(const FullPlayerRetirementReceipt& a,const FullPlayerRetirementReceipt& b){
    return a.serial&&a.serial==b.serial&&SameOwner(a.owner,b.owner)&&a.world==b.world&&a.manager==b.manager&&a.pool==b.pool&&
        a.input==b.input&&a.recognition==b.recognition&&a.service==b.service&&a.profile==b.profile&&a.link==b.link&&
        a.leaf==b.leaf&&a.parent==b.parent&&a.localProfile==b.localProfile&&a.localLink==b.localLink&&
        a.localRecognition==b.localRecognition&&a.localService==b.localService&&a.sharedInventory==b.sharedInventory&&
        a.sharedInputRoot==b.sharedInputRoot&&a.localLeaf==b.localLeaf&&a.localParent==b.localParent;
}
// The original player and infrastructure remain live throughout retirement.
// Nothing below dereferences a retired body's pointer to prove a new lifetime.
bool RetirementWorld(const FullPlayerRetirementReceipt& r){
    return r.owner.base==retirementBase&&r.owner.generation==CharacterSpawnGeneration()&&
        RetirementWord(retirementBase+0x12F0C88)==r.world&&RetirementWord(retirementBase+0x134EF40)==r.manager&&
        RetirementWord(retirementBase+0x134EF3C)==r.pool&&r.world&&r.manager&&r.pool&&
        RetirementWord(r.owner.local)==retirementBase+0xEF5D80&&RetirementWord(r.owner.local+0x50)==r.owner.localId&&
        RetirementWord(r.owner.local+0x54)==r.localLeaf&&RetirementWord(r.owner.local+0x58)==r.localParent&&
        RetirementWord(r.owner.local+0x64)==r.localProfile&&RetirementWord(r.owner.local+0x7C8)==r.localLink&&
        RetirementWord(r.owner.local+0x31C)==r.localRecognition&&RetirementWord(r.owner.local+0x3AD0)==r.localService&&
        RetirementWord(r.world+0x44)==r.sharedInventory&&RetirementWord(r.sharedInventory+0x3BC0)==r.owner.local&&
        RetirementWord(retirementBase+0x1359B44)==r.sharedInputRoot&&RetirementWord(r.localRecognition+0x44)==r.sharedInputRoot+0x48;
}
bool RetirementBody(const FullPlayerRetirementReceipt& r,bool released){
    return RetirementWorld(r)&&RetirementWord(r.owner.body)==retirementBase+0xEF5D80&&
        RetirementWord(r.owner.body+0x50)==(released?0:r.owner.id)&&RetirementWord(r.owner.body+0x54)==r.leaf&&
        RetirementWord(r.owner.body+0x58)==r.parent&&RetirementWord(r.owner.body+0x64)==r.profile&&
        RetirementWord(r.owner.body+0x7C8)==r.link&&RetirementWord(r.owner.body+0x31C)==(released?0:r.recognition)&&
        RetirementWord(r.owner.body+0x3AD0)==r.service&&RetirementWord(r.service)==retirementBase+0xEB19F0&&
        RetirementWord(r.service+0x24)==r.owner.body;
}
uint32_t retirementToldAt=0;
std::atomic<bool> retirementTwinFail{false};   // twin-feature-fail:retirement: the next receipt fails after its body is gone
void RetirementFail(const char* reason){
    AIMP_WARN("full-player retirement failed: %s; what is left of that copy will be abandoned",reason);
    AcquireSRWLockExclusive(&retirementLock);retirement.failed=true;retirement.ready=false;retirement.reason=reason;
    ReleaseSRWLockExclusive(&retirementLock);
    AIMP_WARN("full-player retirement: %s (equipment: %s; held: %s)",reason,FullPlayerEquipmentRetirementRead().reason,FullPlayerHeldRetirementRead().reason);
}
FullPlayerRetirementSnapshot RetirementTake(){
    AcquireSRWLockShared(&retirementLock);const auto result=retirement;ReleaseSRWLockShared(&retirementLock);return result;
}
void RetirementFlag(uint64_t serial,unsigned which){
    AcquireSRWLockExclusive(&retirementLock);
    if(retirement.active&&!retirement.failed&&retirement.receipt.serial==serial){
        if(which==0)retirement.releaseReturned=true;
        if(which==1)retirement.receipt.serviceDestroyed=true;
        if(which==2)retirement.receipt.executorDestroyed=true;
        if(which==3)retirement.receipt.bodyDestroyed=true;
        if(which==4)retirement.receipt.inventoryReset=true;
        if(which==5)retirement.receipt.inputDestroyed=true;
    }
    ReleaseSRWLockExclusive(&retirementLock);
}
struct RetirementExecution {
    CRITICAL_SECTION* section=nullptr;uintptr_t manager=0;bool fenced=false;
    RetirementExecution(){if(!retirementBase||!(manager=RetirementWord(retirementBase+0x134EF40)))return;
        section=reinterpret_cast<CRITICAL_SECTION*>(retirementBase+0x134EF48);EnterCriticalSection(section);
        if(RetirementWord(retirementBase+0x134EF40)!=manager){LeaveCriticalSection(section);section=nullptr;return;}
        InitOnceExecuteOnce(&retirementExecutionOnce,&RetirementInitializeFence,nullptr,nullptr);
        EnterCriticalSection(&retirementExecutionFence);fenced=true;
    }
    ~RetirementExecution(){if(fenced)LeaveCriticalSection(&retirementExecutionFence);if(section)LeaveCriticalSection(section);}
};
struct NativeDepth {NativeDepth(){++retirementNativeDepth;++retirementNativeActive;}
    ~NativeDepth(){--retirementNativeActive;--retirementNativeDepth;}};
void __fastcall RetirementReleaseBody(void* self,void*){
    // Same lock order as mutating receipt APIs: CATHODE, recursive execution
    // fence, then short snapshot lock. No snapshot lock crosses an original.
    RetirementExecution execution;NativeDepth native;
    const auto s=RetirementTake();const bool ours=s.active&&s.receipt.owner.body==reinterpret_cast<uintptr_t>(self);
    const bool eligible=ours&&execution.section&&!s.failed&&!s.releaseReturned&&RetirementBody(s.receipt,false);
    if(ours&&!eligible)RetirementFail("native_release_identity_or_order_changed");
    const auto npcToken=NpcLifecycleNativeBodyBegin(reinterpret_cast<uintptr_t>(self),false,reinterpret_cast<uintptr_t>(_ReturnAddress()));
    originalReleaseBody(self); // Always preserve native release exactly once.
    NpcLifecycleNativeBodyReturned(npcToken,false);
    if(eligible){
        const auto& r=s.receipt;
        if(!RetirementWorld(r)||!RetirementZero(r.owner.body+0x50)||!RetirementZero(r.owner.body+0x31C)||
           !RetirementZero(r.owner.body+0x1100))RetirementFail("native_body_release_readback_failed");
        else RetirementFlag(r.serial,0);
    }
}
void __fastcall RetirementDestroyService(void* self,void*){
    RetirementExecution execution;NativeDepth native;
    const auto s=RetirementTake();const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool ours=s.active&&s.receipt.service==reinterpret_cast<uintptr_t>(self);
    const bool eligible=ours&&execution.section&&!s.failed&&executorScope==s.receipt.serial&&destructorScope==s.receipt.serial&&
        caller==retirementBase+0x280688&&RetirementWorld(s.receipt)&&
        RetirementWord(reinterpret_cast<uintptr_t>(self))==retirementBase+0xEB19F0&&
        RetirementWord(reinterpret_cast<uintptr_t>(self)+0x24)==s.receipt.owner.body;
    if(ours&&!eligible)RetirementFail("native_service_destructor_scope_changed");
    originalDestroyService(self);
    if(eligible){if(!RetirementWorld(s.receipt))RetirementFail("native_service_destructor_world_changed");
        else RetirementFlag(s.receipt.serial,1);}
}
void __fastcall RetirementDestroyExecutor(void* self,void*){
    RetirementExecution execution;NativeDepth native;
    const auto s=RetirementTake();const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool ours=s.active&&s.receipt.owner.body+0x3570==reinterpret_cast<uintptr_t>(self);
    const bool eligible=ours&&execution.section&&!s.failed&&destructorScope==s.receipt.serial&&caller==retirementBase+0x3CFC8E&&
        RetirementWorld(s.receipt)&&RetirementWord(s.receipt.owner.body+0x3AD0)==s.receipt.service;
    if(ours&&!eligible)RetirementFail("native_executor_destructor_scope_changed");
    const auto previous=executorScope;executorScope=eligible?s.receipt.serial:0;
    originalDestroyExecutor(self);executorScope=previous;
    if(eligible){const auto after=RetirementTake();
        if(!RetirementWorld(s.receipt)||!after.receipt.serviceDestroyed||!RetirementZero(s.receipt.owner.body+0x3AD0))
            RetirementFail("native_executor_borrower_readback_failed");
        else RetirementFlag(s.receipt.serial,2);}
}
void __fastcall RetirementDestroyBody(void* self,void*){
    RetirementExecution execution;NativeDepth native;
    const auto s=RetirementTake();const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const bool ours=s.active&&s.receipt.owner.body==reinterpret_cast<uintptr_t>(self);
    const bool eligible=ours&&execution.section&&!s.failed&&s.releaseReturned&&caller==retirementBase+0x3D2F98&&RetirementBody(s.receipt,true);
    if(ours&&!eligible)RetirementFail("native_body_destructor_scope_changed");
    const auto previous=destructorScope;destructorScope=eligible?s.receipt.serial:0;
    const auto npcToken=NpcLifecycleNativeBodyBegin(reinterpret_cast<uintptr_t>(self),true,caller);
    originalDestroyBody(self);destructorScope=previous;
    NpcLifecycleNativeBodyReturned(npcToken,true);
    // The scalar deleting wrapper may recycle the body immediately after this
    // return. Only frozen identity and nested original-return receipts survive.
    if(eligible){const auto after=RetirementTake();
        if(!RetirementWorld(s.receipt)||!after.receipt.executorDestroyed||!after.receipt.serviceDestroyed)
            RetirementFail("native_body_destructor_borrowers_missing");
        else RetirementFlag(s.receipt.serial,3);}
}
bool RetirementSignature(uintptr_t rva,const uint8_t* bytes,size_t size){uint8_t actual[16]{};
    return size<=sizeof(actual)&&RetirementCopy(retirementBase+rva,actual,size)&&!std::memcmp(actual,bytes,size);}
bool RetirementSehSignature(uintptr_t rva,uintptr_t handler){
    uint8_t bytes[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};
    const uint32_t address=uint32_t(retirementBase+handler);std::memcpy(bytes+3,&address,4);
    return RetirementSignature(rva,bytes,sizeof(bytes));
}
bool InputEmpty(uintptr_t input){
    if(RetirementWord(input)!=retirementBase+0xFE3B0C||!RetirementZero(input+0x1038)||!RetirementZero(input+0x1050))return false;
    for(unsigned i=0;i<41;++i)if(!RetirementZero(input+i*0x40+0x38))return false;
    for(unsigned i=0;i<16;++i)if(!RetirementZero(input+0xA78+i*0x44))return false;
    return true;
}
bool InventoryEmpty(uintptr_t inventory){
    for(auto offset:{0x3BC0u,0x3BC8u,0x3BCCu,0x3BECu,0x3BF0u})if(!RetirementZero(inventory+offset))return false;
    for(unsigned i=0;i<8;++i)if(!RetirementZero(inventory+0xB9C+i*4))return false;
    for(unsigned i=0;i<34;++i)if(!RetirementZero(inventory+0x68+i*20))return false;
    return true;
}
} // namespace
bool FullPlayerRetirementInstall(uintptr_t module){
    if(retirementAttempted)return retirementInstalled&&retirementBase==module;
    retirementAttempted=true;retirementBase=module;
    const uint8_t release[]={0x51,0x53,0x55,0x56,0x57,0x8B,0xF9};
    uint8_t input[]={0x56,0x8B,0xF1,0xC7,0x06,0,0,0,0,0xE8,0x62,0xFB,0xFF,0xFF};
    uint8_t reset[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0,0,0,0};
    const uint32_t inputVt=uint32_t(module+0xFE3B28),resetSeh=uint32_t(module+0xD2EB10);
    std::memcpy(input+5,&inputVt,4);std::memcpy(reset+9,&resetSeh,4);
    if(!module||!RetirementSignature(0x3BFC90,release,sizeof(release))||!RetirementSehSignature(0x3CFAA0,0xD2FB76)||
       !RetirementSehSignature(0x279440,0xD26C18)||!RetirementSehSignature(0x27F610,0xD26E14)||
       !RetirementSignature(0x597B80,input,sizeof(input))||!RetirementSignature(0x3B3220,reset,sizeof(reset))||
       RetirementWord(module+0xEB19F0)!=module+0x280680||RetirementWord(module+0xFE3B28)!=module+0x597B80)return false;
    nativeResetInventory=reinterpret_cast<NativeVoid>(module+0x3B3220);nativeDestroyInput=reinterpret_cast<InputDestroy>(module+0x597B80);
    retirementInstalled=HookFunction(reinterpret_cast<void*>(module+0x3BFC90),reinterpret_cast<void*>(&RetirementReleaseBody),reinterpret_cast<void**>(&originalReleaseBody))&&
        HookFunction(reinterpret_cast<void*>(module+0x3CFAA0),reinterpret_cast<void*>(&RetirementDestroyBody),reinterpret_cast<void**>(&originalDestroyBody))&&
        HookFunction(reinterpret_cast<void*>(module+0x279440),reinterpret_cast<void*>(&RetirementDestroyExecutor),reinterpret_cast<void**>(&originalDestroyExecutor))&&
        HookFunction(reinterpret_cast<void*>(module+0x27F610),reinterpret_cast<void*>(&RetirementDestroyService),reinterpret_cast<void**>(&originalDestroyService));
    AcquireSRWLockExclusive(&retirementLock);retirement.installed=retirementInstalled;ReleaseSRWLockExclusive(&retirementLock);
    return retirementInstalled;
}
namespace {
// Nothing is destroyed yet while Begin refuses, and most of what it refuses for passes: for a while the first refusal latched
// "failed" for the whole process, or the body was destroyed without a receipt, and no partner could join any more. Now
// the copy stays where it is, the same question is asked again, and only BeginPatienceMs without an answer is final.
constexpr uint32_t BeginPatienceMs=8000,BeginWithoutEquipmentMs=2000,BeginAgainMs=250;
struct BeginRefusals {uint32_t id=0,since=0,asked=0;const char* why="";bool waits=false;} beginRefusals;   // one thread: the copy's poll
bool BeginRefused(uint32_t id,const char* why){auto& b=beginRefusals;const auto now=GetTickCount();
    if(!b.since||b.id!=id){b={};b.id=id;b.since=now?now:1;}
    if(std::strcmp(b.why,why)){b.why=why;AIMP_INFO("full-player retirement: copy id %u cannot be retired yet: %s",id,why);}
    b.asked=now;b.waits=uint32_t(now-b.since)<BeginPatienceMs;
    if(!b.waits)RetirementFail(why);
    return false;
}
}
bool FullPlayerRetirementBeginWaits(){return beginRefusals.waits;}
const char* FullPlayerRetirementBeginRefusal(){return beginRefusals.why;}
bool FullPlayerRetirementBegin(const FullPlayerNativeContext& owner,uintptr_t input,uintptr_t recognition,uintptr_t service){
    auto& asked=beginRefusals;if(!retirementInstalled||retirementNativeDepth){asked.waits=false;return false;}
    if(asked.waits&&asked.id==owner.id&&uint32_t(GetTickCount()-asked.asked)<BeginAgainMs)return false;
    asked.waits=false;RetirementExecution execution;
    if(!execution.section||retirementNativeActive.load())return RetirementTake().failed?false:BeginRefused(owner.id,"native_retirement_phase_busy");
    auto old=RetirementTake();if(old.active)return !old.failed&&SameOwner(old.receipt.owner,owner)&&old.receipt.input==input&&
        old.receipt.recognition==recognition&&old.receipt.service==service;
    if(old.failed||retirementSerial==UINT64_MAX||!owner.body||!owner.local||owner.body==owner.local||!owner.inventory||!input||!recognition||!service)return false;
    FullPlayerRetirementReceipt r;r.owner=owner;r.input=input;r.recognition=recognition;r.service=service;
    r.world=RetirementWord(retirementBase+0x12F0C88);r.manager=execution.manager;r.pool=RetirementWord(retirementBase+0x134EF3C);
    r.profile=RetirementWord(owner.body+0x64);r.link=RetirementWord(owner.body+0x7C8);
    r.leaf=RetirementWord(owner.body+0x54);r.parent=RetirementWord(owner.body+0x58);r.serial=++retirementSerial;
    r.localProfile=RetirementWord(owner.local+0x64);r.localLink=RetirementWord(owner.local+0x7C8);
    r.localLeaf=RetirementWord(owner.local+0x54);r.localParent=RetirementWord(owner.local+0x58);
    r.localRecognition=RetirementWord(owner.local+0x31C);r.localService=RetirementWord(owner.local+0x3AD0);
    r.sharedInventory=RetirementWord(r.world+0x44);r.sharedInputRoot=RetirementWord(retirementBase+0x1359B44);
    if(!r.profile||!r.link||!r.leaf||!r.parent||!RetirementBody(r,false)||RetirementWord(recognition+0x3C)!=owner.inventory||
       RetirementWord(recognition+0x44)!=input||RetirementWord(owner.inventory+0x3BC0)!=owner.body)return BeginRefused(owner.id,"native_copy_identity_changed");
    // RetireReady proves command/volume quiescence, not destruction of the
    // private graph's retained child Box/branch allocations. Do not recycle a
    // native body lifetime until that separate allocation proof is available.
    // A dead copy's graphs may be shut down and wait only for this destroy (AwaitsCopyRelease).
    if((PlayerHidingNativeRead().graphRetained&&!PlayerHidingNativeAwaitsCopyRelease())||
       (PlayerHidingKillNativeRead().graphRetained&&!PlayerHidingKillNativeAwaitsCopyRelease())){
        return BeginRefused(owner.id,"hiding_child_allocation_retirement_unproven");}
    const bool waited=asked.since&&asked.id==owner.id&&uint32_t(GetTickCount()-asked.since)>=BeginWithoutEquipmentMs;
    if(!FullPlayerEquipmentPrepareRetirementReceipt(r,waited))return BeginRefused(owner.id,"equipment_retirement_preparation_refused");
    beginRefusals={};
    AcquireSRWLockExclusive(&retirementLock);const auto consumed=retirement.consumedSerial;retirement={};
    retirement.receipt=r;retirement.active=true;retirement.installed=true;retirement.beganMs=GetTickCount();
    retirement.consumedSerial=consumed;retirement.reason="waiting_native_body_destructor";ReleaseSRWLockExclusive(&retirementLock);return true;
}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return RetirementTake();}
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt& r){
    const auto s=RetirementTake();return s.active&&!s.failed&&SameReceipt(s.receipt,r)&&RetirementWorld(r)&&
        s.receipt.bodyDestroyed&&s.receipt.executorDestroyed&&s.receipt.serviceDestroyed&&s.receipt.inventoryReset&&s.receipt.inputDestroyed&&
        r.bodyDestroyed&&r.executorDestroyed&&r.serviceDestroyed&&r.inventoryReset&&r.inputDestroyed;
}
void FullPlayerRetirementPhase(uintptr_t module,void* manager,unsigned mode){
    if(!retirementInstalled||module!=retirementBase||mode==1||mode==2||retirementNativeDepth)return;
    RetirementExecution execution;if(retirementNativeActive.load())return;
    auto s=RetirementTake();if(!s.active||s.failed||s.ready)return;
    if(!execution.section||execution.manager!=reinterpret_cast<uintptr_t>(manager)||!RetirementWorld(s.receipt)){
        RetirementFail("retirement_world_replaced_restart_required");return;}
    // Only time passing is no failure (for a while it was, after kNativeApplicationMs): a native graph may keep a reference for
    // as long as its own timer runs, and a failed receipt would keep every partner out of this process.
    if(uint32_t(GetTickCount()-s.beganMs)>session_timeouts::kNativeApplicationMs&&uint32_t(GetTickCount()-retirementToldAt)>10000){retirementToldAt=GetTickCount();
        AIMP_WARN("full-player retirement: still waits after %u s: body %d service %d executor %d inventory %d input %d; equipment: %s",(GetTickCount()-s.beganMs)/1000,
            s.receipt.bodyDestroyed,s.receipt.serviceDestroyed,s.receipt.executorDestroyed,s.receipt.inventoryReset,s.receipt.inputDestroyed,FullPlayerEquipmentRetirementRead().reason);}
    if(!s.receipt.bodyDestroyed||!s.receipt.executorDestroyed||!s.receipt.serviceDestroyed)return;
    if(retirementTwinFail.load()&&retirementTwinFail.exchange(false)){RetirementFail("twin_injected_failure");return;}
    for(unsigned i=0;i<18;++i){uint32_t body=0;
        if(!RetirementCopy(module+0x1307A48+i*0xB0,&body,4)){RetirementFail("native_registry_readback_unavailable");return;}
        if(body==s.receipt.owner.body){RetirementFail("destroyed_body_still_registered");return;}}
    if(!s.receipt.inventoryReset){
        {NativeDepth native;nativeResetInventory(reinterpret_cast<void*>(s.receipt.owner.inventory));}
        if(!RetirementWorld(s.receipt)||!InventoryEmpty(s.receipt.owner.inventory)){RetirementFail("native_private_inventory_reset_readback_failed");return;}
        RetirementFlag(s.receipt.serial,4);
    }
    if(!s.receipt.inputDestroyed){
        uintptr_t result=0;{NativeDepth native;result=nativeDestroyInput(reinterpret_cast<void*>(s.receipt.input),0);}
        if(result!=s.receipt.input||!RetirementWorld(s.receipt)||!InputEmpty(s.receipt.input)){RetirementFail("native_private_input_destructor_readback_failed");return;}
        RetirementFlag(s.receipt.serial,5);
    }
    s=RetirementTake();const auto result=FullPlayerEquipmentFinalizeRetirement(s.receipt);
    if(result==FullPlayerRetirementResult::Refused){RetirementFail("native_private_equipment_retirement_refused");return;}
    if(result==FullPlayerRetirementResult::Ready&&FullPlayerEquipmentReuseReady()&&FullPlayerRetirementProofCurrent(s.receipt)){
        AcquireSRWLockExclusive(&retirementLock);retirement.ready=true;retirement.completedMs=GetTickCount();
        retirement.reason="native_contexts_retired_reusable";ReleaseSRWLockExclusive(&retirementLock);
    }
}
bool FullPlayerRetirementConsume(uint64_t serial,FullPlayerRetirementBookkeeping bookkeeping){
    RetirementExecution execution;if(!execution.section||retirementNativeDepth||retirementNativeActive.load()||
        retirementCommitActive||!bookkeeping)return false;
    const auto s=RetirementTake();if(!s.ready||!s.active||s.failed||s.receipt.serial!=serial||
        !FullPlayerEquipmentReuseReady()||!FullPlayerRetirementProofCurrent(s.receipt))return false;
    // All native originals and lifecycle mutators share this exclusion. The
    // callback only changes copy bookkeeping under frameLock; constructor
    // admission must acquire this same execution fence and cannot observe an
    // unpublished consume between used=false and consumedSerial below.
    retirementCommitActive=true;const bool committed=bookkeeping(s.receipt);retirementCommitActive=false;
    if(!committed)return false;
    AcquireSRWLockExclusive(&retirementLock);retirement.active=false;retirement.consumedSerial=serial;
    retirement.reason="native_contexts_retirement_consumed";ReleaseSRWLockExclusive(&retirementLock);return true;
}
bool FullPlayerRetirementStartOver(){
    RetirementExecution execution;if(!execution.section||retirementNativeDepth||retirementNativeActive.load()||retirementCommitActive)return false;
    beginRefusals={};
    // retirementSerial goes on: a receipt of the abandoned copy can never look like a new one's.
    AcquireSRWLockExclusive(&retirementLock);const bool hooks=retirement.installed;retirement={};retirement.installed=hooks;
    retirement.reason="started_over";ReleaseSRWLockExclusive(&retirementLock);return true;
}
void FullPlayerRetirementTwinFail(){retirementTwinFail=true;}
bool FullPlayerRetirementAdoptPlayer(uintptr_t local){
    RetirementExecution execution;if(!execution.section||!retirementInstalled||retirementNativeDepth||retirementNativeActive.load()||!local)return false;
    const auto s=RetirementTake();if(!s.receipt.serial||s.receipt.owner.generation!=CharacterSpawnGeneration())return true;
    if(s.active||s.failed||!s.ready||s.consumedSerial!=s.receipt.serial)return false;
    auto r=s.receipt;r.owner.local=local;r.owner.localId=RetirementWord(local+0x50);
    r.localProfile=RetirementWord(local+0x64);r.localLink=RetirementWord(local+0x7C8);r.localLeaf=RetirementWord(local+0x54);r.localParent=RetirementWord(local+0x58);
    r.localRecognition=RetirementWord(local+0x31C);r.localService=RetirementWord(local+0x3AD0);
    if(!r.owner.localId||!r.localProfile||!r.localLink||!r.localRecognition||!r.localService||!RetirementWorld(r)||
       !FullPlayerEquipmentAdoptPlayer(r.serial,r.owner.local,r.owner.localId))return false;
    AcquireSRWLockExclusive(&retirementLock);retirement.receipt=r;ReleaseSRWLockExclusive(&retirementLock);return true;
}
bool FullPlayerRetirementAllowsConstruction(uint32_t generation){
    RetirementExecution execution;if(!execution.section||!retirementInstalled||retirementNativeDepth||retirementNativeActive.load()||
        generation!=CharacterSpawnGeneration())return false;
    const auto s=RetirementTake();if(s.active||s.failed)return false;
    if(!s.consumedSerial)return true;
    if(generation!=s.receipt.owner.generation)return s.ready&&s.consumedSerial==s.receipt.serial&&
        FullPlayerCatalogLifetimeConstructionReady(s.consumedSerial,generation);
    return s.ready&&s.consumedSerial==s.receipt.serial&&generation==s.receipt.owner.generation&&
        RetirementWorld(s.receipt)&&FullPlayerEquipmentReuseReady();
}
}
