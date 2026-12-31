// Production aim hooks/phase fence/retirement logic. Native originals, current
// copy input and the core's completed native receipt are explicit boundaries.
#include <windows.h>
#include <intrin.h>
DWORD AimNow();void* AimReturn();
BOOLEAN WINAPI AimTryShared(PSRWLOCK);
#define GetTickCount AimNow
#define _ReturnAddress AimReturn
#define TryAcquireSRWLockShared AimTryShared
#include "../src/game/full_player_aim.cpp"
#undef TryAcquireSRWLockShared
#undef _ReturnAddress
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <crtdbg.h>
#include <thread>
#include <limits>
#include "game/copy_pose.h"
#include "core/config.h"
namespace aimp {
Config& Config::Get(){static Config c;return c;}
}
namespace aimp {
const story_item::Item* StoryItem(uint32_t){return nullptr;}
float CopyDuckDrop(uintptr_t){return 0;}
bool CopyPosePublish(uintptr_t,uintptr_t,const CopyPoseTargets&,uint32_t){return false;}   // a first-person body: the tree keeps its inputs
}

namespace fixture {
alignas(16) unsigned char body[0x4400]{},controller[0x1600]{},head[0x200]{};
alignas(16) unsigned char otherHeads[11][0x200]{};
alignas(16) unsigned char foreignController[0x1600]{},foreignHead[0x200]{};
uintptr_t module=0,caller=0;uint32_t now=1000,generation=7,id=20,lease=3;
aimp::full_player_input::Frame frame{};
aimp::FullPlayerRetirementReceipt receipt{};
bool presented=true,owned=true,proof=false,badRay=false,badHead=false,reenter=false;
unsigned cameraCalls=0,headCalls=0,projectiles=0,failureCalls=0,acceptedFailures=0;
unsigned foreignCameraCalls=0,foreignHeadCalls=0;
unsigned foreignBodyCalls=0,foreignProjectiles=0;
thread_local bool pauseFailedTry=false;
HANDLE failedTryEntered=nullptr,resumeFailedTry=nullptr;
std::atomic<uintptr_t> poisonBegin{0},poisonEnd{0};
std::atomic<unsigned> poisonReads{0};
struct Event {
    HANDLE handle=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    Event(){assert(handle);}~Event(){CloseHandle(handle);}
    void Set(){assert(SetEvent(handle));}
    void Wait(){assert(WaitForSingleObject(handle,5000)==WAIT_OBJECT_0);}
};
LONG CALLBACK ObservePoisonRead(EXCEPTION_POINTERS* e){
    if(e->ExceptionRecord->ExceptionCode==EXCEPTION_ACCESS_VIOLATION&&e->ExceptionRecord->NumberParameters>=2){
        const auto address=uintptr_t(e->ExceptionRecord->ExceptionInformation[1]);
        if(address>=poisonBegin.load()&&address<poisonEnd.load())++poisonReads;
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
struct Poison {
    uintptr_t at=0;PVOID observer=nullptr;
    Poison(){at=reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr,0x20000,MEM_RESERVE|MEM_COMMIT,PAGE_NOACCESS));assert(at);
        poisonBegin=at;poisonEnd=at+0x20000;poisonReads=0;observer=AddVectoredExceptionHandler(1,&ObservePoisonRead);assert(observer);}
    ~Poison(){assert(!poisonReads.load());RemoveVectoredExceptionHandler(observer);poisonBegin=poisonEnd=0;VirtualFree(reinterpret_cast<void*>(at),0,MEM_RELEASE);}
};
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t p,unsigned offset,uint32_t value){std::memcpy(reinterpret_cast<void*>(p+offset),&value,4);}
void F(uintptr_t p,unsigned offset,float value){std::memcpy(reinterpret_cast<void*>(p+offset),&value,4);}
void DrainRefused(){assert(!aimp::FullPlayerAimTryRetirementDrain());}
aimp::FullPlayerAimRetirementTargets Targets(){
    aimp::FullPlayerAimRetirementTargets out;out.body=P(body);out.controller=P(controller);out.id=id;out.generation=generation;
    out.heads[0]=P(head);for(unsigned i=1;i<12;++i)out.heads[i]=P(otherHeads[i-1]);return out;
}
bool FixtureHead(uintptr_t self){if(self==P(head))return true;for(auto& row:otherHeads)if(self==P(row))return true;return false;}
uintptr_t __fastcall NativeVector(void*,void*,float* out){out[0]=19;out[1]=20;out[2]=21;out[3]=0;return P(out);}
float __fastcall NativeAngle(void*,void*,uint32_t){return 11.f;}
void __fastcall Camera(void* self,void*){
    using namespace aimp;
    if(P(self)==P(foreignController)){++foreignCameraCalls;assert(!actorScope.body&&!producingCameraAim);
        const auto saved=caller;float out[4]{};caller=module+0x38225D;Position(nullptr,nullptr,out);assert(out[0]==19);
        caller=module+0x382269;Direction(nullptr,nullptr,out);assert(out[2]==21);caller=saved;return;}
    ++cameraCalls;assert(P(self)==P(controller));DrainRefused();
    assert(TryAcquireSRWLockExclusive(&metricsLock));ReleaseSRWLockExclusive(&metricsLock);
    float origin[4]{},direction[4]{};const auto saved=caller;
    caller=module+0x38225D;Position(nullptr,nullptr,origin);
    caller=module+0x382269;Direction(nullptr,nullptr,direction);Operand(0,0);caller=saved;
    std::memcpy(controller+0x60,direction,12);std::memcpy(controller+0x70,origin,12);
    if(badRay)F(P(controller),0x60,3.f);
    if(reenter){
        const auto outer=actorScope.Identity();const auto ray=rayOperands;
        FullPlayerAimEnterActor(0);assert(!actorScope.body&&!producingCameraAim);FullPlayerAimLeaveActor(0);
        assert(actorScope.Identity()==outer&&rayOperands==ray&&producingCameraAim);
        for(unsigned i=0;i<18;++i)FullPlayerAimEnterActor(0);
        for(unsigned i=0;i<18;++i)FullPlayerAimLeaveActor(0);
        assert(actorScope.Identity()==outer&&rayOperands==ray&&producingCameraAim);
        CameraAim(foreignController,nullptr);assert(actorScope.Identity()==outer&&rayOperands==ray&&producingCameraAim);
        HeadPhase(head,nullptr,3);DrainRefused();
    }
}
void __fastcall Head(void* self,void*,uint32_t phase){
    using namespace aimp;
    if(P(self)==P(foreignHead)||phase!=3){++foreignHeadCalls;assert(!headScope.body&&!headOperands);
        const auto saved=caller;caller=module+0x24CD63;assert(Pitch(nullptr,nullptr,1)==11);
        caller=module+0x24CD78;assert(Yaw(nullptr,nullptr,0)==11);caller=saved;
        float fallback=17;assert(Operand(P(&fallback),3)==P(&fallback));return;}
    ++headCalls;assert(FixtureHead(P(self))&&phase==3);DrainRefused();
    const auto saved=caller;caller=module+0x24CD63;const auto pitch=Pitch(nullptr,nullptr,1);
    caller=module+0x24CD78;const auto yaw=Yaw(nullptr,nullptr,0);caller=saved;
    const auto x=*reinterpret_cast<float*>(Operand(0,3));const auto y=*reinterpret_cast<float*>(Operand(0,4));
    F(P(self),0x1C4,pitch*2);F(P(self),0x1C8,yaw*3);F(P(self),0xB8,x);F(P(self),0xBC,y);
    if(badHead)F(P(self),0x1C4,8);
    if(reenter){const auto savedScope=headScope.Identity();const auto operands=headOperands;
        HeadPhase(foreignHead,nullptr,3);HeadPhase(head,nullptr,2);
        assert(headScope.Identity()==savedScope&&headOperands==operands);}
}
void __fastcall Projectile(void* self,void*){
    if(P(self)==P(foreignController)){++foreignProjectiles;assert(!aimp::actorScope.body&&!aimp::producingCameraAim);return;}
    ++projectiles;DrainRefused();
}
void __fastcall Body(void* self,void*){assert(P(self)==P(foreignController));++foreignBodyCalls;
    assert(!aimp::actorScope.body&&!aimp::producingCameraAim);}
void Setup(){
    using namespace aimp;assert(!phaseDepth&&!retirementDepth&&!actorDepth&&!phaseEntrants.load());
    if(!module){module=P(VirtualAlloc(nullptr,0x1360000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(module);}
    std::memset(body,0,sizeof(body));std::memset(controller,0,sizeof(controller));std::memset(head,0,sizeof(head));std::memset(otherHeads,0,sizeof(otherHeads));
    base=module;installed=attempted=true;metrics={};metrics.installed=true;activeFailure={};
    actorScope={};headScope={};producingCameraAim=false;rayOperands=headOperands=0;
    phaseAdmitted=false;phaseEntrants=0;retirementTargets={};refusedTargets={};pauseFailedTry=false;
    now=1000;generation=7;id=20;lease=3;caller=0;presented=owned=true;proof=badRay=badHead=reenter=false;
    cameraCalls=headCalls=projectiles=failureCalls=acceptedFailures=foreignCameraCalls=foreignHeadCalls=0;
    foreignBodyCalls=foreignProjectiles=0;
    W(P(body),0x50,id);W(P(body),0x1100,uint32_t(P(controller)));W(P(controller),0x1528,uint32_t(P(body)));W(P(head),4,uint32_t(P(body)));
    for(auto& row:otherHeads)W(P(row),4,uint32_t(P(body)));
    const auto targets=Targets();for(unsigned i=0;i<12;++i)W(P(body),0x370+i*4,uint32_t(targets.heads[i]));
    W(P(body),0x36C,uint32_t(P(foreignHead))); // Secondary persistent head is not the current primary action.
    W(module,0x12F0C88,uint32_t(module+0x100));W(module+0x100,0x58,uint32_t(module+0x200));
    F(module,0xEAB5AC,2);F(module,0xDC3440,3);
    frame={};frame.generation=generation;frame.sequence=1;frame.capturedMs=now;frame.lease=lease;frame.enabled=1;
    frame.aim.valid=1;frame.aim.direction[2]=1;frame.aim.distance=100;frame.aim.cameraOffset[1]=1;
    frame.aim.headPitch=.1f;frame.aim.headYaw=.2f;frame.aim.look[0]=.3f;frame.aim.look[1]=.4f;
    originalCameraAim=reinterpret_cast<Controller>(&Camera);originalHead=reinterpret_cast<aimp::Head>(&Head);
    originalProjectile=reinterpret_cast<Controller>(&Projectile);
    originalBodyAim=reinterpret_cast<Controller>(&Body);
    originalPosition=originalDirection=reinterpret_cast<CameraVector>(&NativeVector);
    originalPitch=originalYaw=reinterpret_cast<CameraAngle>(&NativeAngle);
    receipt={};receipt.owner={module,P(body),0,0,generation,id,1};receipt.serial=9;
    receipt.bodyDestroyed=receipt.executorDestroyed=receipt.serviceDestroyed=receipt.inventoryReset=receipt.inputDestroyed=true;
}
void Ray(){aimp::FullPlayerAimEnterActor(P(body));aimp::CameraAim(controller,nullptr);aimp::FullPlayerAimLeaveActor(P(body));}
void CompletedReceipt(){
    using namespace aimp;proof=true;assert(FullPlayerAimTryRetirementDrain());
    assert(FullPlayerAimRetirementReady(receipt));FullPlayerAimRetirementComplete(receipt);FullPlayerAimEndRetirementDrain();
}
void NativeFailureReuse(){
    using namespace aimp;Setup();badRay=true;Ray();const auto failed=FullPlayerAimRead();
    assert(failed.failed&&failed.hasFailureHistory&&failed.failures==1&&failed.failureOwner.Matches(P(body),20,7,3));
    assert(acceptedFailures==1&&lease==4&&!presented&&cameraCalls==1);
    FullPlayerAimEnterActor(P(body));CameraAim(controller,nullptr);aimp::Projectile(controller,nullptr);FullPlayerAimLeaveActor(P(body));
    assert(cameraCalls==1&&!projectiles&&FullPlayerAimRead().failed);
    assert(FullPlayerAimInstall(module)&&FullPlayerAimRead().failed); // Install never clears runtime failure.
    // A loopback re-enable/new input lease cannot heal this same native body.
    presented=true;frame.lease=lease;Ray();assert(cameraCalls==1&&FullPlayerAimRead().failed);presented=false;
    assert(FullPlayerAimTryRetirementDrain());assert(!FullPlayerAimRetirementReady(receipt));
    FullPlayerAimRetirementComplete(receipt);assert(FullPlayerAimRead().failed);proof=true;
    auto wrong=receipt;wrong.owner.id++;assert(!FullPlayerAimRetirementReady(wrong));
    wrong=receipt;wrong.owner.generation++;assert(!FullPlayerAimRetirementReady(wrong));
    wrong=receipt;wrong.owner.body++;assert(!FullPlayerAimRetirementReady(wrong));
    wrong=receipt;wrong.inputDestroyed=false;assert(!FullPlayerAimRetirementReady(wrong));
    FullPlayerAimEndRetirementDrain();W(P(body),0x50,0xDDDDDDDD);CompletedReceipt(); // No dead-body identity reread.
    auto retired=FullPlayerAimRead();assert(!retired.failed&&retired.hasFailureHistory&&retired.failureOwner==failed.failureOwner&&retired.retiredSerial==9);
    // Reused native address, different immutable ID/generation/input lease.
    ++id;++generation;++lease;W(P(body),0x50,id);frame.generation=generation;frame.lease=lease;frame.sequence=2;
    presented=true;badRay=false;Ray();HeadPhase(head,nullptr,3);
    FullPlayerAimEnterActor(P(body));aimp::Projectile(controller,nullptr);FullPlayerAimLeaveActor(P(body));
    assert(FullPlayerAimRead().rayApplied==1&&FullPlayerAimRead().headApplied==1&&projectiles==1);
    assert(FullPlayerAimRead().rayError==0&&FullPlayerAimRead().failureError==3&&FullPlayerAimRead().failureOperands==7);
    Scope old;old.body=failed.failureOwner.body;old.id=failed.failureOwner.id;old.frame.generation=7;old.frame.lease=3;old.frame.sequence=1;
    Failure(old,"delayed_old_camera",9,7);assert(!FullPlayerAimRead().failed&&FullPlayerAimRead().rejectedFailures==1&&acceptedFailures==1&&presented);
    auto key=old.Identity();key.id=id;key.generation=generation;assert(!FullPlayerRemoteAimFailure(key)); // old lease alone refuses.
    assert(FullPlayerAimTryRetirementDrain());assert(!FullPlayerAimRetirementReady(receipt));FullPlayerAimEndRetirementDrain();
}
void PhaseDrainAndNesting(){
    using namespace aimp;Setup();reenter=true;FullPlayerAimEnterActor(P(body));CameraAim(controller,nullptr);
    assert(FullPlayerAimRead().rayApplied==1&&FullPlayerAimRead().headApplied==1&&actorDepth==1&&phaseDepth==1);
    assert(foreignCameraCalls==1&&foreignHeadCalls==2);
    proof=true;DrainRefused();FullPlayerAimRetirementComplete(receipt);assert(!FullPlayerAimRead().retiredSerial);
    FullPlayerAimLeaveActor(P(body));assert(!phaseDepth&&!actorDepth);
    // Independent head native/readback phase holds the same fence, with no
    // actor update scope required. A failed head result keys the same lifetime.
    badHead=true;HeadPhase(head,nullptr,3);assert(FullPlayerAimRead().failed&&acceptedFailures==1&&!phaseDepth);
    CompletedReceipt();assert(!FullPlayerAimRead().failed&&!std::strcmp(FullPlayerAimRead().failurePhase,"head"));
    Setup();HANDLE entered=CreateEventW(nullptr,TRUE,FALSE,nullptr),finish=CreateEventW(nullptr,TRUE,FALSE,nullptr);assert(entered&&finish);
    std::thread worker([&](){FullPlayerAimEnterActor(P(body));SetEvent(entered);assert(WaitForSingleObject(finish,5000)==WAIT_OBJECT_0);FullPlayerAimLeaveActor(P(body));});
    assert(WaitForSingleObject(entered,5000)==WAIT_OBJECT_0);DrainRefused();SetEvent(finish);worker.join();CloseHandle(entered);CloseHandle(finish);
    const auto targets=Targets();assert(FullPlayerAimTryRetirementDrain(&targets));
    // Original same-thread teardown may reenter a native aim phase. It stays
    // neutral and cannot recursively acquire SRW or publish a failure.
    FullPlayerAimEnterActor(P(body));CameraAim(controller,nullptr);HeadPhase(otherHeads[10],nullptr,3);FullPlayerAimLeaveActor(P(body));
    assert(!cameraCalls&&!failureCalls&&!phaseDepth&&headCalls==1);
    assert(Word(P(otherHeads[10])+0x1C4)==0&&Word(P(otherHeads[10])+0x1C8)==0&&
        Word(P(otherHeads[10])+0xB8)==0&&Word(P(otherHeads[10])+0xBC)==0);
    assert(!metrics.headApplied&&!metrics.rayApplied&&!metrics.failures);FullPlayerAimEndRetirementDrain();
    assert(FullPlayerAimTryRetirementDrain());FullPlayerAimEndRetirementDrain();
}
void CrossThreadRetirementRefusalDoesNotReadRetiredObjects(){
    using namespace aimp;Setup();Poison poison;Event done;
    auto targets=Targets();targets.body=poison.at;targets.controller=poison.at+0x6000;
    for(unsigned i=0;i<12;++i)targets.heads[i]=poison.at+0x10000+i*0x300;
    assert(FullPlayerAimTryRetirementDrain(&targets));
    std::thread worker([&]{
        // Complete these calls while the other thread still owns exclusive.
        // All retired object addresses are inaccessible; even a caught SEH
        // read is counted by the vectored observer and invalidates the case.
        FullPlayerAimEnterActor(targets.body);assert(!phaseAdmitted&&!actorScope.body&&phaseEntrants.load()==1);
        CameraAim(reinterpret_cast<void*>(targets.controller),nullptr);
        BodyAim(reinterpret_cast<void*>(targets.controller),nullptr);
        aimp::Projectile(reinterpret_cast<void*>(targets.controller),nullptr);
        for(auto candidate:targets.heads)HeadPhase(reinterpret_cast<void*>(candidate),nullptr,3);
        HeadPhase(reinterpret_cast<void*>(targets.heads[11]),nullptr,2);
        // Foreign original functions still run exactly once, under their own
        // suspended scopes, despite sharing the same refused outer phase.
        CameraAim(foreignController,nullptr);BodyAim(foreignController,nullptr);
        aimp::Projectile(foreignController,nullptr);HeadPhase(foreignHead,nullptr,3);
        assert(!phaseAdmitted&&phaseDepth==1&&actorDepth==1&&refusedTargets==targets);
        FullPlayerAimLeaveActor(targets.body);assert(!phaseDepth&&!actorDepth&&!phaseEntrants.load());done.Set();
    });
    done.Wait();worker.join(); // A blocking shared acquire would never signal.
    assert(!poisonReads.load()&&!cameraCalls&&!headCalls&&!projectiles&&!failureCalls);
    assert(foreignCameraCalls==1&&foreignBodyCalls==1&&foreignProjectiles==1&&foreignHeadCalls==1);
    const auto status=FullPlayerAimRead();assert(status.retirementHeads==12&&status.blockedCallbacks==16&&status.phaseRefused==1);
    assert(!status.rayApplied&&!status.headApplied&&!status.failures);FullPlayerAimEndRetirementDrain();
}
void RegisteredRefusedEntrantKeepsItsTargetsUntilOuterExit(){
    using namespace aimp;Setup();Poison poison;Event tryFailed,resume,entered,finish;
    auto targets=Targets();targets.body=poison.at;targets.controller=poison.at+0x6000;
    targets.heads[11]=poison.at+0x10000;
    const auto replacement=Targets();failedTryEntered=tryFailed.handle;resumeFailedTry=resume.handle;
    assert(FullPlayerAimTryRetirementDrain(&targets));
    std::thread worker([&]{
        pauseFailedTry=true;FullPlayerAimEnterActor(targets.body);pauseFailedTry=false;
        assert(!phaseAdmitted&&phaseDepth==1&&refusedTargets==targets);
        // The drain is now released. This outer scope nevertheless stays
        // refused; nesting cannot acquire a new lifetime or touch old memory.
        FullPlayerAimEnterActor(targets.body);CameraAim(reinterpret_cast<void*>(targets.controller),nullptr);
        HeadPhase(reinterpret_cast<void*>(targets.heads[11]),nullptr,3);FullPlayerAimLeaveActor(targets.body);
        assert(!phaseAdmitted&&phaseDepth==1&&refusedTargets==targets);entered.Set();finish.Wait();
        FullPlayerAimLeaveActor(targets.body);
    });
    tryFailed.Wait();assert(phaseEntrants.load()==1);FullPlayerAimEndRetirementDrain();
    // Paused AFTER native TryShared returned false, BEFORE the production
    // callback snapshots targets: the registered entrant closes that gap.
    assert(!FullPlayerAimTryRetirementDrain(&replacement)&&retirementTargets==targets);
    resume.Set();entered.Wait();assert(!FullPlayerAimTryRetirementDrain(&replacement)&&retirementTargets==targets);
    finish.Set();worker.join();failedTryEntered=resumeFailedTry=nullptr;
    assert(!phaseEntrants.load()&&!poisonReads.load()&&!cameraCalls&&!headCalls&&!failureCalls);
    assert(FullPlayerAimTryRetirementDrain(&replacement)&&retirementTargets==replacement);FullPlayerAimEndRetirementDrain();
    Ray();assert(cameraCalls==1&&FullPlayerAimRead().rayApplied==1); // Refusal did not poison the next phase.
}
void DeadControllerUsesRetainedScalarTarget(){
    using namespace aimp;Setup();Poison poison;Event done;
    auto targets=Targets();targets.controller=poison.at+0x6000;
    W(P(body),0x1100,0); // Native DEAD has already removed its live controller.
    assert(FullPlayerAimTryRetirementDrain(&targets));
    std::thread worker([&]{
        CameraAim(reinterpret_cast<void*>(targets.controller),nullptr);
        BodyAim(reinterpret_cast<void*>(targets.controller),nullptr);
        aimp::Projectile(reinterpret_cast<void*>(targets.controller),nullptr);done.Set();
    });
    done.Wait();worker.join();assert(!poisonReads.load()&&!cameraCalls&&!projectiles&&!failureCalls);
    assert(FullPlayerAimRead().blockedCallbacks==3);FullPlayerAimEndRetirementDrain();
}
void InstallationPoison(){
    using namespace aimp;Setup();installed=false;assert(!FullPlayerAimInstall(module));
    CompletedReceipt();assert(!installed&&attempted&&FullPlayerAimRead().installationFailed);
}
}
DWORD AimNow(){return fixture::now;}void* AimReturn(){return reinterpret_cast<void*>(fixture::caller);}
BOOLEAN WINAPI AimTryShared(PSRWLOCK lock){
    const auto result=::TryAcquireSRWLockShared(lock);
    if(!result&&fixture::pauseFailedTry){
        assert(fixture::failedTryEntered&&fixture::resumeFailedTry);
        assert(SetEvent(fixture::failedTryEntered));
        assert(WaitForSingleObject(fixture::resumeFailedTry,5000)==WAIT_OBJECT_0);
    }
    return result;
}
namespace aimp {
bool HookFunction(void*,void*,void**){return false;}
void LogWrite(const char*,const char*,...){}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
bool FullPlayerCopyOwnsBody(uintptr_t body){return fixture::owned&&body==fixture::P(fixture::body);}
bool FullPlayerCopyPresentedInput(uintptr_t body,full_player_input::Frame& out){out={};if(!FullPlayerCopyOwnsBody(body)||!fixture::presented)return false;out=fixture::frame;return true;}
uint32_t FullPlayerCopyInputLeaseMs(){return full_player_input::kMovementLeaseMs;}
bool FullPlayerBootstrapInputHeld(uintptr_t){return false;}
bool FullPlayerRemoteAimFailure(const FullPlayerAimIdentity& key){
    ++fixture::failureCalls;
    if(!key.Matches(fixture::P(fixture::body),fixture::id,fixture::generation,fixture::lease)||!fixture::presented)return false;
    ++fixture::acceptedFailures;++fixture::lease;fixture::presented=false;return true;
}
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt& r){
    return fixture::proof&&r.serial==fixture::receipt.serial&&r.owner.body==fixture::receipt.owner.body&&
        r.owner.id==fixture::receipt.owner.id&&r.owner.generation==fixture::receipt.owner.generation;
}
}
int main(){
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
    fixture::NativeFailureReuse();fixture::PhaseDrainAndNesting();
    fixture::CrossThreadRetirementRefusalDoesNotReadRetiredObjects();
    fixture::RegisteredRefusedEntrantKeepsItsTargetsUntilOuterExit();fixture::DeadControllerUsesRetainedScalarTarget();
    fixture::InstallationPoison();
    std::puts("full_player_aim: exact lifetime failure, native phase drain, original readbacks and retirement reuse PASS (native/copy boundaries doubled)");
}
