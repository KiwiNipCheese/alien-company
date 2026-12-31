#pragma once
// Unrelated legacy fixtures only. These never stand in for the native pose
// consumer in live replay. The default reports no captured/applied pose; a
// channel fixture can explicitly supply samples to verify readiness accounting.
#include "game/npc_pose_native.h"
#include "hiding_kill_native_test_stubs.h"
namespace aimp::npc_pose_test {
inline bool (*capture)(const NpcPositionActor&,avatar::Frame&,uint64_t&,uint32_t&,float*)=nullptr;
inline void (*animationComplete)(uintptr_t)=nullptr;
inline void (*batchBegin)(const uintptr_t*,unsigned,NpcPoseSourceBatch&)=nullptr;
inline void (*batchComplete)(NpcPoseSourceBatch&,uint32_t)=nullptr;
inline bool (*gameplayReady)(const NpcPositionActor&,const npc_snapshot::Binding&)=nullptr;
// The authored rig every fixture actor reports (the pose codec's input on both
// ends): one root bone with hash 1, as the one-bone fixtures use. Its key is
// the content key, which fixtures use as their frames' rig key.
inline pose_codec::Rig MakeRig(){pose_codec::Rig r;r.count=1;r.hashes[0]=1;r.parents[0]=-1;pose_codec::Prepare(r);return r;}
inline const pose_codec::Rig& FixtureRig(){static const pose_codec::Rig rig=MakeRig();return rig;}
inline uint64_t RigKey(){return FixtureRig().key;}
inline bool rigAvailable=true;
// Decoded arrivals handed to the native adapter (which still applies nothing).
inline unsigned submitted=0;inline uint32_t lastSubmitPeriodMs=0;
}
namespace aimp {
inline bool NpcPoseAvailable(){return false;}
inline bool NpcPoseInstallGameplay(uintptr_t){return false;}
inline void NpcPoseObserveRoster(const NpcPositionActor*,unsigned,bool){}
inline void NpcPoseObserveAlien(const NpcPositionActor*,bool){}
inline bool NpcPoseCapture(const NpcPositionActor& actor,avatar::Frame& frame,uint64_t& rig,uint32_t& tick,float* physics){
    rig=0;tick=0;return npc_pose_test::capture&&npc_pose_test::capture(actor,frame,rig,tick,physics);}
inline bool NpcPoseRig(const NpcPositionActor&,pose_codec::Rig& out){
    if(!npc_pose_test::rigAvailable){out.key=0;out.count=0;return false;}out=npc_pose_test::FixtureRig();return true;}
inline void NpcPoseWant(){}
inline bool NpcPoseSubmit(const NpcPositionActor&,const npc_snapshot::Frame&,uint32_t,uint32_t periodMs){
    ++npc_pose_test::submitted;npc_pose_test::lastSubmitPeriodMs=periodMs;return false;}
inline bool NpcPoseNativeReady(const NpcPositionActor&,const npc_snapshot::Binding&){return false;}
inline bool NpcPoseGameplayReady(const NpcPositionActor& actor,const npc_snapshot::Binding& binding){return npc_pose_test::gameplayReady&&npc_pose_test::gameplayReady(actor,binding);}
inline void NpcPoseRemove(const entity_path::Path&){}
inline void NpcPoseReset(){}
inline void NpcPoseResetAlien(){}
inline std::string NpcPoseJson(){return "{}";}
inline void NpcPoseSetHook(uintptr_t,bool,bool,bool){}
inline void NpcPoseSourceBatchBegin(const uintptr_t* bodies,unsigned count,NpcPoseSourceBatch& batch){
    if(npc_pose_test::batchBegin)npc_pose_test::batchBegin(bodies,count,batch);}
inline void NpcPoseSourceBatchComplete(NpcPoseSourceBatch& batch,uint32_t completed){
    if(npc_pose_test::batchComplete)npc_pose_test::batchComplete(batch,completed);}
inline uintptr_t NpcPoseAnimationBegin(uintptr_t){return 1;}
inline void NpcPoseAnimationEnd(uintptr_t,uintptr_t animator){if(npc_pose_test::animationComplete)npc_pose_test::animationComplete(animator);}
inline void NpcPoseAnimationComplete(uintptr_t animator){if(npc_pose_test::animationComplete)npc_pose_test::animationComplete(animator);}
inline uintptr_t NpcPoseProcessArray(uintptr_t,uintptr_t array,uintptr_t){return array;}
}
