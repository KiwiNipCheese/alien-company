#include "game/clone_pose.h"
#include "game/test_lease.h"
#include "game/clone_movement_guard.h"
#include "game/clone_sight.h"
#include "game/evaluated_pose_rig.h"
#include "game/npc_pose_native.h"
#include "game/copy_pose.h"
#include "game/ragdoll_pose.h"
#include "net/bone_pose.h"
#include "net/avatar_channel.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>

namespace aimp {
namespace {
uintptr_t poseBase=0;
bool poseInstalled=false;
bool posePhaseInstalled=false;
bool poseBatchInstalled=false;
SRWLOCK poseLock=SRWLOCK_INIT;
using ArrayFn=uintptr_t (__thiscall*)(void*);
ArrayFn originalPoseArray=nullptr;
using AnimationPhaseFn=void(__thiscall*)(void*);
AnimationPhaseFn originalAnimationPhase=nullptr;
using AnimationBatchFn=void(__cdecl*)(const uintptr_t*,unsigned);
AnimationBatchFn originalAnimationBatch=nullptr;
bool PoseCopy(uintptr_t at,void* out,size_t size){
    __try{memcpy(out,reinterpret_cast<const void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool PoseRead(uintptr_t at,uint32_t* out){return PoseCopy(at,out,4);}
uint32_t PoseWord(uintptr_t at){uint32_t n=0;PoseRead(at,&n);return n;}
using Rig=evaluated_pose::Rig;
bool ReadRig(uintptr_t body,Rig& r){
    return evaluated_pose::Read(poseBase,body,r,PoseWord,PoseCopy);
}
bool StillRig(uintptr_t body,const Rig& r){
    return evaluated_pose::Still(body,r,PoseWord);
}
struct PoseState {
    bool active=false;DWORD start=0,receivedAt=0,lastReport=0;
    CloneMovementIdentity identity;Rig source,target;
    bones::Frame received;uint32_t captured=0,applied=0,rejected=0,matched=0;
    uint64_t peer=0,stream=0;uint32_t generation=0;
    sight::Basis receivedSight,renderedSight;DWORD renderedAt=0;uint32_t renderedSequence=0;
};
PoseState poseState;
struct StreamSource {bool enabled=false;uint32_t body=0,id=0,link=0,generation=0,sequence=0;DWORD at=0;Rig rig;avatar::Frame frame;};
StreamSource streamSource;
uint32_t NativePosePlayer(){
    auto world=PoseWord(poseBase+0x12F0C88);auto manager=world?PoseWord(world+8):0;
    if(!manager||!PoseWord(manager+0x84))return 0;auto array=PoseWord(manager+0x80);return array?PoseWord(array):0;
}
bool StreamSourceLive(){return streamSource.body && NativePosePlayer()==streamSource.body &&
    PoseWord(streamSource.body)==poseBase+0xEF5D80 && PoseWord(streamSource.body+0x50)==streamSource.id &&
    PoseWord(streamSource.body+0x7C8)==streamSource.link && StillRig(streamSource.body,streamSource.rig);}
void CaptureStream(uintptr_t pose,uintptr_t array){
    auto& s=streamSource;if(!s.enabled||pose!=s.rig.pose||!StreamSourceLive()||
        (s.at&&GetTickCount()-s.at<50)||array!=pose+0x10||PoseWord(array)!=s.rig.model)return;
    avatar::Frame frame;frame.bones.count=s.rig.count;frame.bones.sequence=s.sequence+1;if(!frame.bones.sequence)frame.bones.sequence=1;
    memcpy(frame.bones.hash,s.rig.hashes,s.rig.count*4);
    if(!PoseCopy(s.rig.model,frame.bones.model,s.rig.count*sizeof(bones::Trs))||
       !PoseCopy(s.body+0x70,frame.root,12)||!PoseCopy(s.body+0x174,&frame.yaw,4))return;
    frame.health=PoseWord(s.body+0x33C)&0xffff;frame.mode=PoseWord(s.body+0x2CF0);
    frame.posture=(PoseWord(s.body+0x2AF)&0xff?1:0)|(PoseWord(s.body+0x2B0)&0xff?2:0)|(PoseWord(s.body+0x2B4)&0xff?4:0);
    if(frame.health)CloneSightSourceRead(s.body,s.id,s.link,frame.sight);
    if(!avatar::Valid(frame)||!StreamSourceLive())return;
    s.frame=frame;s.sequence=frame.bones.sequence;s.at=GetTickCount();
}
// One independently owned return buffer per consumption branch and worker.
// Both verified consumers finish reading synchronously; no engine ownership or
// reference counts are transferred. Never replace hkaPose's own arrays.
struct PoseOutput {bones::Trs values[bones::MaxBones];uint32_t array[3]={};};
thread_local PoseOutput poseOutput[2];
bool PoseFocus(){DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);return pid==GetCurrentProcessId() || TestLeaseActive();}
bool LivePose(){
    CloneMovementIdentity live;
    return GetTickCount()-poseState.start<120000 &&
        ReadCloneMovementIdentity(poseBase,poseState.identity.body,poseState.identity.id,PoseRead,live,true) &&
        poseState.identity.Same(live) && (poseState.peer||StillRig(live.player,poseState.source)) && StillRig(live.body,poseState.target);
}
void EndPose(const char* why){
    if(poseState.active)AIMP_INFO("bone loopback: off (%s); captured=%u applied=%u rejected=%u matched=%u; native pose buffers untouched",
        why,poseState.captured,poseState.applied,poseState.rejected,poseState.matched);
    poseState.active=false;
}
uintptr_t ProcessPose(uintptr_t pose,uintptr_t array,uintptr_t caller){
    // NPC source capture owns the completed animator phase independently of
    // getter visibility. This getter changes only verified render consumption.
    array=NpcPoseProcessArray(pose,array,caller);
    // RVA2A5050 builds the render pose. Only override its data-fetch calls,
    // never its count queries, gameplay bone queries or Havok IK/physics calls.
    unsigned branch=caller==poseBase+0x2A51D2?0:1;
    if(caller!=poseBase+0x2A51D2 && caller!=poseBase+0x2A5298)return array;
    array=CopyPoseProcess(pose,array,branch);
    if(!TryAcquireSRWLockExclusive(&poseLock))return array;
    CaptureStream(pose,array);
    if(!poseState.active || (pose!=poseState.source.pose && pose!=poseState.target.pose)){
        ReleaseSRWLockExclusive(&poseLock);return array;
    }
    if(!LivePose()){EndPose("identity/rig changed, native combat/death, or lease expired");ReleaseSRWLockExclusive(&poseLock);return array;}
    auto& state=poseState;const bool source=!state.peer && pose==state.source.pose;const auto& rig=source?state.source:state.target;
    if(state.peer){
        avatar::Frame frame;uint64_t stream=0;uint32_t generation=0,receivedAt=0;
        const bool fresh=AvatarChannelRead(state.peer,frame,stream,generation,&receivedAt);
        if(stream!=state.stream || generation!=state.generation){EndPose("peer disconnected or source lifetime changed");ReleaseSRWLockExclusive(&poseLock);return array;}
        if(fresh && frame.bones.sequence!=state.received.sequence){state.received=frame.bones;state.receivedAt=receivedAt;
            state.receivedSight=frame.health?frame.sight:sight::Basis{};++state.captured;}
        // This render may fall back to native data. Only successful mapping
        // below makes its sight geometry eligible again.
        state.renderedSequence=0;
    }
    if(array!=pose+0x10 || PoseWord(array)!=rig.model || PoseWord(array+4)!=rig.count){
        EndPose("unexpected native array");ReleaseSRWLockExclusive(&poseLock);return array;
    }
    if(source){
        // Same pointer-free encoder/decoder used by the receiver, in-process.
        // Network fragmentation and interpolation are deliberately not implied.
        if(!state.captured || GetTickCount()-state.receivedAt>=50){
            bones::Frame frame;frame.count=rig.count;frame.sequence=state.captured+1;
            memcpy(frame.hash,rig.hashes,rig.count*4);
            if(PoseCopy(rig.model,frame.model,rig.count*sizeof(bones::Trs))){
                avatar::Frame sourceFrame,receivedFrame;sourceFrame.bones=frame;
                if(avatar::Loopback(sourceFrame,receivedFrame)){
                    state.received=receivedFrame.bones;
                    state.receivedAt=GetTickCount();++state.captured;
                }else ++state.rejected;
            }else ++state.rejected;
        }
    }else if(state.captured && GetTickCount()-state.receivedAt<=250){
        bones::Trs native[bones::MaxBones],reference[bones::MaxBones];auto& output=poseOutput[branch];unsigned matched=0;
        if(PoseCopy(rig.model,native,rig.count*sizeof(bones::Trs)) &&
           PoseCopy(rig.reference,reference,rig.count*sizeof(bones::Trs)) &&
           bones::Map(state.received,rig.count,rig.hashes,rig.parents,native,output.values,matched,reference) &&
           matched==(state.peer?state.received.count:state.source.count) && LivePose()){
            output.array[0]=reinterpret_cast<uint32_t>(output.values);output.array[1]=rig.count;
            output.array[2]=rig.count|0x80000000u;array=reinterpret_cast<uintptr_t>(output.array);
            state.matched=matched;++state.applied;
            if(state.peer){state.renderedSight=state.receivedSight;state.renderedAt=state.receivedAt;
                state.renderedSequence=state.received.sequence;}
        }else ++state.rejected;
    }
    ReleaseSRWLockExclusive(&poseLock);return array;
}
uintptr_t __fastcall PoseArray(void* pose,void*){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto array=originalPoseArray(pose);
    return ProcessPose(reinterpret_cast<uintptr_t>(pose),array,caller);
}
void __fastcall AnimationPhase(void* animator,void*){
    NpcPoseDrop(reinterpret_cast<uintptr_t>(animator));
    RagdollPoseBefore(reinterpret_cast<uintptr_t>(animator));
    const auto token=NpcPoseAnimationBegin(reinterpret_cast<uintptr_t>(animator));
    originalAnimationPhase(animator);
    RagdollPoseAfter(reinterpret_cast<uintptr_t>(animator));
    NpcPoseAnimationEnd(token,reinterpret_cast<uintptr_t>(animator));
}
void RunAnimationBatch(const uintptr_t* bodies,unsigned count,bool nativeOwner){
    NpcPoseSourceBatch batch;
    if(nativeOwner)NpcPoseSourceBatchBegin(bodies,count,batch);
    // Retail2A55F0 enqueues2A55E0 ->2A5040 for initialized bodies, then
    // joins5E9530 before returning. No adapter lock crosses this native call.
    if(nativeOwner)NpcPoseDropBatch(bodies,count,true);
    originalAnimationBatch(bodies,count);
    if(nativeOwner)NpcPoseDropBatch(bodies,count,false);
    const auto completedMs=GetTickCount();
    if(nativeOwner)NpcPoseSourceBatchComplete(batch,completedMs);
}
void __cdecl AnimationBatch(const uintptr_t* bodies,unsigned count){
    // This owner holds the native animation batch critical section and passes
    // the active character list produced by3C61D0. Unknown callers pass through.
    RunAnimationBatch(bodies,count,reinterpret_cast<uintptr_t>(_ReturnAddress())==poseBase+0x3CA050);
}
}
void ClonePoseInstall(){
    if(poseInstalled)return;poseBase=reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    const uint8_t getter[]={0xE8,0x2B,0xFE,0xFF,0xFF,0xE9,0x26,0xF9,0xFF,0xFF};
    const uint8_t consumeA[]={0xE8,0x8E,0x50,0x51,0,0x8B,0};
    const uint8_t consumeB[]={0xE8,0xC8,0x4F,0x51,0,0x8B,0};
    const uint8_t phase[]={0x64,0xA1,0,0,0,0};
    uint8_t batch[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};
    const uint32_t batchSeh=uint32_t(poseBase+0xD27F7B);memcpy(batch+3,&batchSeh,4);
    const uint8_t batchCaller[]={0xE8,0xA0,0xB5,0xED,0xFF};
    const uint8_t batchJoin[]={0xE8,0xBB,0x3E,0x34,0x00};
    uint8_t actual[16];
    if(!PoseCopy(poseBase+0x7BA260,actual,sizeof(getter)) || memcmp(actual,getter,sizeof(getter)) ||
       !PoseCopy(poseBase+0x2A51CD,actual,sizeof(consumeA)) || memcmp(actual,consumeA,sizeof(consumeA)) ||
       !PoseCopy(poseBase+0x2A5293,actual,sizeof(consumeB)) || memcmp(actual,consumeB,sizeof(consumeB)) ||
       !PoseCopy(poseBase+0x2A5040,actual,sizeof(phase)) || memcmp(actual,phase,sizeof(phase)) ||
       !PoseCopy(poseBase+0x2A55F0,actual,sizeof(batch)) || memcmp(actual,batch,sizeof(batch)) ||
       !PoseCopy(poseBase+0x3CA04B,actual,sizeof(batchCaller)) || memcmp(actual,batchCaller,sizeof(batchCaller)) ||
       !PoseCopy(poseBase+0x2A5670,actual,sizeof(batchJoin)) || memcmp(actual,batchJoin,sizeof(batchJoin))){
        AIMP_WARN("bone loopback: signature mismatch; disabled");return;
    }
    poseInstalled=HookFunction(reinterpret_cast<void*>(poseBase+0x7BA260),reinterpret_cast<void*>(&PoseArray),reinterpret_cast<void**>(&originalPoseArray));
    posePhaseInstalled=poseInstalled&&HookFunction(reinterpret_cast<void*>(poseBase+0x2A5040),reinterpret_cast<void*>(&AnimationPhase),reinterpret_cast<void**>(&originalAnimationPhase));
    poseBatchInstalled=posePhaseInstalled&&HookFunction(reinterpret_cast<void*>(poseBase+0x2A55F0),reinterpret_cast<void*>(&AnimationBatch),reinterpret_cast<void**>(&originalAnimationBatch));
    if(poseBatchInstalled&&!NpcPoseInstallGameplay(poseBase))AIMP_WARN("NPC pose: native gameplay bone query unavailable");
    NpcPoseSetHook(poseBase,poseInstalled,posePhaseInstalled,poseBatchInstalled);
    AIMP_INFO("bone loopback: render-pose hook=%d; Ctrl+Shift+3 toggles 120s local pose loopback, no Steam traffic",poseInstalled);
}
bool ClonePoseBegin(uint32_t id,uintptr_t body){
    PoseState fresh;
    if(!poseInstalled || !PoseFocus() || !ReadCloneMovementIdentity(poseBase,body,id,PoseRead,fresh.identity,true) ||
       (fresh.identity.mode!=1 && fresh.identity.mode!=2) || !ReadRig(fresh.identity.player,fresh.source) ||
       !ReadRig(body,fresh.target) || fresh.source.pose==fresh.target.pose || fresh.source.model==fresh.target.model)return false;
    unsigned matched=0;for(unsigned i=0;i<fresh.source.count;++i)
        for(unsigned j=0;j<fresh.target.count;++j)if(fresh.source.hashes[i]==fresh.target.hashes[j]){++matched;break;}
    if(matched!=fresh.source.count)return false;
    fresh.active=true;fresh.start=fresh.lastReport=GetTickCount();
    AcquireSRWLockExclusive(&poseLock);poseState=fresh;ReleaseSRWLockExclusive(&poseLock);
    AIMP_INFO("bone loopback: armed id=%u source=%u target=%u mapped=%u; 20Hz avatar fragmentation/reassembly loopback, fixed actor root, native extra bones follow parents",
        id,fresh.source.count,fresh.target.count,matched);return true;
}
bool ClonePoseActive(){AcquireSRWLockShared(&poseLock);bool active=poseState.active;ReleaseSRWLockShared(&poseLock);return active;}
bool ClonePoseLocalActive(){AcquireSRWLockShared(&poseLock);bool active=poseState.active&&!poseState.peer;ReleaseSRWLockShared(&poseLock);return active;}
bool ClonePosePeerBegin(uint32_t id,uintptr_t body,uint64_t peer){
    PoseState fresh;avatar::Frame frame;uint32_t receivedAt=0;
    if(!peer||!poseInstalled||!PoseFocus()||!ReadCloneMovementIdentity(poseBase,body,id,PoseRead,fresh.identity,true)||
       (fresh.identity.mode!=1&&fresh.identity.mode!=2)||!ReadRig(body,fresh.target)||
       !AvatarChannelRead(peer,frame,fresh.stream,fresh.generation,&receivedAt))return false;
    unsigned matched=0;for(unsigned i=0;i<frame.bones.count;++i)for(unsigned j=0;j<fresh.target.count;++j)
        if(frame.bones.hash[i]==fresh.target.hashes[j]){++matched;break;}
    if(matched!=frame.bones.count)return false;
    fresh.peer=peer;fresh.received=frame.bones;fresh.captured=1;fresh.active=true;
    fresh.receivedSight=frame.health?frame.sight:sight::Basis{};
    fresh.start=fresh.lastReport=GetTickCount();fresh.receivedAt=receivedAt;
    AcquireSRWLockExclusive(&poseLock);poseState=fresh;ReleaseSRWLockExclusive(&poseLock);
    AIMP_INFO("peer bone replay: armed peer=%llu clone=%u bones=%u generation=%u; render-only 120s, native combat wins",peer,id,matched,fresh.generation);return true;
}
void ClonePoseStreamEnable(bool enabled){AcquireSRWLockExclusive(&poseLock);streamSource.enabled=enabled;if(!enabled)streamSource.at=0;ReleaseSRWLockExclusive(&poseLock);}
bool ClonePoseStreamRead(avatar::Frame& out,uint32_t& generation){
    bool ok=false;AcquireSRWLockShared(&poseLock);
    if(streamSource.enabled&&PoseFocus()&&streamSource.at&&GetTickCount()-streamSource.at<=250&&StreamSourceLive()){
        out=streamSource.frame;generation=streamSource.generation;ok=true;}
    ReleaseSRWLockShared(&poseLock);return ok;
}
bool ClonePosePeerBinding(uint32_t id,uintptr_t body,uint64_t& peer,uint64_t& stream,uint32_t& generation){
    bool ok=false;AcquireSRWLockShared(&poseLock);
    if(poseState.active && poseState.peer && poseState.identity.id==id && poseState.identity.body==body && LivePose()){
        avatar::Frame unused;uint64_t currentStream=0;uint32_t currentGeneration=0;
        AvatarChannelRead(poseState.peer,unused,currentStream,currentGeneration);
        if(currentStream==poseState.stream && currentGeneration==poseState.generation){
            peer=poseState.peer;stream=poseState.stream;generation=poseState.generation;ok=true;}
    }ReleaseSRWLockShared(&poseLock);return ok;
}
bool ClonePosePeerSightRead(uint32_t id,uintptr_t body,uint64_t peer,uint64_t stream,uint32_t generation,sight::Basis& out){
    out={};bool ok=false;AcquireSRWLockShared(&poseLock);
    if(poseState.active && peer && poseState.peer==peer && poseState.stream==stream && poseState.generation==generation &&
       poseState.identity.id==id && poseState.identity.body==body && poseState.renderedSequence &&
       GetTickCount()-poseState.renderedAt<=250 && poseState.renderedSight.valid && LivePose()){
        avatar::Frame current;uint64_t currentStream=0;uint32_t currentGeneration=0;
        if(AvatarChannelRead(peer,current,currentStream,currentGeneration) && currentStream==stream &&
           currentGeneration==generation && current.health && current.sight.valid){
            // Match the last pose actually mapped for rendering, not a newer
            // network frame that may still fail rig mapping. Duplicate renders
            // retain packet arrival time; they cannot renew the sight lease.
            out=poseState.renderedSight;ok=true;
        }
    }ReleaseSRWLockShared(&poseLock);return ok;
}
void ClonePoseClear(){AcquireSRWLockExclusive(&poseLock);EndPose("cancelled");ReleaseSRWLockExclusive(&poseLock);}
void ClonePosePoll(){
    AcquireSRWLockExclusive(&poseLock);
    if(streamSource.enabled && poseInstalled){
        const auto player=NativePosePlayer();
        if(!PoseFocus()){streamSource.at=0;}
        else if(!StreamSourceLive()){
            streamSource.at=0;streamSource.body=0;
            Rig rig;
            if(player&&PoseWord(player)==poseBase+0xEF5D80&&PoseWord(player+0x50)&&PoseWord(player+0x7C8)&&ReadRig(player,rig)){
                streamSource.body=player;streamSource.id=PoseWord(player+0x50);streamSource.link=PoseWord(player+0x7C8);
                streamSource.rig=rig;++streamSource.generation;if(!streamSource.generation)++streamSource.generation;
                streamSource.sequence=0;AIMP_INFO("avatar capture: source=%u generation=%u bones=%u; native player registry",streamSource.id,streamSource.generation,rig.count);
            }
        }
    }
    if(poseState.active){
        if(!PoseFocus() || !LivePose())EndPose("focus/identity/combat/death/lease");
        else if(GetTickCount()-poseState.lastReport>=2000){
            poseState.lastReport=GetTickCount();
            AIMP_INFO("bone loopback: captured=%u applied=%u rejected=%u matched=%u ageMs=%u; render-only, root/AI/hiding unchanged",
                poseState.captured,poseState.applied,poseState.rejected,poseState.matched,GetTickCount()-poseState.receivedAt);
        }
    }ReleaseSRWLockExclusive(&poseLock);
}
}
