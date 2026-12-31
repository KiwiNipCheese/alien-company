// Includes the production implementation; native
// originals are boundary doubles, never substitutes for native acceptance.
#include <windows.h>
#include <intrin.h>
DWORD DeathTestNow();void* DeathTestReturn();
#define GetTickCount DeathTestNow
#define _ReturnAddress DeathTestReturn
#include "../src/game/full_player_death_retirement.cpp"
#undef _ReturnAddress
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <crtdbg.h>
#include <initializer_list>

namespace fixture {
uintptr_t module=0,caller=0;uint32_t now=1000,generation=7;
alignas(16) unsigned char body[0x4400],local[0x4400],inventory[0x3D24],recognition[0x60],service[0x400];
alignas(16) unsigned char request[0x80],replacement[0x80],profile[0x40],link[32],manager[64],pool[64],world[64];
alignas(16) unsigned char inputContext[0x40],inputAllocation[0x40];
aimp::FullPlayerNativeContext owner;aimp::FullPlayerRemoteSnapshot remote;aimp::FullPlayerRetirementSnapshot core;
bool context=true,poisoned=false,skipBody=false,wrongCaller=false,wrongRequest=false,changedIdentity=false;
bool dispatchAllowed=true;unsigned updates=0,bodyCalls=0,dispatches=0;
bool exitIncomplete=false,exitReentered=false,exitReplacement=false,wrongExitRequest=false,neutralBusy=false,revoked=false;
unsigned exits=0,neutralCalls=0,quietCalls=0;uint32_t revokedLease=4;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,unsigned offset,uint32_t v){std::memcpy(reinterpret_cast<void*>(p+offset),&v,4);}
uint32_t R(uintptr_t p,unsigned offset){uint32_t v;std::memcpy(&v,reinterpret_cast<void*>(p+offset),4);return v;}
void NoStorageLock(){assert(TryAcquireSRWLockExclusive(&aimp::storageLock));ReleaseSRWLockExclusive(&aimp::storageLock);}
void __fastcall NativeBodyDeath(void* self,void*){
    assert(P(self)==owner.body);NoStorageLock();++bodyCalls;
    // Native3B88F0 destroys controller1100 and sets28B; the HP0 source
    // was the previously admitted health path, not this adapter.
    W(owner.body,0x1100,0);body[0x28B]=1;
    if(changedIdentity)W(owner.body,0x50,owner.id+1);
}
void __fastcall NativeUpdate(void* self,void*,const uint32_t* descriptor){
    assert(P(self)==owner.body+0x2F88&&descriptor[0]==owner.body+0x2CD0);NoStorageLock();++updates;
    if(R(owner.body,0x2F90)!=3){
        const auto old=caller;caller=module+(wrongCaller?0x39914:0x3BFD8B);
        if(!skipBody)aimp::BodyDied(body,nullptr);caller=old;
        if(wrongRequest)W(owner.body,0x2FF4,uint32_t(P(replacement)));
        W(owner.body,0x2FE4,3);W(owner.body,0x2F90,3);
    }
}
void __fastcall NativeInputExit(void*,void*,uintptr_t actor,uintptr_t context){
    assert(actor==owner.body&&context==P(inputContext));NoStorageLock();++exits;
    assert(!aimp::FullPlayerDeathRetirementAllowsConstruction());
    if(exitReentered)aimp::FullPlayerDeathRetirementInputEntered(P(service));
    if(exitReplacement)W(owner.body,0x50,owner.id+1);
    if(exitIncomplete)return;
    body[0x3AD5]=0;W(context,0x2C,0);W(context,0x30,0);
    for(unsigned i=0;i<18;++i)W(P(service),0x88+i*0x2C,0);
    // These native allocations may be destroyed by the original exit. The
    // observer must not reread the former type6 request after return.
    std::memset(inputAllocation,0xDD,sizeof(inputAllocation));
}
void Setup(){
    using namespace aimp;
    if(module){DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48));assert(VirtualFree(reinterpret_cast<void*>(module),0,MEM_RELEASE));}
    module=P(VirtualAlloc(nullptr,0x1360000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(module);
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48));
    std::memset(body,0,sizeof(body));std::memset(request,0,sizeof(request));std::memset(service,0,sizeof(service));
    std::memset(replacement,0,sizeof(replacement));std::memset(recognition,0,sizeof(recognition));
    image=module;installed=attempted=true;storage={};storage.installed=true;nextSerial=0;deathScope=nullptr;callbackDepth=0;
    inputClosure={};inputEntry=0;nextInputClosure=0;neutralScope=nullptr;quietScope=nullptr;inputExitDepth=0;
    original=reinterpret_cast<Update>(&NativeUpdate);originalBodyDeath=reinterpret_cast<BodyDeath>(&NativeBodyDeath);
    originalInputExit=reinterpret_cast<InputExit>(&NativeInputExit);
    now=1000;generation=7;caller=0;context=true;poisoned=false;skipBody=wrongCaller=wrongRequest=changedIdentity=false;
    dispatchAllowed=true;updates=bodyCalls=dispatches=0;core={};
    exitIncomplete=exitReentered=exitReplacement=wrongExitRequest=neutralBusy=revoked=false;exits=neutralCalls=quietCalls=0;revokedLease=4;
    std::memset(inputContext,0,sizeof(inputContext));std::memset(inputAllocation,0,sizeof(inputAllocation));
    owner={module,P(body),P(local),P(inventory),generation,20,1};remote={};
    remote.bound=true;remote.verified=1;remote.peerId=11;remote.epoch=22;remote.generation=generation;
    W(module,0x134EF40,uint32_t(P(manager)));W(module,0x134EF3C,uint32_t(P(pool)));W(module,0x12F0C88,uint32_t(P(world)));
    W(owner.body,0,uint32_t(module+0xEF5D80));W(module+0xEF5D80,0x84,uint32_t(module+0x3BFD80));
    W(owner.body,0x50,owner.id);W(owner.body,0x54,123);W(owner.body,0x58,456);W(owner.body,0x64,uint32_t(P(profile)));
    W(owner.body,0x7C8,uint32_t(P(link)));W(owner.body,0x31C,uint32_t(P(recognition)));W(owner.body,0x3AD0,uint32_t(P(service)));
    W(P(service),0,uint32_t(module+0xEB19F0));W(P(service),0x24,uint32_t(owner.body));
    W(module+0xEB19F0,0x58,uint32_t(module+0x280990));
    W(owner.body,0x33C,1000u<<16);W(owner.body,0x1100,0x1234);
    W(owner.body,0x2CD0,uint32_t(owner.body));W(owner.body,0x2F88,uint32_t(module+0xEF7228));
    W(owner.body,0x2F90,2);body[0x2F94]=1;W(owner.body,0x2FE4,3);W(owner.body,0x2FD0,uint32_t(module+0x39710));
    W(owner.body,0x2FF4,uint32_t(P(request)));W(P(request),0,uint32_t(module+0xEB19DC));
    W(P(request),0xC,2);W(P(request),0x10,10);W(P(request),0x14,uint32_t(owner.body+0x2CD0));W(P(request),0x1C,2);
    std::memcpy(replacement,request,sizeof(request));
}
void Exit(){
    body[0x3AD5]=1;
    W(P(inputAllocation),0,uint32_t(module+0xEC23C0));W(P(inputAllocation),4,1);
    W(P(inputAllocation),0xC,uint32_t(module+0xEB199C));W(P(inputAllocation),0x1C,wrongExitRequest?7:6);
    W(P(inputAllocation),0x20,uint32_t(owner.body+0x2CD0));
    W(P(inputContext),0x2C,uint32_t(P(inputAllocation)+0xC));W(P(inputContext),0x30,uint32_t(P(inputAllocation)));
    W(P(service),0x88,1);aimp::InputExited(nullptr,nullptr,owner.body,P(inputContext));
}
void Phase(){const uint32_t descriptor[]={uint32_t(owner.body+0x2CD0),uint32_t(owner.body+0x2CD4)};
    aimp::Updated(reinterpret_cast<void*>(owner.body+0x2F88),nullptr,descriptor);}
aimp::FullPlayerDeathSeal Seal(aimp::FullPlayerDeathSealKind kind=aimp::FullPlayerDeathSealKind::OfflineNativeApplied){
    aimp::FullPlayerDeathSeal s;s.kind=kind;s.peer=11;s.epoch=22;s.generation=generation;s.revision[0]=8;
    if(kind!=aimp::FullPlayerDeathSealKind::OfflineNativeApplied)s.revision[1]=9;
    s.remoteLane=(kind==aimp::FullPlayerDeathSealKind::HostAcknowledged||kind==aimp::FullPlayerDeathSealKind::OfflineHostCaptured)?1:0;return s;
}
bool Dispatch(const aimp::FullPlayerNativeContext& c,void*){
    assert(c.body==owner.body);NoStorageLock();++dispatches;
    assert(!aimp::FullPlayerDeathRetirementReady(c)); // recursive dispatch excluded
    assert(!aimp::FullPlayerDeathRetirementTryDispatch(c,&Dispatch,nullptr));
    if(!dispatchAllowed)return false;
    core={};core.receipt.owner=owner;core.receipt.serial=55;core.consumedSerial=55;
    core.receipt.bodyDestroyed=core.receipt.executorDestroyed=core.receipt.serviceDestroyed=true;
    core.receipt.inventoryReset=core.receipt.inputDestroyed=true;
    poisoned=true;std::memset(body,0xDD,sizeof(body));return true;
}
void NativeAndSealSeparate(){
    using namespace aimp;Setup();assert(FullPlayerDeathRetirementAllowsConstruction());
    assert(FullPlayerDeathRetirementSeal(owner,Seal()));
    assert(!FullPlayerDeathRetirementReady(owner)&&!FullPlayerDeathRetirementAllowsConstruction());
    Phase();auto s=FullPlayerDeathRetirementRead();assert(s.completed&&!s.stable&&s.bodyReturns==1&&!s.failed);
    assert(!FullPlayerDeathRetirementReady(owner));++now;Phase();s=FullPlayerDeathRetirementRead();
    assert(s.stable&&s.completed&&s.sealed&&s.transitions==1&&bodyCalls==1&&updates==2);
    assert(FullPlayerDeathRetirementReady(owner));const auto first=s.completedMs;
    now+=20;assert(FullPlayerDeathRetirementSeal(owner,Seal()));assert(FullPlayerDeathRetirementRead().completedMs==first);
    auto changed=Seal();++changed.revision[0];assert(!FullPlayerDeathRetirementSeal(owner,changed));
    dispatchAllowed=false;assert(!FullPlayerDeathRetirementTryDispatch(owner,&Dispatch,nullptr));
    assert(FullPlayerDeathRetirementReady(owner));dispatchAllowed=true;
    assert(FullPlayerDeathRetirementTryDispatch(owner,&Dispatch,nullptr)&&dispatches==2);
    assert(!FullPlayerDeathRetirementAllowsConstruction());
    auto receipt=core.receipt;++receipt.serial;assert(!FullPlayerDeathRetirementConsumed(receipt));
    assert(FullPlayerDeathRetirementConsumed(core.receipt)&&FullPlayerDeathRetirementAllowsConstruction());
    s=FullPlayerDeathRetirementRead();assert(s.dispatched&&s.consumedCoreSerial==55&&s.seal.kind==FullPlayerDeathSealKind::OfflineNativeApplied);
    auto later=core.receipt;later.owner.id++;later.serial++;assert(FullPlayerDeathRetirementConsumed(later));
    assert(FullPlayerDeathRetirementRead().consumedCoreSerial==55); // historical proof is not repurposed
}
void NoManufacturedCompletion(){
    using namespace aimp;
    Setup();W(owner.body,0x2F90,3);W(owner.body,0x1100,0);body[0x28B]=1;
    assert(FullPlayerDeathRetirementSeal(owner,Seal()));Phase();Phase();
    assert(!FullPlayerDeathRetirementRead().completed&&!FullPlayerDeathRetirementReady(owner));
    for(unsigned n=0;n<4;++n){Setup();skipBody=n==0;wrongCaller=n==1;wrongRequest=n==2;changedIdentity=n==3;
        Phase();const auto s=FullPlayerDeathRetirementRead();assert(s.failed&&!s.stable&&!FullPlayerDeathRetirementReady(owner));
        assert(updates==1&&bodyCalls==(n==0?0u:1u));}
    Setup();Phase();Phase();assert(!FullPlayerDeathRetirementReady(owner)); // no outcome seal
    auto wrong=Seal();++wrong.epoch;assert(!FullPlayerDeathRetirementSeal(owner,wrong));
    wrong=Seal();wrong.revision[1]=9;assert(!FullPlayerDeathRetirementSeal(owner,wrong)); // offline never claims peer lane
    assert(FullPlayerDeathRetirementSeal(owner,Seal()));++generation;assert(!FullPlayerDeathRetirementReady(owner));
}
void ReplacementAndProtocolKinds(){
    using namespace aimp;
    for(unsigned n=0;n<6;++n){Setup();Phase();Phase();assert(FullPlayerDeathRetirementSeal(owner,Seal()));
        switch(n){case 0:W(owner.body,0x2FF4,uint32_t(P(replacement)));break;case 1:W(owner.body,0x54,124);break;
        case 2:W(owner.body,0x3AD0,0);break;case 3:W(module,0x134EF3C,0);break;case 4:W(owner.body,0x50,21);break;
        case 5:W(owner.body,0x1100,0x4321);break;}
        assert(!FullPlayerDeathRetirementTryDispatch(owner,&Dispatch,nullptr)&&!dispatches);}
    for(auto kind:{FullPlayerDeathSealKind::HostAcknowledged,FullPlayerDeathSealKind::ClientSealed,FullPlayerDeathSealKind::OfflineHostCaptured}){
        Setup();Phase();Phase();assert(FullPlayerDeathRetirementSeal(owner,Seal(kind))&&FullPlayerDeathRetirementReady(owner));}
}
void GenuineInputExit(){
    using namespace aimp;Setup();Exit();assert(exits==1&&inputClosure.serial);
    // The normal behavior exit is not death completion or an input update.
    assert(!storage.owner.body&&!FullPlayerDeathRetirementInputExitCurrent(owner,P(service),inputClosure.serial));
    assert(!FullPlayerCopyNeutralizeExitedDeadInput(owner,P(service),inputClosure.serial));
    Phase();assert(!neutralCalls);Phase();assert(neutralCalls==1&&!storage.inputNeutralLease); // lease still active
    revoked=true;neutralBusy=true;Phase();assert(!storage.inputNeutralLease); // real input invocation cannot be waited on
    neutralBusy=false;++now;Phase();auto s=FullPlayerDeathRetirementRead();
    assert(s.inputNeutralLease==4&&s.inputExitSerial==1&&s.inputExitedMs==1000&&s.inputNeutralMs==now&&updates==4);
    const auto neutralAt=s.inputNeutralMs;++now;Phase();assert(storage.inputNeutralMs==neutralAt);
    ++revokedLease;++now;Phase();assert(storage.inputNeutralLease==5&&storage.inputNeutralMs==now); // same stopped native owner, new revoked lease
    assert(FullPlayerDeathRetirementSeal(owner,Seal())&&FullPlayerDeathRetirementReady(owner));
    assert(FullPlayerDeathRetirementTryDispatch(owner,&Dispatch,nullptr));assert(FullPlayerDeathRetirementConsumed(core.receipt));
    assert(storage.inputNeutralLease==5&&storage.consumedCoreSerial==55);
    for(unsigned mode=0;mode<6;++mode){Setup();
        exitIncomplete=mode==0;exitReentered=mode==1;exitReplacement=mode==2;wrongExitRequest=mode==5;Exit();
        assert(exits==1);if(mode==2)W(owner.body,0x50,owner.id);
        if(mode==3)FullPlayerDeathRetirementInputEntered(P(service));
        if(mode==4)body[0x3AD5]=1;
        revoked=true;Phase();Phase();assert(!storage.inputNeutralLease&&!neutralCalls);
    }
    Setup();revoked=true;Phase();Phase();assert(!storage.inputNeutralLease&&!neutralCalls); // no fabricated exit
}
// [net] death_rejoin: a dead copy's behaviour never exits natively; its input
// service unvisited for the quiet interval after stable DEAD stands in for it.
void QuietDeadInput(){
    using namespace aimp;auto& cfg=Config::Get();cfg.deathRejoin=false;   // default on
    Setup();revoked=true;Phase();Phase();now+=5000;Phase();
    assert(!quietCalls&&!storage.inputNeutralLease&&!storage.inputQuietSinceMs); // off: 0.9.6 unchanged
    cfg.deathRejoin=true;
    Setup();revoked=true;Phase();assert(!storage.inputQuietSinceMs); // completed, not yet stable
    Phase();assert(!quietCalls&&!storage.inputNeutralLease&&storage.inputQuietSinceMs==now);
    assert(!FullPlayerDeathRetirementInputQuietCurrent(owner,P(service),inputEntry.load())); // only inside the phase
    now+=999;Phase();assert(!quietCalls);
    FullPlayerDeathRetirementInputEntered(P(service)); // a native input update restarts the interval
    now+=1;Phase();assert(!quietCalls&&storage.inputQuietSinceMs==now&&!storage.inputQuiet);
    now+=999;Phase();assert(!quietCalls);
    revoked=false;now+=1;Phase();assert(quietCalls==1&&storage.inputQuiet&&!storage.inputNeutralLease); // lease still active
    revoked=true;++now;Phase();auto s=FullPlayerDeathRetirementRead();
    assert(quietCalls==2&&s.inputNeutralLease==4&&s.inputNeutralMs==now&&!s.inputExitSerial&&s.firstStableMs==1000);
    assert(FullPlayerDeathRetirementSeal(owner,Seal())&&FullPlayerDeathRetirementReady(owner));
    assert(FullPlayerDeathRetirementTryDispatch(owner,&Dispatch,nullptr));assert(FullPlayerDeathRetirementConsumed(core.receipt));
    // A body that is not dead never reaches the quiet path.
    Setup();revoked=true;skipBody=true;Phase();Phase();now+=5000;Phase();assert(!quietCalls&&!storage.inputNeutralLease);
    cfg.deathRejoin=false;
}
// [net] death_rejoin: a copy whose native death never starts (a Joe's strangle)
// is retired as a living copy once sealed 10 s and its input quiet 1 s.
void UnstartedDeath(){
    using namespace aimp;auto& cfg=Config::Get();
    Setup();revoked=true;assert(FullPlayerDeathRetirementSeal(owner,Seal()));now+=20000;
    assert(!FullPlayerDeathRetirementUnstartedStalled()&&!FullPlayerDeathRetirementTryDispatchUnstarted(owner,&Dispatch,nullptr)); // off
    cfg.deathRejoin=true;
    Setup();revoked=true;assert(FullPlayerDeathRetirementSeal(owner,Seal()));
    now+=9999;assert(!FullPlayerDeathRetirementUnstartedStalled());
    ++now;assert(FullPlayerDeathRetirementUnstartedStalled());
    assert(!FullPlayerDeathRetirementTryDispatchUnstarted(owner,&Dispatch,nullptr)&&!dispatches); // the quiet watch starts
    now+=999;assert(!FullPlayerDeathRetirementTryDispatchUnstarted(owner,&Dispatch,nullptr)&&!dispatches);
    ++now;assert(FullPlayerDeathRetirementTryDispatchUnstarted(owner,&Dispatch,nullptr)&&dispatches==1&&quietCalls==1);
    assert(storage.dispatched&&storage.inputNeutralLease==4&&FullPlayerDeathRetirementConsumed(core.receipt));
    assert(FullPlayerDeathRetirementAllowsConstruction());
    // A death phase that started is an ordinary death, never retired as unstarted.
    Setup();revoked=true;assert(FullPlayerDeathRetirementSeal(owner,Seal()));Phase();now+=20000;
    assert(!FullPlayerDeathRetirementUnstartedStalled()&&!FullPlayerDeathRetirementTryDispatchUnstarted(owner,&Dispatch,nullptr));
    // A living body never.
    Setup();revoked=true;assert(FullPlayerDeathRetirementSeal(owner,Seal()));W(owner.body,0x33C,(1000u<<16)|5);now+=20000;
    assert(!FullPlayerDeathRetirementUnstartedStalled());
    cfg.deathRejoin=false;
}
}
DWORD DeathTestNow(){return fixture::now;}
void* DeathTestReturn(){return reinterpret_cast<void*>(fixture::caller);}
namespace aimp {
bool HookFunction(void*,void*,void**){return false;}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){assert(!fixture::poisoned);out=fixture::owner;return fixture::context;}
void LogWrite(const char*,const char*,...){}
Config& Config::Get(){static Config config;return config;}
bool FullPlayerCopyOwnsBody(uintptr_t body){assert(!fixture::poisoned);return fixture::context&&body==fixture::owner.body&&fixture::generation==fixture::owner.generation;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::remote;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return fixture::core;}
uint32_t FullPlayerCopyNeutralizeExitedDeadInput(const FullPlayerNativeContext& c,uintptr_t service,uint64_t serial){
    fixture::NoStorageLock();
    if(!FullPlayerDeathRetirementInputExitCurrent(c,service,serial))return 0;
    ++fixture::neutralCalls;assert(FullPlayerDeathRetirementRead().stable);
    return fixture::revoked&&!fixture::neutralBusy?fixture::revokedLease:0;
}
uint32_t FullPlayerCopyNeutralizeQuietDeadInput(const FullPlayerNativeContext& c,uintptr_t service,uint64_t entry,const char** why){
    fixture::NoStorageLock();
    if(!FullPlayerDeathRetirementInputQuietCurrent(c,service,entry)){if(why)*why="not_current";return 0;}
    ++fixture::quietCalls;assert(FullPlayerDeathRetirementRead().stable||FullPlayerDeathRetirementQuietUnstarted());if(why)*why="neutral";
    return fixture::revoked?fixture::revokedLease:0;
}
}
int main(){
    _set_error_mode(_OUT_TO_STDERR);_CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    fixture::NativeAndSealSeparate();fixture::NoManufacturedCompletion();fixture::ReplacementAndProtocolKinds();
    fixture::GenuineInputExit();fixture::QuietDeadInput();fixture::UnstartedDeath();
    std::puts("prepared death retirement fixture passed");
}
