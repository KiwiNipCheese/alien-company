#pragma once
#include "game/alien_replica_owner.h"
#include <cmath>
#include <cstring>

namespace aimp {
// Pointer-free form of the native 0x58-byte animation description. Its four
// EntityReference pairs are re-resolved from complete authored paths locally.
struct AlienActivityDescriptor {
    bool captured=false;
    entity_path::Path references[4];
    float scalar20=0;
    // +24/+28 are asset hashes; +2C/+30/+34 are native integer
    // animation parameters. None of these five words is a native pointer.
    uint32_t keys[5]{};
    float scalars38[6]{};
    uint32_t mask=0,flags=0,extra=0;
};
inline bool AlienActivityDescriptorValid(const AlienActivityDescriptor& d){
    if(!d.captured||!std::isfinite(d.scalar20))return false;
    for(float f:d.scalars38)if(!std::isfinite(f))return false;
    for(const auto& p:d.references){if(p.count>p.Capacity||p.count==1)return false;
        if(p.count&&p.ids[0]!=1257266174u)return false;
        for(unsigned i=0;i<p.count;++i)if(!p.ids[i])return false;
        for(unsigned i=p.count;i<p.Capacity;++i)if(p.ids[i])return false;}
    return true;
}
inline bool AlienActivityDescriptorSame(const AlienActivityDescriptor& a,const AlienActivityDescriptor& b){
    if(a.captured!=b.captured||std::memcmp(&a.scalar20,&b.scalar20,4)||
       std::memcmp(a.keys,b.keys,sizeof(a.keys))||std::memcmp(a.scalars38,b.scalars38,sizeof(a.scalars38))||
       a.mask!=b.mask||a.flags!=b.flags||a.extra!=b.extra)return false;
    for(unsigned i=0;i<4;++i){const auto& x=a.references[i];const auto& y=b.references[i];
        if(x.count!=y.count||x.ids!=y.ids)return false;}return true;
}
// Called after the original2568B0 constructor, with its still-valid input.
// This observes existing authored storage only; it never triggers lazy lookup.
void AlienActivityDescriptorObserved(uintptr_t base,uintptr_t action,const void* description,uint32_t extra);
bool AlienActivityDescriptorCapture(const NpcPositionActor&,AlienActivityDescriptor&);
bool AlienActivityAnimationInstall(uintptr_t base);
bool AlienActivityAnimationApply(const AlienReplicaOwnerBinding&,uint32_t actionRevision,const AlienActivityDescriptor&);
bool AlienActivityAnimationMatches(const AlienReplicaOwnerBinding&,uint32_t actionRevision);
// Pointer-free decode of a constructor's input outside the legacy owner (the
// generic host capture, npc_native_action.cpp).
bool AlienActivityDescriptorDecode(uintptr_t base,const void* description,uint32_t extra,AlienActivityDescriptor& out);
// The same complete 2579F0 replay on a generic-path passive replica (spec+1F
// = 0, kind 1): no legacy owner binding or action journal; the pinned actor
// and the row's own constructor/destructor receipts are its identity. The
// strong reference handles are kept until the original destructor returned.
bool AlienActivityAnimationGenericApply(const NpcPositionActor&,uint32_t revision,const AlienActivityDescriptor&);
enum class AlienActivityGenericState {None,Playing,Finished,Failed};
AlienActivityGenericState AlienActivityAnimationGenericRead(const NpcPositionActor&,uint32_t revision);
// Cancel a still-playing replayed 18 through its original VT34 (16E0).
bool AlienActivityAnimationGenericCancel(const NpcPositionActor&,uint32_t revision);
// Cleanup only: an actually observed constructor and its captured completed
// token, including failed native initialization. This is not gameplay admission.
bool AlienActivityAnimationRetirementTarget(const AlienReplicaOwnerBinding&,uintptr_t& action,uint32_t& nativeRevision);
// Revocation keeps the exact actor/references until its original action18 has
// retired. The motion owner requests its normal native action transition.
void AlienActivityAnimationRetire();
bool AlienActivityAnimationBusy();
// The records alone: an action that never came to its destructor keeps running or goes with its world; up to four entity references leak.
bool AlienActivityAnimationForget();
struct AlienActivityAnimationSnapshot {
    bool available=false,active=false,retiring=false,failed=false;
    uint32_t generation=0,id=0,revision=0,applied=0;
    uint64_t captures=0,starts=0,releases=0;
    uint64_t sourceObserved=0,sourceRejected=0;
    uint32_t sourceBody=0,sourceAction=0,sourceReference=UINT32_MAX,sourceLeaf=0,sourceParent=0;
    const char* sourceReason="unobserved";
    const char* reason="idle";
};
AlienActivityAnimationSnapshot AlienActivityAnimationRead();
}
