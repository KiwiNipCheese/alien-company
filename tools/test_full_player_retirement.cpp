// Includes the proposed production receipt implementation. Native originals
// below are boundary doubles: these cases prove ordering/admission, not game
// destructor behavior, hook installation, or native allocation retirement.
#include <windows.h>
#include <intrin.h>
DWORD RetirementTestNow();
void* RetirementTestReturn();
#define GetTickCount RetirementTestNow
#define _ReturnAddress RetirementTestReturn
#include "../src/game/full_player_retirement.cpp"
#undef _ReturnAddress
#undef GetTickCount
#include "npc_lifecycle_test_stubs.h"
#include <cassert>
#include <cstdio>
#include <utility>
#include "../src/game/full_player_remote_policy.h"

namespace fixture {
uintptr_t image=0,caller=0;
uint32_t now=1000,generation=7;
unsigned releases=0,bodies=0,executors=0,services=0,resets=0,inputs=0,prepares=0,finalizes=0,hooks=0;
bool prepareWithout=false,withoutAsked=false;bool prepare=true,reuse=true,hidingGraph=false,killGraph=false,skipService=false,badRelease=false,badInput=false,badInventory=false;
bool changeWorld=false,entryReentry=false,poisonBody=true;
HANDLE nativeReleaseVisited=nullptr,fenceEntered=nullptr,fenceRelease=nullptr,wrapperEntered=nullptr;
HANDLE nativeReleaseContinue=nullptr,beginEntered=nullptr;
bool concurrentBegin=false;bool catalogConstruction=false;uint64_t catalogSerial=0;uint32_t catalogGeneration=0;
unsigned bookkeepingCalls=0;
uintptr_t adopted=0;uint32_t adoptedId=0;uint64_t adoptedSerial=0;bool adopt=true;
unsigned char nextLocal[0x4400]{},nextRecognition[0x50]{},nextService[0x400]{};
bool bookkeepingAccept=true,bookkeepingUsesPolicy=false;
aimp::full_player_remote::Inbox bookkeepingPolicy;
SRWLOCK bookkeepingFrameLock=SRWLOCK_INIT;
aimp::FullPlayerRetirementResult finalResult=aimp::FullPlayerRetirementResult::Ready;
unsigned char body[0x4400]{},local[0x4400]{},inventory[0x3D24]{},sharedInventory[0x3D24]{};
unsigned char input[0x2950]{},recognition[0x50]{},localRecognition[0x50]{},service[0x400]{},localService[0x400]{};
unsigned char world[0x80]{},manager[0xC0]{},pool[0x40]{},sharedInput[0x3000]{},profile[0x40]{},localProfile[0x40]{};
aimp::FullPlayerNativeContext owner;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,unsigned offset,uint32_t value){std::memcpy(reinterpret_cast<void*>(at+offset),&value,4);}
void BodyIdentity(uint32_t id){
    std::memset(body,0,sizeof(body));std::memset(recognition,0,sizeof(recognition));std::memset(service,0,sizeof(service));
    owner={image,P(body),P(local),P(inventory),generation,id,11};
    W(P(body),0,uint32_t(image+0xEF5D80));W(P(body),0x50,id);W(P(body),0x54,0x1234);W(P(body),0x58,0x5678);
    W(P(body),0x64,uint32_t(P(profile)));W(P(body),0x7C8,0x888);W(P(body),0x31C,uint32_t(P(recognition)));
    W(P(body),0x3AD0,uint32_t(P(service)));W(P(service),0,uint32_t(image+0xEB19F0));W(P(service),0x24,uint32_t(P(body)));
    W(P(recognition),0x3C,uint32_t(P(inventory)));W(P(recognition),0x44,uint32_t(P(input)));
    W(P(inventory),0x3BC0,uint32_t(P(body)));W(image+0x1307A48,0,uint32_t(P(body)));
}
void __fastcall ReleaseBody(void* self,void*){
    if(nativeReleaseVisited)SetEvent(nativeReleaseVisited);
    if(nativeReleaseContinue)assert(WaitForSingleObject(nativeReleaseContinue,3000)==WAIT_OBJECT_0);
    assert(P(self)==owner.body);++releases;
    W(owner.body,0x50,0);W(owner.body,0x31C,badRelease?1:0);W(owner.body,0x1100,0);W(image+0x1307A48,0,0);
}
void __fastcall DestroyService(void* self,void*){
    assert(P(self)==P(service));++services;
    if(changeWorld)W(image+0x12F0C88,0,1);
}
void __fastcall DestroyExecutor(void* self,void*){
    assert(P(self)==owner.body+0x3570);++executors;
    const auto previous=caller;caller=image+0x280688;
    if(!skipService)aimp::RetirementDestroyService(service,nullptr);
    caller=previous;W(owner.body,0x3AD0,0);
}
void __fastcall DestroyBody(void* self,void*){
    assert(P(self)==owner.body);++bodies;const auto previous=caller;caller=image+0x3CFC8E;
    aimp::RetirementDestroyExecutor(reinterpret_cast<void*>(owner.body+0x3570),nullptr);caller=previous;
    if(poisonBody)std::memset(body,0xA5,sizeof(body)); // No later receipt may resolve this old body.
}
void __fastcall ResetInventory(void* self,void*){
    assert(P(self)==owner.inventory);++resets;
    entryReentry=aimp::FullPlayerRetirementBegin(owner,P(input),P(recognition),P(service));
    std::memset(inventory,0,sizeof(inventory));if(badInventory)W(P(inventory),0xB9C,1);
}
uintptr_t __fastcall DestroyInput(void* self,void*,unsigned flags){
    assert(P(self)==P(input)&&flags==0);++inputs;std::memset(input,0,sizeof(input));
    W(P(input),0,uint32_t(image+0xFE3B0C));if(badInput)W(P(input),0x1050,1);return P(input);
}
void Setup(){using namespace aimp;
    if(!image){image=P(VirtualAlloc(nullptr,0x1360000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(image);
        InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48));}
    now=1000;generation=7;caller=0;releases=bodies=executors=services=resets=inputs=prepares=finalizes=hooks=0;
    prepare=reuse=poisonBody=true;hidingGraph=killGraph=skipService=badRelease=badInput=badInventory=changeWorld=entryReentry=false;
    finalResult=FullPlayerRetirementResult::Ready;
    std::memset(local,0,sizeof(local));std::memset(inventory,0,sizeof(inventory));std::memset(sharedInventory,0,sizeof(sharedInventory));
    std::memset(input,0,sizeof(input));std::memset(localRecognition,0,sizeof(localRecognition));
    W(image+0x12F0C88,0,uint32_t(P(world)));W(image+0x134EF40,0,uint32_t(P(manager)));
    W(image+0x134EF3C,0,uint32_t(P(pool)));W(image+0x1359B44,0,uint32_t(P(sharedInput)));
    W(P(world),0x44,uint32_t(P(sharedInventory)));W(P(sharedInventory),0x3BC0,uint32_t(P(local)));
    W(P(local),0,uint32_t(image+0xEF5D80));W(P(local),0x50,11);W(P(local),0x54,0xA);W(P(local),0x58,0xB);
    W(P(local),0x64,uint32_t(P(localProfile)));W(P(local),0x7C8,0x999);W(P(local),0x31C,uint32_t(P(localRecognition)));
    W(P(local),0x3AD0,uint32_t(P(localService)));W(P(localRecognition),0x44,uint32_t(P(sharedInput)+0x48));
    for(unsigned i=0;i<18;++i)W(image+0x1307A48+i*0xB0,0,0);
    retirementBase=image;retirementInstalled=retirementAttempted=true;retirement={};retirement.installed=true;
    retirementSerial=0;destructorScope=executorScope=0;retirementNativeDepth=0;retirementNativeActive=0;retirementCommitActive=false;
    beginRefusals={};prepareWithout=withoutAsked=false;catalogConstruction=false;catalogSerial=0;catalogGeneration=0;bookkeepingCalls=0;bookkeepingAccept=true;bookkeepingUsesPolicy=false;bookkeepingPolicy={};
    originalReleaseBody=reinterpret_cast<NativeVoid>(&ReleaseBody);originalDestroyBody=reinterpret_cast<NativeVoid>(&DestroyBody);
    originalDestroyExecutor=reinterpret_cast<NativeVoid>(&DestroyExecutor);originalDestroyService=reinterpret_cast<NativeVoid>(&DestroyService);
    nativeResetInventory=reinterpret_cast<NativeVoid>(&ResetInventory);nativeDestroyInput=reinterpret_cast<InputDestroy>(&DestroyInput);
    BodyIdentity(19);
}
bool Begin(){return aimp::FullPlayerRetirementBegin(owner,P(input),P(recognition),P(service));}
void NativeDestroy(bool wrongCaller=false){aimp::RetirementReleaseBody(body,nullptr);caller=image+(wrongCaller?0x3D2F99:0x3D2F98);
    aimp::RetirementDestroyBody(body,nullptr);caller=0;}
void Phase(){aimp::FullPlayerRetirementPhase(image,manager,0);}
void Complete(){assert(Begin());NativeDestroy();Phase();assert(aimp::FullPlayerRetirementRead().ready);}
bool CommitBookkeeping(const aimp::FullPlayerRetirementReceipt& receipt) noexcept {
    ++bookkeepingCalls;
    if(!bookkeepingAccept)return false;
    if(!bookkeepingUsesPolicy)return true;
    // Match the actual completion callback: the latest lease is selected only
    // while holding the frame bookkeeping lock, inside receipt consumption.
    AcquireSRWLockExclusive(&bookkeepingFrameLock);
    const bool result=bookkeepingPolicy.CompleteNativeRetirement(bookkeepingPolicy.peer,
        bookkeepingPolicy.epoch,receipt.owner.generation,bookkeepingPolicy.lease);
    ReleaseSRWLockExclusive(&bookkeepingFrameLock);
    return result;
}
bool Consume(uint64_t serial){return aimp::FullPlayerRetirementConsume(serial,&CommitBookkeeping);}
void NativeOrdering(){using namespace aimp;
    Setup();assert(FullPlayerRetirementAllowsConstruction(generation));assert(Begin());const auto started=FullPlayerRetirementRead();
    now+=100;assert(Begin());assert(FullPlayerRetirementRead().beganMs==started.beganMs&&prepares==1);
    assert(!FullPlayerRetirementAllowsConstruction(generation));Phase();assert(!resets&&!inputs&&!finalizes);
    NativeDestroy();auto receipt=FullPlayerRetirementRead();assert(releases==1&&bodies==1&&executors==1&&services==1);
    assert(receipt.releaseReturned&&receipt.receipt.bodyDestroyed&&receipt.receipt.executorDestroyed&&receipt.receipt.serviceDestroyed);
    assert(!FullPlayerRetirementProofCurrent(receipt.receipt)&&!Consume(receipt.receipt.serial));
    finalResult=FullPlayerRetirementResult::Pending;Phase();receipt=FullPlayerRetirementRead();
    assert(resets==1&&inputs==1&&!entryReentry&&!receipt.ready&&FullPlayerRetirementProofCurrent(receipt.receipt));
    finalResult=FullPlayerRetirementResult::Ready;Phase();receipt=FullPlayerRetirementRead();
    assert(receipt.ready&&resets==1&&inputs==1&&!Consume(receipt.receipt.serial+1));
    auto changed=receipt.receipt;changed.pool++;assert(!FullPlayerRetirementProofCurrent(changed));
    reuse=false;assert(!Consume(receipt.receipt.serial));reuse=true;
    retirementNativeActive=1;assert(!Consume(receipt.receipt.serial));retirementNativeActive=0;
    assert(bookkeepingCalls==0);
    assert(Consume(receipt.receipt.serial)&&!Consume(receipt.receipt.serial)&&bookkeepingCalls==1);
    assert(FullPlayerRetirementAllowsConstruction(generation));++generation;assert(!FullPlayerRetirementAllowsConstruction(generation));
    catalogSerial=receipt.receipt.serial;catalogGeneration=generation;catalogConstruction=true;
    assert(FullPlayerRetirementAllowsConstruction(generation)); // Exact prepared next-generation catalog proof.
    ++catalogSerial;assert(!FullPlayerRetirementAllowsConstruction(generation));--catalogSerial;
    ++catalogGeneration;assert(!FullPlayerRetirementAllowsConstruction(generation));--catalogGeneration;
    catalogConstruction=false;--generation;
    W(image+0x134EF3C,0,1);assert(!FullPlayerRetirementAllowsConstruction(generation));W(image+0x134EF3C,0,uint32_t(P(pool)));
    assert(FullPlayerRetirementAllowsConstruction(generation));
    BodyIdentity(20);assert(Begin());assert(FullPlayerRetirementRead().receipt.serial>receipt.receipt.serial);
    assert(FullPlayerRetirementRead().consumedSerial==receipt.receipt.serial);NativeDestroy();Phase();assert(FullPlayerRetirementRead().ready);
}
void FailClosed(){using namespace aimp;
    // Nothing is destroyed yet: a refusal is asked again for BeginPatienceMs before it is final.
    Setup();hidingGraph=true;assert(!Begin()&&!FullPlayerRetirementRead().failed&&FullPlayerRetirementBeginWaits());
    assert(!std::strcmp(FullPlayerRetirementBeginRefusal(),"hiding_child_allocation_retirement_unproven"));
    now+=BeginPatienceMs;assert(!Begin()&&FullPlayerRetirementRead().failed&&!FullPlayerRetirementBeginWaits());NativeDestroy();assert(releases==1&&bodies==1&&!resets);
    Setup();killGraph=true;assert(!Begin()&&FullPlayerRetirementBeginWaits());killGraph=false;assert(!Begin()&&!prepares);   // not every frame
    now+=BeginAgainMs;assert(Begin()&&!FullPlayerRetirementBeginWaits()&&!FullPlayerRetirementRead().failed);
    Setup();prepare=false;assert(!Begin()&&!withoutAsked&&FullPlayerRetirementBeginWaits());now+=BeginAgainMs;assert(!Begin()&&!withoutAsked&&prepares==2);
    now+=BeginWithoutEquipmentMs;assert(!Begin()&&withoutAsked&&!FullPlayerRetirementRead().failed);
    prepareWithout=true;now+=BeginAgainMs;assert(Begin()&&withoutAsked&&FullPlayerRetirementRead().active);prepareWithout=false;
    Setup();prepare=false;assert(!Begin());now+=BeginPatienceMs;assert(!Begin()&&FullPlayerRetirementRead().failed);
    assert(!Begin()&&!FullPlayerRetirementBeginWaits());
    for(unsigned kind=0;kind<8;++kind){Setup();assert(Begin());
        if(kind==0)badRelease=true;if(kind==1)skipService=true;if(kind==2)changeWorld=true;
        NativeDestroy(kind==3);
        if(kind==4)++generation;if(kind==5)W(image+0x134EF3C,0,1);
        if(kind==6)badInput=true;if(kind==7)badInventory=true;
        Phase();const auto result=FullPlayerRetirementRead();assert(result.failed&&!result.ready);
        assert(!Consume(result.receipt.serial)&&!FullPlayerRetirementAllowsConstruction(generation)&&!bookkeepingCalls);
        assert(releases==1&&bodies==1&&executors==1&&services==(kind==1?0u:1u));
    }
    // Waiting is no failure, however long a native graph keeps its reference: the receipt completes when it lets go.
    Setup();assert(Begin());NativeDestroy();finalResult=FullPlayerRetirementResult::Pending;
    for(int i=0;i<30;++i){now+=session_timeouts::kNativeApplicationMs;Phase();assert(!FullPlayerRetirementRead().failed&&!FullPlayerRetirementRead().ready);}
    finalResult=FullPlayerRetirementResult::Ready;Phase();assert(FullPlayerRetirementRead().ready);
    Setup();assert(Begin());NativeDestroy();W(image+0x1307A48+17*0xB0,0,uint32_t(owner.body));Phase();
    assert(FullPlayerRetirementRead().failed&&!resets&&!inputs);
    Setup();Complete();W(P(local),0x7C8,0x998);assert(!Consume(FullPlayerRetirementRead().receipt.serial)&&!bookkeepingCalls);
    Setup();assert(Begin());NativeDestroy();finalResult=FullPlayerRetirementResult::Refused;Phase();assert(FullPlayerRetirementRead().failed);
}
// Clothes and space suits (game/player_swap.h): another own player in the same world, between two copies.
void NextPlayer(){W(P(nextLocal),0,uint32_t(image+0xEF5D80));W(P(nextLocal),0x50,12);W(P(nextLocal),0x54,0xC);W(P(nextLocal),0x58,0xD);
    W(P(nextLocal),0x64,uint32_t(P(localProfile)));W(P(nextLocal),0x7C8,0x777);W(P(nextLocal),0x31C,uint32_t(P(nextRecognition)));
    W(P(nextLocal),0x3AD0,uint32_t(P(nextService)));W(P(nextRecognition),0x44,uint32_t(P(sharedInput)+0x48));
    W(P(sharedInventory),0x3BC0,uint32_t(P(nextLocal)));std::memset(local,0xA5,sizeof(local));}
void PlayerSwapped(){using namespace aimp;const auto next=P(nextLocal);
    Setup();NextPlayer();assert(FullPlayerRetirementAdoptPlayer(next)&&!adopted);                     // no copy was ever retired here
    Setup();Complete();NextPlayer();assert(!FullPlayerRetirementAdoptPlayer(next));                   // a receipt still in use is nobody's to change
    Setup();Complete();const auto serial=FullPlayerRetirementRead().receipt.serial;assert(Consume(serial)&&FullPlayerRetirementAllowsConstruction(generation));
    NextPlayer();assert(!FullPlayerRetirementAllowsConstruction(generation));                         // the old player is gone: no copy beside the new one yet
    adopt=false;assert(!FullPlayerRetirementAdoptPlayer(next)&&!FullPlayerRetirementAllowsConstruction(generation));adopt=true;
    assert(FullPlayerRetirementAdoptPlayer(next)&&adopted==next&&adoptedId==12&&adoptedSerial==serial&&FullPlayerRetirementAllowsConstruction(generation));
    BodyIdentity(21);owner.local=next;owner.localId=12;assert(Begin());                              // ... and the next copy retires beside it
    for(unsigned kind=0;kind<3;++kind){Setup();Complete();assert(Consume(FullPlayerRetirementRead().receipt.serial));NextPlayer();   // another world, pool or input: refused
        if(kind==0)W(image+0x12F0C88,0,uint32_t(P(pool)));if(kind==1)W(image+0x134EF3C,0,1);if(kind==2)W(P(nextRecognition),0x44,1);
        assert(!FullPlayerRetirementAdoptPlayer(next)&&!FullPlayerRetirementAllowsConstruction(generation));}
    Setup();Complete();assert(Consume(FullPlayerRetirementRead().receipt.serial));NextPlayer();++generation;adopted=0;
    assert(FullPlayerRetirementAdoptPlayer(next)&&!adopted);--generation;                              // a load's new world has its own proof
}
void AtomicBookkeeping(){using namespace aimp;Setup();Complete();const auto serial=FullPlayerRetirementRead().receipt.serial;
    assert(!FullPlayerRetirementConsume(serial,nullptr)&&!bookkeepingCalls);
    bookkeepingAccept=false;assert(!Consume(serial)&&bookkeepingCalls==1);
    auto receipt=FullPlayerRetirementRead();assert(receipt.active&&receipt.ready&&!receipt.consumedSerial);
    assert(!FullPlayerRetirementAllowsConstruction(generation));

    bookkeepingAccept=true;bookkeepingUsesPolicy=true;assert(bookkeepingPolicy.Begin(91,101,generation));
    bookkeepingPolicy.consumed=true;
    // A still-active policy refuses bookkeeping without spending the native
    // receipt. A later exact retirement may retry the same completed receipt.
    assert(!Consume(serial)&&bookkeepingCalls==2);
    assert(FullPlayerRetirementRead().active&&!FullPlayerRetirementRead().consumedSerial);
    bookkeepingPolicy.Retire();const auto earlierLease=bookkeepingPolicy.lease;
    bookkeepingPolicy.Retire();assert(bookkeepingPolicy.lease!=earlierLease);
    assert(!bookkeepingPolicy.CompleteNativeRetirement(91,101,generation,earlierLease));
    assert(Consume(serial)&&bookkeepingCalls==3);
    receipt=FullPlayerRetirementRead();assert(!receipt.active&&receipt.consumedSerial==serial);
    assert(!bookkeepingPolicy.consumed&&!bookkeepingPolicy.restartRequired&&!bookkeepingPolicy.active);
    assert(!Consume(serial)&&bookkeepingCalls==3&&FullPlayerRetirementAllowsConstruction(generation));
    assert(bookkeepingPolicy.Begin(92,102,generation));
}
void Signatures(){using namespace aimp;Setup();retirementAttempted=retirementInstalled=false;
    const uint8_t release[]={0x51,0x53,0x55,0x56,0x57,0x8B,0xF9};std::memcpy(reinterpret_cast<void*>(image+0x3BFC90),release,sizeof(release));
    for(auto pair:{std::pair<uint32_t,uint32_t>{0x3CFAA0,0xD2FB76},{0x279440,0xD26C18},{0x27F610,0xD26E14}}){
        uint8_t bytes[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};const uint32_t handler=uint32_t(image+pair.second);
        std::memcpy(bytes+3,&handler,4);std::memcpy(reinterpret_cast<void*>(image+pair.first),bytes,sizeof(bytes));}
    uint8_t inputCode[]={0x56,0x8B,0xF1,0xC7,0x06,0,0,0,0,0xE8,0x62,0xFB,0xFF,0xFF};W(P(inputCode),5,uint32_t(image+0xFE3B28));
    uint8_t resetCode[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68,0,0,0,0};W(P(resetCode),9,uint32_t(image+0xD2EB10));
    std::memcpy(reinterpret_cast<void*>(image+0x597B80),inputCode,sizeof(inputCode));std::memcpy(reinterpret_cast<void*>(image+0x3B3220),resetCode,sizeof(resetCode));
    W(image+0xEB19F0,0,uint32_t(image+0x280680));W(image+0xFE3B28,0,uint32_t(image+0x597B80));
    assert(FullPlayerRetirementInstall(image)&&hooks==4&&FullPlayerRetirementInstall(image)&&!FullPlayerRetirementInstall(image+16));
    retirementAttempted=retirementInstalled=false;hooks=0;*reinterpret_cast<uint8_t*>(image+0x3B3220)=0x6A;
    assert(!FullPlayerRetirementInstall(image)&&!hooks);
}
DWORD WINAPI HoldExecution(void*){aimp::RetirementExecution guard;assert(guard.section&&guard.fenced);
    SetEvent(fenceEntered);assert(WaitForSingleObject(fenceRelease,3000)==WAIT_OBJECT_0);return 0;}
DWORD WINAPI EnterRelease(void*){SetEvent(wrapperEntered);aimp::RetirementReleaseBody(body,nullptr);return 0;}
DWORD WINAPI EnterBegin(void*){SetEvent(beginEntered);concurrentBegin=Begin();return 0;}
void ExecutionExclusion(){using namespace aimp;Setup();assert(Begin());
    // Hold the same execution scope used by Phase/Consume, but deliberately
    // leave the observation counter at zero. The native wrapper must still
    // wait: an atomic zero check is not the lifetime exclusion mechanism.
    nativeReleaseVisited=CreateEventW(nullptr,TRUE,FALSE,nullptr);fenceEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    fenceRelease=CreateEventW(nullptr,TRUE,FALSE,nullptr);wrapperEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(nativeReleaseVisited&&fenceEntered&&fenceRelease&&wrapperEntered);
    auto holder=CreateThread(nullptr,0,&HoldExecution,nullptr,0,nullptr);assert(holder);
    assert(WaitForSingleObject(fenceEntered,3000)==WAIT_OBJECT_0&&retirementNativeActive==0);
    auto wrapper=CreateThread(nullptr,0,&EnterRelease,nullptr,0,nullptr);assert(wrapper);
    assert(WaitForSingleObject(wrapperEntered,3000)==WAIT_OBJECT_0);
    assert(WaitForSingleObject(nativeReleaseVisited,50)==WAIT_TIMEOUT);
    SetEvent(fenceRelease);assert(WaitForSingleObject(holder,3000)==WAIT_OBJECT_0);
    assert(WaitForSingleObject(wrapper,3000)==WAIT_OBJECT_0&&WaitForSingleObject(nativeReleaseVisited,0)==WAIT_OBJECT_0);
    assert(releases==1&&FullPlayerRetirementRead().releaseReturned&&!retirementNativeActive);
    for(HANDLE h:{holder,wrapper,nativeReleaseVisited,fenceEntered,fenceRelease,wrapperEntered})CloseHandle(h);
    nativeReleaseVisited=fenceEntered=fenceRelease=wrapperEntered=nullptr;
}
void PreAdmissionExclusion(){using namespace aimp;Setup();assert(!FullPlayerRetirementRead().active);concurrentBegin=true;
    // A release starts before receipt admission. Begin must wait for that
    // original to return and reject its now-retired identity, rather than pin
    // the still-apparently-live fields partway through native destruction.
    nativeReleaseVisited=CreateEventW(nullptr,TRUE,FALSE,nullptr);nativeReleaseContinue=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    wrapperEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);beginEntered=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(nativeReleaseVisited&&nativeReleaseContinue&&wrapperEntered&&beginEntered);
    auto native=CreateThread(nullptr,0,&EnterRelease,nullptr,0,nullptr);assert(native);
    assert(WaitForSingleObject(nativeReleaseVisited,3000)==WAIT_OBJECT_0);
    auto admission=CreateThread(nullptr,0,&EnterBegin,nullptr,0,nullptr);assert(admission);
    assert(WaitForSingleObject(beginEntered,3000)==WAIT_OBJECT_0);
    assert(WaitForSingleObject(admission,50)==WAIT_TIMEOUT&&!FullPlayerRetirementRead().active);
    SetEvent(nativeReleaseContinue);assert(WaitForSingleObject(native,3000)==WAIT_OBJECT_0);
    assert(WaitForSingleObject(admission,3000)==WAIT_OBJECT_0&&!concurrentBegin&&!prepares);
    assert(releases==1&&!FullPlayerRetirementRead().active);
    for(HANDLE h:{native,admission,nativeReleaseVisited,nativeReleaseContinue,wrapperEntered,beginEntered})CloseHandle(h);
    nativeReleaseVisited=nativeReleaseContinue=wrapperEntered=beginEntered=nullptr;
}
}
DWORD RetirementTestNow(){return fixture::now;}
void* RetirementTestReturn(){return reinterpret_cast<void*>(fixture::caller);}
namespace aimp {
void LogWrite(const char*,const char*,...){}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool HookFunction(void*,void*,void**){++fixture::hooks;return true;}
PlayerHidingNativeSnapshot PlayerHidingNativeRead(){PlayerHidingNativeSnapshot s;s.graphRetained=fixture::hidingGraph;return s;}
PlayerHidingKillNativeSnapshot PlayerHidingKillNativeRead(){PlayerHidingKillNativeSnapshot s;s.graphRetained=fixture::killGraph;return s;}
bool PlayerHidingNativeAwaitsCopyRelease(){return false;}
bool PlayerHidingKillNativeAwaitsCopyRelease(){return false;}
bool FullPlayerEquipmentPrepareRetirementReceipt(const FullPlayerRetirementReceipt& r,bool without){++fixture::prepares;fixture::withoutAsked=without;return (fixture::prepare||(without&&fixture::prepareWithout))&&r.owner.body==fixture::owner.body;}
FullPlayerRetirementResult FullPlayerEquipmentFinalizeRetirement(const FullPlayerRetirementReceipt& r){++fixture::finalizes;
    assert(FullPlayerRetirementProofCurrent(r));return fixture::finalResult;}
FullPlayerEquipmentRetirementSnapshot FullPlayerEquipmentRetirementRead(){return {};}
FullPlayerEquipmentRetirementSnapshot FullPlayerHeldRetirementRead(){return {};}
bool FullPlayerEquipmentReuseReady(){return fixture::reuse;}
bool FullPlayerEquipmentAdoptPlayer(uint64_t serial,uintptr_t local,uint32_t id){fixture::adopted=local;fixture::adoptedId=id;fixture::adoptedSerial=serial;return fixture::adopt;}
bool FullPlayerCatalogLifetimeConstructionReady(uint64_t serial,uint32_t generation){
    return fixture::catalogConstruction&&serial==fixture::catalogSerial&&generation==fixture::catalogGeneration;}
}
int main(){fixture::NativeOrdering();fixture::FailClosed();fixture::PlayerSwapped();fixture::AtomicBookkeeping();fixture::ExecutionExclusion();fixture::PreAdmissionExclusion();fixture::Signatures();
    DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(fixture::image+0x134EF48));
    VirtualFree(reinterpret_cast<void*>(fixture::image),0,MEM_RELEASE);
    std::puts("retirement receipt policy: exact original-return ordering, no old-body reads, reference and reuse admission");}
