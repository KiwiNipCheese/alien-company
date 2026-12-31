#include "game/clone_physics.h"
#include "game/npc_replica_native.h"
#include "game/alien_replica_native.h"
#include "game/copy_drive.h"
#include "game/clone_velocity.h"
#include "game/clone_movement_guard.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace aimp {
namespace {
uintptr_t base;
bool installed;
using SetVelocityFn = void (__thiscall*)(void*, const float*, float);
SetVelocityFn original;
SRWLOCK lock = SRWLOCK_INIT;
struct Test {
    CloneMovementIdentity identity;
    uintptr_t body, wrapper, object;
    uint32_t id;
    DWORD started, lastReport;
    bool active;
    float origin[3], axis[2], position[3], input[3], output[3];
    uint32_t calls, drives;
    DWORD thread;
};
Test test = {};
bool Copy(uintptr_t address, void* out, size_t count) {
    __try { memcpy(out,reinterpret_cast<const void*>(address),count); return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
uintptr_t Ptr(uintptr_t p) { uint32_t v=0; Copy(p,&v,4); return v; }
bool ReadWord(uintptr_t p,uint32_t* out){return Copy(p,out,4);}
struct VelocityExecution {
    CRITICAL_SECTION* section=nullptr;
    explicit VelocityExecution(bool candidate) {
        if(!candidate||!base)return;
        const auto manager=Ptr(base+0x134EF40);if(!manager)return;
        auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
        EnterCriticalSection(critical);
        if(Ptr(base+0x134EF40)!=manager){LeaveCriticalSection(critical);return;}
        section=critical;
    }
    ~VelocityExecution(){if(section)LeaveCriticalSection(section);}
};
// Resolve by both engine table ownership and fresh request identity. Never
// choose a nearby actor, a shared model pointer, or a remembered table index.
uintptr_t Controller(uint32_t id, uintptr_t body) {
    if (!id || !body || Ptr(body)!=base+0xEF5D80 || Ptr(body+0x50)!=id) return 0;
    for (unsigned i=0;i<18;++i) {
        const uintptr_t entry=base+0x1307A48+i*0xB0;
        uint8_t enabled=0;
        if (Ptr(entry)==body && Copy(entry+0xA8,&enabled,1) && enabled)
            return Ptr(entry+0xC);
    }
    return 0;
}
bool PrepareVelocity(uintptr_t wrapper, uintptr_t caller, const float* velocity, float dt, float replacement[4]) {
    bool replace=false;
    // Only the ordinary controller update, never reset/teleport (3ECD09).
    AcquireSRWLockExclusive(&lock);
    if (test.active && caller==base+0x3FFB7C &&
        wrapper==test.wrapper) {
        float position[3]={}, input[4]={};
        CloneMovementIdentity live;
        if (!ReadCloneMovementIdentity(base,test.body,test.id,ReadWord,live) || !live.Same(test.identity) ||
            Controller(test.id,test.body)!=test.wrapper || Ptr(test.wrapper+0x10)!=test.object ||
            Ptr(test.object)!=base+0x1013974 || !Ptr(test.object+8) ||
            !Copy(test.object+0x120,position,sizeof(position)) ||
            !Copy(reinterpret_cast<uintptr_t>(velocity),input,sizeof(input))) {
            test.active=false;
        } else {
            ++test.calls; test.thread=GetCurrentThreadId();
            const auto decision=CloneVelocity(GetTickCount()-test.started,dt,
                test.origin,position,input,test.axis,replacement);
            if (decision==VelocityDecision::Stop) test.active=false;
            replace=decision==VelocityDecision::Drive;
            if (replace) ++test.drives;
            memcpy(test.position,position,sizeof(position));
            memcpy(test.input,input,sizeof(test.input));
            memcpy(test.output,replace?replacement:input,sizeof(test.output));
        }
    }
    ReleaseSRWLockExclusive(&lock);
    return replace;
}
void __fastcall SetVelocity(void* wrapper,void*,const float* velocity,float dt) {
    alignas(16) float replacement[4]={};
    NpcReplicaVelocityToken npcReceipt;
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto address=reinterpret_cast<uintptr_t>(wrapper);
    // The candidate query releases replicaLock before entering CATHODE. The
    // exact native identity is revalidated by PrepareVelocity under this fence,
    // which also serializes Reset/Remove until the original call returns.
    // A newly admitted slot missed by the query waits for its next invocation;
    // it must never produce a replacement outside the execution fence.
    const bool npcCandidate=NpcReplicaNativeVelocityCandidate(address,caller);
    const bool alienCandidate=AlienReplicaNativeVelocityCandidate(address,caller);
    const bool alienSource=AlienReplicaNativeSourceVelocityCandidate(address,caller);
    VelocityExecution execution(npcCandidate||alienCandidate||alienSource);
    const bool replace=(execution.section&&((npcCandidate&&NpcReplicaNativePrepareVelocity(address,caller,velocity,dt,replacement,&npcReceipt))||
        (alienCandidate&&AlienReplicaNativePrepareVelocity(address,caller,velocity,dt,replacement)))) ||
        CopyDriveVelocity(base,address,caller,velocity,dt,replacement)||PrepareVelocity(address,caller,velocity,dt,replacement);
    // Exactly one native call, on its original thread/phase, using aligned
    // temporary input. No retained stack pointers and no extra physics calls.
    const auto sourceReceipt=execution.section&&alienSource&&!replace?
        AlienReplicaNativeSourceVelocityBegin(address,caller,velocity,dt):0;
    const auto alienReceipt=execution.section&&alienCandidate?
        AlienReplicaNativeVelocityBegin(address,caller,velocity,replace?replacement:velocity,dt):0;
    original(wrapper,replace?replacement:velocity,dt);
    if(execution.section)NpcReplicaNativeVelocityReturned(npcReceipt);
    if(alienReceipt)AlienReplicaNativeVelocityReturned(alienReceipt);
    if(sourceReceipt)AlienReplicaNativeSourceVelocityReturned(sourceReceipt);
}
}
void ClonePhysicsInstall() {
    if (installed) return;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uint8_t entry[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
    const uint8_t call[]={0xE8,0xE4,0x55,0x38,0x00};
    uint8_t bytes[6]={};
    if (!Copy(base+0x785160,bytes,sizeof(entry)) || memcmp(bytes,entry,sizeof(entry)) ||
        !Copy(base+0x3FFB77,bytes,sizeof(call)) || memcmp(bytes,call,sizeof(call))) {
        AIMP_WARN("clone physics: signature mismatch; disabled"); return;
    }
    installed=HookFunction(reinterpret_cast<void*>(base+0x785160),
        reinterpret_cast<void*>(&SetVelocity),reinterpret_cast<void**>(&original));
    NpcReplicaNativeSetVelocityHook(installed);
    AlienReplicaNativeSetVelocityHook(installed);
    AIMP_INFO("clone physics: velocity interception=%d; inactive until Ctrl+8; no animation/filter writes",installed);
}
bool ClonePhysicsBegin(uint32_t id,uintptr_t body,float yaw) {
    if (!installed || !std::isfinite(yaw)) return false;
    CloneMovementIdentity identity;
    if(!ReadCloneMovementIdentity(base,body,id,ReadWord,identity))return false;
    const uintptr_t wrapper=Controller(id,body), object=wrapper?Ptr(wrapper+0x10):0;
    float origin[3]={};
    if (!object || Ptr(object)!=base+0x1013974 || !Ptr(object+8) ||
        !Copy(object+0x120,origin,sizeof(origin))) return false;
    for(float v:origin) if(!std::isfinite(v)||std::fabs(v)>100000) return false;
    AcquireSRWLockExclusive(&lock);
    test={}; test.identity=identity; test.id=id; test.body=body; test.wrapper=wrapper; test.object=object;
    test.started=test.lastReport=GetTickCount(); test.active=true;
    memcpy(test.origin,origin,sizeof(origin));
    memcpy(test.position,origin,sizeof(origin));
    test.axis[0]=std::cos(yaw); test.axis[1]=-std::sin(yaw);
    ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("clone physics: ARMED id=%u wrapper=%08X object=%08X origin=(%.3f,%.3f,%.3f) filter2C=%08X; 2s observe + 8s native horizontal velocity, max0.4m/s; no locomotion/sync claim",
        id,static_cast<unsigned>(wrapper),static_cast<unsigned>(object),origin[0],origin[1],origin[2],static_cast<unsigned>(Ptr(object+0x2C)));
    return true;
}
bool ClonePhysicsActive() {
    AcquireSRWLockShared(&lock); const bool active=test.active; ReleaseSRWLockShared(&lock); return active;
}
void ClonePhysicsEnd() {
    AcquireSRWLockExclusive(&lock); test.active=false; ReleaseSRWLockExclusive(&lock);
}
void ClonePhysicsPoll() {
    const DWORD now=GetTickCount(); Test snapshot={}; bool report=false;
    AcquireSRWLockExclusive(&lock);
    if(test.id && (now-test.lastReport>=1000 || !test.active)) {
        if(now-test.started>=10000) test.active=false;
        test.lastReport=now; snapshot=test; report=true;
        if(!test.active) test.id=0;
    }
    ReleaseSRWLockExclusive(&lock);
    if(report) AIMP_INFO("clone physics: id=%u active=%d calls=%u overrides=%u thread=%lu physical=(%.3f,%.3f,%.3f) nativeVel=(%.3f,%.3f,%.3f) sentVel=(%.3f,%.3f,%.3f)%s",
        snapshot.id,snapshot.active,snapshot.calls,snapshot.drives,snapshot.thread,
        snapshot.position[0],snapshot.position[1],snapshot.position[2],
        snapshot.input[0],snapshot.input[1],snapshot.input[2],snapshot.output[0],snapshot.output[1],snapshot.output[2],
        snapshot.active?"":"; finished/cancelled/guarded; native input restored (zero calls means path not reached)");
}
}
