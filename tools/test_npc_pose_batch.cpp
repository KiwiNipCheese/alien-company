// Production post-join source adapter with synthetic native memory. No retail
// instructions, rendering, game process or engine scheduling are executed.
#include <windows.h>
DWORD TestPoseClock();
#define GetTickCount TestPoseClock
#include "../src/game/npc_pose_native.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <limits>
#include <thread>
#include <vector>
#include "game/copy_pose.h"
namespace aimp {
int CopyPoseItemChannel(uintptr_t,int channel){return channel;}
void CopyPoseItem(uintptr_t,int,float*){}
}

namespace {
alignas(16) unsigned char image[0x1600000]{};
uint32_t clockMs=1000,generation=7;
bool presentationEnabled=false,pairedOwned=false,hidingOwned=false,wrongMatrix=false,nativeQuerySuccess=true;
bool wrongResolvedPose=false,replaceBeforeOperand=false;std::atomic<unsigned> nativeQueryCalls{0};
bool nestedQuery=false;unsigned weightedCalls=0;bool weightedWrongLifetime=false;
unsigned mappingCalls=0;bool mappingBad=false;
unsigned packCalls=0,bindCalls=0;bool packBad=false,bindBad=false,packChangesGeneration=false,bindChangesAsset=false;
aimp::npc_position::State presented;uint32_t presentationTick=1000;
aimp::AlienReplicaNativeSnapshot alienMotion;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t value){memcpy(reinterpret_cast<void*>(at),&value,4);}
uintptr_t bodies[8]{};
void Setup(){
    using namespace aimp;
    static_assert(sizeof(uintptr_t)==4);
    NpcPoseReset();NpcPoseResetAlien();memset(image,0,sizeof(image));clockMs=1000;generation=7;
    presentationEnabled=pairedOwned=hidingOwned=wrongMatrix=wrongResolvedPose=replaceBeforeOperand=false;
    nativeQuerySuccess=true;nestedQuery=weightedWrongLifetime=mappingBad=false;mappingCalls=0;nativeQueryCalls=weightedCalls=0;presented={};presentationTick=1000;npcPoseGameplayInstalled=true;
    packCalls=bindCalls=0;packBad=bindBad=packChangesGeneration=bindChangesAsset=false;
    alienMotion={};
    NpcPoseSetHook(P(image),true,true,true);const auto b=P(image);
    W(b+0x12F0C88,uint32_t(b+0x1000));W(b+0x1008,uint32_t(b+0x1200));
    W(b+0x1280,uint32_t(b+0x1400));W(b+0x1284,1);W(b+0x1400,uint32_t(b+0x2000));
    for(unsigned i=0;i<8;++i){
        const auto body=b+0x10000+i*0x8000,resource=body+0x5000,rig=body+0x5100,animated=body+0x5200;
        const auto skeleton=body+0x5300,pose=body+0x5400,model=body+0x5500,local=body+0x5600;
        const auto reference=body+0x5700,parents=body+0x5800,hash=body+0x5900,values=body+0x5A00,flags=body+0x5B00;
        const auto profile=body+0x4000,executor=body+0x4100,wrapper=body+0x4200,physical=body+0x4300,entry=b+0x1307A48+i*0xB0;
        bodies[i]=body;W(body,uint32_t(b+0xEF5D80));W(body+0x50,100+i);W(body+0x54,10+i);W(body+0x58,20+i);
        W(body+0x7C8,30+i);W(body+0x64,uint32_t(profile));W(profile+4,2);W(body+0x33C,6400);W(body+0x2CF0,1);
        W(body+0xF4C,1);W(body+0xB20,uint32_t(body));W(entry,uint32_t(body));W(entry+12,uint32_t(wrapper));
        W(wrapper+16,uint32_t(physical));W(physical,uint32_t(b+0x1013974));W(body+0x34D8,uint32_t(executor));
        W(executor,uint32_t(b+0xEEDF24));W(executor+12,uint32_t(body));W(executor+16,100+i);
        W(body+0x718,uint32_t(resource));W(resource+0x24,uint32_t(rig));W(body+0x61C,uint32_t(animated));
        W(animated,uint32_t(b+0x102940C));W(animated+0x1C,uint32_t(skeleton));W(body+0x63C,uint32_t(pose));
        W(rig+0x38,uint32_t(skeleton));W(rig+0x78,uint32_t(hash));W(rig+0x7C,uint32_t(values));W(rig+0x80,1);
        W(skeleton+0xC,uint32_t(parents));W(skeleton+0x10,1);W(skeleton+0x1C,1);W(skeleton+0x24,uint32_t(reference));W(skeleton+0x28,1);
        W(pose,uint32_t(skeleton));W(pose+4,uint32_t(local));W(pose+8,1);W(pose+0x10,uint32_t(model));W(pose+0x14,1);
        W(pose+0x1C,uint32_t(flags));W(pose+0x20,1);W(pose+0x28,1);W(hash,123);W(hash+4,0);W(values,0);W(flags,0);
        int16_t parent=-1;memcpy(reinterpret_cast<void*>(parents),&parent,2);bones::Trs trs;
        memcpy(reinterpret_cast<void*>(model),&trs,sizeof(trs));memcpy(reinterpret_cast<void*>(local),&trs,sizeof(trs));
        memcpy(reinterpret_cast<void*>(reference),&trs,sizeof(trs));
        auto& r=rows[i];r.actor={};r.actor.body=body;r.actor.id=100+i;r.actor.generation=generation;r.actor.entry=entry;r.actor.physical=physical;
        r.actor.path.count=1;r.actor.path.ids[0]=i+1;r.actor.health=r.actor.maxHealth=6400;
        r.allocated=r.valid=r.captureEnabled=true;r.kind=2;r.leaf=10+i;r.parent=20+i;r.link=30+i;
        r.profile=uint32_t(profile);r.executor=uint32_t(executor);r.wrapper=uint32_t(wrapper);r.animated=uint32_t(animated);r.observedAt=clockMs;
        assert(evaluated_pose::Read(b,body,r.rig,Word,Copy));r.rigKey=evaluated_pose::Key(r.rig,Copy);
        r.lease=++nextRowLease;r.workerStart=phaseReceipts[i].completed.load();phaseReceipts[i].body.store(body);
        assert(IdentityLive(r)&&SourceRigCurrent(r));
    }
}
void WorkerReturns(){for(auto body:bodies)aimp::NpcPoseAnimationComplete(body+0x3F0);}
void ParallelWorkerContention(){
    using namespace aimp;Setup();NpcPoseSourceBatch batch;NpcPoseSourceBatchBegin(bodies,8,batch);assert(batch.count==8);
    // Every original worker returned, but the bookkeeping lock is unavailable.
    // Actual receipts must survive, and source reads must wait for the join.
    AcquireSRWLockExclusive(&npcPoseLock);WorkerReturns();ReleaseSRWLockExclusive(&npcPoseLock);
    for(unsigned i=0;i<8;++i)assert(!rows[i].captured&&!rows[i].phaseVisits&&phaseReceipts[i].completed.load()>batch.actors[i].phase);
    ++clockMs;NpcPoseSourceBatchComplete(batch,clockMs);assert(!batch.count);
    for(const auto& r:rows)if(r.allocated)assert(r.captured==1&&r.batchCompleted==1&&r.capturedAt==clockMs);
}
void MissingCompletionAndLifetime(){
    using namespace aimp;Setup();NpcPoseSourceBatch batch;NpcPoseSourceBatchBegin(bodies,8,batch);
    NpcPoseSourceBatchComplete(batch,clockMs);for(unsigned i=0;i<8;++i)assert(!rows[i].captured&&rows[i].batchRejected==1);
    Setup();NpcPoseSourceBatchBegin(bodies,8,batch);WorkerReturns();Invalidate(rows[0]);
    NpcPoseSourceBatchComplete(batch,clockMs);assert(!rows[0].captured);for(unsigned i=1;i<8;++i)assert(rows[i].captured==1);
    Setup();NpcPoseSourceBatchBegin(bodies,8,batch);WorkerReturns();++generation;
    NpcPoseSourceBatchComplete(batch,clockMs);for(unsigned i=0;i<8;++i)assert(!rows[i].captured);
    Setup();NpcPoseSourceBatchBegin(bodies,8,batch);WorkerReturns();W(rows[0].rig.hashEntries,999);
    NpcPoseSourceBatchComplete(batch,clockMs);assert(!rows[0].captured&&rows[0].batchRejected==1);
}
void SchedulingFreshnessAndContention(){
    using namespace aimp;Setup();NpcPoseSourceBatch batch;W(bodies[0]+0xF4C,0);
    NpcPoseSourceBatchBegin(bodies,8,batch);assert(batch.count==7);WorkerReturns();NpcPoseSourceBatchComplete(batch,clockMs);assert(!rows[0].captured);
    Setup();const uintptr_t duplicates[]={bodies[0],bodies[0],bodies[1]};NpcPoseSourceBatchBegin(duplicates,3,batch);assert(batch.count==1&&batch.actors[0].body==bodies[1]);
    Setup();NpcPoseSourceBatchBegin(bodies,8,batch);WorkerReturns();const auto completed=clockMs;clockMs+=251;
    for(auto& r:rows)r.observedAt=clockMs;NpcPoseSourceBatchComplete(batch,completed);for(unsigned i=0;i<8;++i)assert(!rows[i].captured);
    Setup();AcquireSRWLockExclusive(&npcPoseLock);NpcPoseSourceBatchBegin(bodies,8,batch);assert(!batch.count);ReleaseSRWLockExclusive(&npcPoseLock);
    NpcPoseSourceBatchBegin(bodies,8,batch);WorkerReturns();AcquireSRWLockExclusive(&npcPoseLock);
    NpcPoseSourceBatchComplete(batch,clockMs);assert(!batch.count);ReleaseSRWLockExclusive(&npcPoseLock);
    for(unsigned i=0;i<8;++i)assert(!rows[i].captured); // Busy publication never retries old results.
}
uint8_t __fastcall NativeQueryDouble(void* object,void*,int bone,int,float* out){
    using namespace aimp;++nativeQueryCalls;const auto animator=P(object),body=animator-0x3F0;
    const auto pose=Word(body+0x63C),model=Word(pose+0x10);
    if(nestedQuery){nestedQuery=false;alignas(16) float inner[16]{};
        RunBoneQuery(object,bone,7,inner,P(image)+QueryCallers[7]);assert(inner[12]==0);}
    if(replaceBeforeOperand)W(body+0x50,999);
    const auto input=BoneOperand(animator,wrongResolvedPose?pose+4:pose,model+bone*sizeof(bones::Trs));
    bones::Trs t,root;assert(Copy(input,&t,sizeof(t))&&Copy(animator+0x270,&root,sizeof(root)));
    float position[3]{},rotation[4]{};bones::Rotate(root.q,t.t,position);bones::Mul(root.q,t.q,rotation);memset(out,0,64);
    for(unsigned axis=0;axis<3;++axis){float basis[3]{},rotated[3]{};basis[axis]=root.s[axis]*t.s[axis];
        bones::Rotate(rotation,basis,rotated);memcpy(out+axis*4,rotated,12);}
    for(unsigned j=0;j<3;++j)out[12+j]=position[j]+root.t[j];out[15]=1;
    if(wrongMatrix)out[12]+=1;
    return nativeQuerySuccess?1:0;
}
void __fastcall WeightedDouble(void* object,void*,const aimp::bones::Trs* input,unsigned count){
    using namespace aimp;++weightedCalls;const auto component=P(object),matrices=Word(component+0x100);
    for(unsigned i=0;i<count;++i){float matrix[16]{};matrix[0]=matrix[5]=matrix[10]=matrix[15]=1;
        memcpy(matrix+12,input[i].t,12);memcpy(reinterpret_cast<void*>(matrices+i*64),matrix,64);}
    if(weightedWrongLifetime)W(component+0xC8,999);
}
void SetupQuery(){
    using namespace aimp;Setup();presentationEnabled=true;
    originalBoneQuery=reinterpret_cast<BoneQueryFn>(&NativeQueryDouble);
    originalWeightedPose=reinterpret_cast<WeightedPoseFn>(&WeightedDouble);
    for(unsigned i=0;i<8;++i){auto& r=rows[i];r.captureEnabled=false;r.actor.path.count=2;
        r.actor.path.ids[0]=0x4AF05BFE;r.actor.path.ids[1]=i+1;
        bones::Trs root;memcpy(reinterpret_cast<void*>(r.actor.body+0x3F0+0x270),&root,sizeof(root));
        npc_snapshot::Frame f;f.binding={11,6,npc_pose_wire::PathKey(r.actor.path),2,r.rigKey,1,npc_position::Manifest};
        f.hostTick=1000;f.maxHealth=f.presentation.health=6400;f.presentation.bones.count=1;f.presentation.bones.sequence=9;
        f.presentation.bones.hash[0]=123;f.presentation.bones.model[0].t[0]=1;f.presentation.bones.model[0].t[1]=2;f.presentation.bones.model[0].t[2]=3;
        assert(NpcPoseSubmit(r.actor,f,clockMs));
    }
    presented.epoch={11,22,6,7};presented.incarnation=1;presented.sequence=5;presented.health=6400;presented.yawValid=true;
}
void QueryConsumerReadback(){
    using namespace aimp;SetupQuery();
    for(unsigned actor=0;actor<8;++actor){auto& r=rows[actor];const auto animator=r.actor.body+0x3F0;
        for(unsigned c=0;c<7;++c){auto* out=reinterpret_cast<float*>(animator+QueryDestinations[c]);
            assert(RunBoneQuery(reinterpret_cast<void*>(animator),0,7,out,P(image)+QueryCallers[c]));
            assert(out[12]==1&&out[13]==2&&out[14]==3);
        }
        alignas(16) float sight[16]{};assert(RunBoneQuery(reinterpret_cast<void*>(animator),0,7,sight,P(image)+QueryCallers[7]));
        assert(r.queryVisits==8&&r.queryApplied==8&&r.queryVerified==8&&r.queryMask==255&&r.querySequence==9);
        assert(NpcPoseGameplayReady(r.actor,r.binding));
        assert(Word(r.rig.model)==0); // Native hkaPose model translation was never changed.
    }
    assert(nativeQueryCalls==64);
}
void ReplicaItemGoesWithTheDrawnPose(){
    using namespace aimp;
    const auto item=[](Row& r,float* out){out[12]=out[13]=out[14]=-7;ReplicaItem(reinterpret_cast<void*>(r.actor.body+0x3F0),0,out);return out[12];};
    alignas(16) float out[16]{};
    SetupQuery();{auto& r=rows[0];
        assert(item(r,out)==1&&out[13]==2&&out[14]==3&&r.itemVisits==1&&r.itemApplied==1);
        assert(!r.queryVisits&&!r.queryMask&&!r.queryAt);                  // no receipt of the gameplay queries
        assert(r.itemOff>12&&r.itemOffPeak==r.itemOff&&!boneQueryScope);
        W(r.actor.body+0x2CF0,5);assert(item(r,out)==1&&r.itemApplied==2);  // a scripted scene: drawn with the host's pose all the same
        nativeQuerySuccess=false;assert(item(r,out)==-7);nativeQuerySuccess=true;
        hidingOwned=true;assert(item(r,out)==-7&&r.itemApplied==3);}        // its own pose is drawn: the engine's answer stays
    SetupQuery();rows[0].captureEnabled=true;assert(item(rows[0],out)==-7&&!rows[0].itemVisits);   // the host's own character
    SetupQuery();presentationEnabled=false;assert(item(rows[0],out)==-7&&!rows[0].itemApplied);
}
void AlienTypedRequestGameplayQuery(){
    using namespace aimp;
    // A legacy-channel Alien row ([net] alien_legacy_channel); a generic-path Alien is an ordinary row.
    const auto prepare=[](uint8_t type){SetupQuery();auto& r=rows[0];r.kind=1;r.legacyAlien=true;r.binding.templateKey=1;
        W(r.profile+4,1);W(r.actor.body+0x2CF0,5);
        alienMotion.bound=true;alienMotion.binding={33,44,presented.epoch,1,r.actor};
        alienMotion.activityReadbackValid=alienMotion.activityValid=alienMotion.nativeIncarnationValid=true;
        alienMotion.typedRequestOwned=alienMotion.nativeTargetMatches=true;alienMotion.sourceMode=alienMotion.nativeMode=5;
        auto& source=alienMotion.activity;source.sourceMs=clockMs;source.actionType=type;source.actionRevision=9;
        source.hiddenBody=source.hiddenMode=true;source.target[0]=4;source.speedIndex=type==76?2:0;
        alienMotion.nativeActivity=source;alienMotion.nativeActivity.actionRevision=41;
    };
    const auto query=[](){auto& r=rows[0];const auto animator=r.actor.body+0x3F0;
        const auto before=nativeQueryCalls.load();
        assert(RunBoneQuery(reinterpret_cast<void*>(animator),0,7,reinterpret_cast<float*>(animator+0xD0),P(image)+QueryCallers[0]));
        assert(nativeQueryCalls==before+1);
    };
    for(const uint8_t type:{uint8_t(75),uint8_t(76)}){prepare(type);query();const auto& r=rows[0];
        assert(r.queryVerified==1&&r.mandatorySequence==9&&NpcPoseGameplayReady(r.actor,r.binding));}
    for(unsigned fault=0;fault<25;++fault){prepare(76);auto& r=rows[0];switch(fault){
        case 0:alienMotion.typedRequestOwned=false;break;
        case 1:alienMotion.nativeIncarnationValid=false;break;
        case 2:alienMotion.activityValid=false;break;
        case 3:alienMotion.activityReadbackValid=false;break;
        case 4:alienMotion.nativeTargetMatches=false;break;
        case 5:alienMotion.sourceMode=2;break;
        case 6:alienMotion.nativeMode=2;break;
        case 7:alienMotion.activity.actionRevision=0;break;
        case 8:alienMotion.nativeActivity.actionRevision=0;break;
        case 9:alienMotion.nativeActivity.actionType=75;break;
        case 10:alienMotion.activity.hiddenBody=false;break;
        case 11:alienMotion.nativeActivity.hiddenMode=false;break;
        case 12:alienMotion.nativeActivity.sourceMs=clockMs-251;break;
        case 13:++alienMotion.binding.actor.id;break;
        case 14:++alienMotion.binding.actor.entry;break;
        case 15:++alienMotion.binding.actor.physical;break;
        case 16:++alienMotion.binding.actor.path.ids[1];break;
        case 17:++alienMotion.binding.actor.generation;break;
        case 18:++alienMotion.binding.epoch.hostNonce;break;
        case 19:++alienMotion.binding.epoch.hostGeneration;break;
        case 20:++alienMotion.binding.epoch.clientGeneration;break;
        case 21:++alienMotion.binding.incarnation;break;
        case 22:alienMotion.traversalOwned=true;break;
        case 23:alienMotion.failed=true;break;
        case 24:r.kind=2;r.legacyAlien=false;r.binding.templateKey=2;W(r.profile+4,2);break; // a generic row never gets the legacy mode-5 extension
    }
        query();assert(!r.queryVerified&&!r.mandatoryAt&&!NpcPoseGameplayReady(r.actor,r.binding));
    }
}
void QueryRejectsUnprovedOutput(){
    using namespace aimp;SetupQuery();const auto animator=rows[0].actor.body+0x3F0;
    auto* out=reinterpret_cast<float*>(animator+QueryDestinations[0]);
    const auto call=[&](int channel=7,uintptr_t caller=0){return RunBoneQuery(reinterpret_cast<void*>(animator),0,channel,out,caller?caller:P(image)+QueryCallers[0]);};
    call(6);call(7,P(image)+0x1234);wrongResolvedPose=true;call();wrongResolvedPose=false;
    assert(!rows[0].queryApplied&&!rows[0].queryVerified&&nativeQueryCalls==3);
    pairedOwned=true;call();pairedOwned=false;hidingOwned=true;call();hidingOwned=false;
    ++generation;call();--generation;replaceBeforeOperand=true;call();replaceBeforeOperand=false;W(rows[0].actor.body+0x50,100);
    assert(!rows[0].queryApplied);
    const auto rejected=rows[0].queryRejected;
    wrongMatrix=true;call();assert(rows[0].queryApplied==1&&!rows[0].queryVerified&&rows[0].queryRejected==rejected+1);
    wrongMatrix=false;nativeQuerySuccess=false;call();assert(rows[0].queryApplied==2&&!rows[0].queryVerified&&rows[0].queryRejected==rejected+2);
    nativeQuerySuccess=true;clockMs+=251;rows[0].observedAt=clockMs;call();assert(rows[0].queryApplied==2);
    SetupQuery();call();assert(rows[0].queryVerified==1);NpcPoseRemove(rows[0].actor.path);call();assert(!rows[0].queryAt&&!rows[0].queryMask);
}
void QueryRootNestedAndMandatory(){
    using namespace aimp;SetupQuery();auto& r=rows[0];const auto animator=r.actor.body+0x3F0;
    bones::Trs root;root.t[0]=10;root.t[1]=20;root.t[2]=30;root.q[1]=std::sqrt(.5f);root.q[3]=std::sqrt(.5f);
    root.s[0]=2;root.s[1]=3;root.s[2]=4;memcpy(reinterpret_cast<void*>(animator+0x270),&root,sizeof(root));
    auto* out=reinterpret_cast<float*>(animator+QueryDestinations[0]);
    RunBoneQuery(reinterpret_cast<void*>(animator),0,7,out,P(image)+QueryCallers[0]);
    assert(r.queryVerified==1&&std::fabs(out[12]-13)<.001f&&std::fabs(out[13]-22)<.001f&&std::fabs(out[14]-29)<.001f);
    assert(std::fabs(out[0])<.001f&&std::fabs(out[2]+2)<.001f&&std::fabs(out[5]-3)<.001f&&
        std::fabs(out[8]-4)<.001f&&std::fabs(out[10])<.001f);
    // Optional sight at a newer presentation time must not erase or renew the
    // last mandatory bone0 receipt, even though its diagnostic mask changes.
    const auto mandatory=r.mandatoryAt;clockMs+=10;presentationTick+=10;alignas(16) float sight[16]{};
    RunBoneQuery(reinterpret_cast<void*>(animator),0,7,sight,P(image)+QueryCallers[7]);
    assert(r.queryMask==128&&r.mandatoryAt==mandatory&&NpcPoseGameplayReady(r.actor,r.binding));
    clockMs+=241;r.observedAt=clockMs;r.samples[r.first].receivedAt=clockMs;
    assert(!NpcPoseGameplayReady(r.actor,r.binding));
    SetupQuery();nestedQuery=true;RunBoneQuery(reinterpret_cast<void*>(animator),0,7,out,P(image)+QueryCallers[0]);
    assert(nativeQueryCalls==2&&rows[0].queryVerified==1&&out[12]==1);
}
void WeightedConsumerReceipt(){
    using namespace aimp;SetupQuery();auto& r=rows[0];const auto component=r.actor.body+0x5C00,matrices=r.actor.body+0x6000;
    r.link=uint32_t(component);W(r.actor.body+0x7C8,uint32_t(component));
    W(component+0x11C,0x400);W(component+0xC8,uint32_t(component+0x180));W(component+0x100,uint32_t(matrices));
    W(component+0xE8,uint32_t(component+0x200));W(component+0xF0,1);
    const auto call=[&](uintptr_t caller){RunWeightedPose(reinterpret_cast<void*>(component),reinterpret_cast<const bones::Trs*>(r.rig.model),1,caller);};
    call(P(image)+0x2A51DD);assert(weightedCalls==1&&r.weightedApplied==1&&r.weightedReadbacks==1&&r.weightedSequence==9);
    assert(reinterpret_cast<float*>(matrices)[12]==1&&Word(r.rig.model)==0);
    call(P(image)+0x2AC799);assert(weightedCalls==2&&r.weightedApplied==1&&reinterpret_cast<float*>(matrices)[12]==0);
    weightedWrongLifetime=true;call(P(image)+0x2A51DD);assert(r.weightedApplied==2&&r.weightedReadbacks==1&&r.weightedRejected==1&&!r.weightedAt);
}
void ParallelReceiverWorkers(){
    using namespace aimp;SetupQuery();
    HANDLE entered=CreateEventW(nullptr,TRUE,FALSE,nullptr),go=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    assert(entered&&go);std::atomic<unsigned> count{0};std::vector<std::thread> workers;
    // The global storage lock deliberately remains unavailable throughout all
    // original worker bodies. Independent admitted workers must still consume
    // and read back every mandatory cache; source publication remains separate.
    AcquireSRWLockExclusive(&npcPoseLock);
    for(unsigned i=0;i<8;++i)workers.emplace_back([&,i]{
        auto& r=rows[i];const auto animator=r.actor.body+0x3F0;const auto token=NpcPoseAnimationBegin(animator);
        assert(AnimationCurrent()&&AnimationCurrent()->active);
        if(count.fetch_add(1)+1==8)SetEvent(entered);
        assert(WaitForSingleObject(go,10000)==WAIT_OBJECT_0);
        RunBoneQuery(reinterpret_cast<void*>(animator),0,7,reinterpret_cast<float*>(animator+0xD0),P(image)+QueryCallers[0]);
        NpcPoseAnimationEnd(token,animator);
    });
    assert(WaitForSingleObject(entered,10000)==WAIT_OBJECT_0);
    assert(!TryAcquireSRWLockExclusive(&npcPoseQueryFence)); // All real worker lifetimes remain pinned.
    SetEvent(go);for(auto& worker:workers)worker.join();ReleaseSRWLockExclusive(&npcPoseLock);
    CloseHandle(go);CloseHandle(entered);
    assert(nativeQueryCalls==8);
    for(unsigned i=0;i<8;++i){const auto& r=rows[i];assert(r.queryVerified==1&&r.mandatorySequence==9&&r.prepared==1);
        assert(NpcPoseGameplayReady(r.actor,r.binding));}
    assert(NpcPoseJson().find("\"gameplayReady\":true")!=std::string::npos);
}
void __cdecl MapDouble(void*,const aimp::bones::Trs* input,const aimp::bones::Trs*,aimp::bones::Trs* out,int mode){
    assert(mode==2);++mappingCalls;*out=*input;out->t[0]+=10;
    if(mappingBad)out->q[0]=std::numeric_limits<float>::quiet_NaN();
}
uintptr_t SetupVisual(bool mapped=true){
    using namespace aimp;SetupQuery();auto& r=rows[0];const auto body=r.actor.body,animator=body+0x3F0,holder=Word(animator+0x328);
    W(animator+0x3CD,1);
    W(holder+0x1C,uint32_t(body+0x6200));W(body+0x6238,uint32_t(body+0x6300));
    W(body+0x631C,1);W(body+0x6324,uint32_t(r.rig.reference));
    if(mapped){W(holder+0x4C,uint32_t(body+0x6500));W(body+0x6538,123);W(Word(holder+0x24)+0x20,123);W(body+0x65A0,uint32_t(body+0x6400));}
    for(unsigned i=0;i<6;++i){const auto component=body+0x6800+i*0x200;
        W(animator+0x3E4+i*12,uint32_t(component));W(component+0x11C,0x400);W(component+0xC8,uint32_t(component+0x180));
        W(component+0x100,uint32_t(body+0x7400+i*64));W(component+0xE8,uint32_t(body+0x7600+i*64));W(component+0xF0,1);}
    originalMapPose=&MapDouble;return animator;
}
void VisualConsumerReadback(){
    using namespace aimp;const auto animator=SetupVisual();auto& r=rows[0];alignas(16) bones::Trs mapped;
    assert(NpcPoseProcessArray(r.rig.pose,r.rig.pose+0x10,P(image)+0x2A5298)==r.rig.pose+0x10); // No worker, no input lease.
    const auto token=NpcPoseAnimationBegin(animator);
    const auto array=NpcPoseProcessArray(r.rig.pose,r.rig.pose+0x10,P(image)+0x2A5298);
    assert(array==P(output[1].array)&&r.renderSubmitted==1&&!r.applied&&!r.visualReadbacks);
    auto* w=AnimationCurrent();assert(w&&w->mapper);
    RunMapPose(reinterpret_cast<void*>(w->mapper),output[1].values,reinterpret_cast<const bones::Trs*>(w->reference),&mapped,2,P(image)+0x2A531F);
    assert(w->mapped&&mappingCalls==1&&r.mappingReadbacks==1&&!r.applied);
    // Native nested work cannot borrow or overwrite the outer scoped array.
    const auto nested=NpcPoseAnimationBegin(animator);
    assert(NpcPoseProcessArray(r.rig.pose,r.rig.pose+0x10,P(image)+0x2A5298)==r.rig.pose+0x10);
    NpcPoseAnimationEnd(nested,animator);assert(AnimationCurrent()==w&&output[1].values[0].t[0]==1);
    for(unsigned i=0;i<6;++i){const auto component=Word(animator+0x3E4+i*12);
        RunWeightedPose(reinterpret_cast<void*>(component),i==3?output[1].values:&mapped,1,P(image)+0x2A536F);
        assert(reinterpret_cast<float*>(Word(component+0x100))[12]==(i==3?1:11));}
    assert(r.visualReadbacks==6&&r.visualMask==63&&!r.applied&&!r.weightedReadbacks&&r.visualHash);
    for(unsigned i=0;i<6;++i)assert(r.skin[i].serial&&r.skin[i].sequence==9&&!r.skin[i].uploaded);
    assert(Word(r.rig.model)==0);NpcPoseAnimationEnd(token,animator);
    // No receipt survives an incarnation change even if a new source reuses
    // the same pose sequence. The lifetime cannot borrow its old mandatory bit.
    npc_snapshot::Frame f;f.binding=r.binding;++f.binding.incarnation;f.hostTick=1001;f.maxHealth=f.presentation.health=6400;
    f.presentation.bones=r.samples[r.first].frame.bones;assert(NpcPoseSubmit(r.actor,f,clockMs));
    assert(!r.lastAppliedAt&&!r.mandatoryAt&&!r.visualMask&&!NpcPoseGameplayReady(r.actor,f.binding));
}
void __fastcall PackDouble(void*,void*,unsigned count,float* out,const float* in){
    ++packCalls;
    for(unsigned b=0;b<count;++b)for(unsigned c=0;c<3;++c)for(unsigned k=0;k<4;++k)
        memcpy(out+b*12+c*4+k,in+b*16+k*4+c,4);
    if(packBad)out[0]+=1;
    if(packChangesGeneration)++generation;
}
void __fastcall BindDouble(void* object,void*,uint32_t offset,unsigned count){
    ++bindCalls;const auto geometry=P(object);
    if(aimp::Word(geometry+0x34)&0x200000){W(geometry+0xC4,aimp::Word(geometry+0xC0));W(geometry+0xC0,offset);W(geometry+0xC8,bindBad?count+1:count);}
    if(bindChangesAsset)W(geometry+0x38,aimp::Word(geometry+0x38)+4);
}
uintptr_t SetupGraphics(){
    using namespace aimp;SetupQuery();auto& r=rows[0];const auto component=r.actor.body+0x5C00,animator=r.actor.body+0x3F0;
    r.link=uint32_t(component);W(r.actor.body+0x7C8,uint32_t(component));W(animator+0x3D4,1);W(animator+0x3D8,uint32_t(component));
    W(component+0x11C,0x400);W(component+0xC8,uint32_t(component+0x180));W(component+0x100,uint32_t(r.actor.body+0x6000));
    W(component+0xE8,uint32_t(component+0x200));W(component+0xF0,1);W(component+0xF8,1);
    W(component+0x10C,uint32_t(r.actor.body+0x6300));W(component+0x180+0x54,1);
    const auto geometry=r.actor.body+0x6500;W(r.actor.body+0x6300,uint32_t(geometry));W(geometry+0x34,0x200000);
    W(geometry+0x38,uint32_t(r.actor.body+0x6700));W(r.actor.body+0x6700,uint32_t(r.actor.body+0x6800));
    const auto queue=P(image)+0x15CD080;W(queue,Word(component+0x100));W(queue+4,1);W(queue+8,uint32_t(component+0xE0));W(queue+0x3000,1);
    W(P(image)+0x15D021C,uint32_t(r.actor.body+0x7000));W(P(image)+0x15D0210,4096);W(P(image)+0x15D0204,64);
    originalSkinPack=reinterpret_cast<SkinPackFn>(&PackDouble);originalSkinBind=reinterpret_cast<SkinBindFn>(&BindDouble);
    RunWeightedPose(reinterpret_cast<void*>(component),reinterpret_cast<const bones::Trs*>(r.rig.model),1,P(image)+0x2A51DD);
    assert(r.singleModelSubmitted==1&&r.singleModelReadbacks==1&&r.skin[6].serial&&!r.applied);
    return component;
}
void PackGraphics(uintptr_t component,uintptr_t caller=0){
    using namespace aimp;const auto staging=Word(P(image)+0x15D021C);
    RunSkinPack(reinterpret_cast<void*>(P(image)+0x15CD080),1,reinterpret_cast<float*>(staging+16),
        reinterpret_cast<const float*>(Word(component+0x100)),caller?caller:P(image)+0x5F70EE);
    W(component+0xE0,16); // Exact parent5F70F1 writes this AFTER native pack returns.
}
void BindGraphics(uintptr_t component){
    using namespace aimp;const auto geometry=Word(Word(component+0x10C));
    RunSkinBind(reinterpret_cast<void*>(geometry),16,1,P(image)+0x293BC3);
}
void GraphicsConsumerReceipts(){
    using namespace aimp;const auto component=SetupGraphics();auto& r=rows[0];
    PackGraphics(component);assert(packCalls==1&&r.graphicsUploaded==1&&r.skin[6].uploaded&&!r.applied);
    BindGraphics(component);assert(bindCalls==1&&r.graphicsBound==1&&r.applied==1&&r.graphicsSequence==9&&r.graphicsKind==1);
    assert(r.graphicsCount==1&&r.graphicsHash&&r.lastRenderApplied&&r.graphicsAt==clockMs);
    assert(NpcPoseJson().find("\"graphicsBound\":1")!=std::string::npos);
    assert(NpcPoseJson().find("\"observedTimeMs\":"+std::to_string(clockMs))!=std::string::npos);
    const auto old=r.graphicsUploaded;W(component+0x100,Word(component+0x100)+64);
    PackGraphics(component);assert(packCalls==2&&r.graphicsUploaded==old); // Replaced destination cannot inherit the receipt.
    NpcPoseRemove(r.actor.path);assert(!r.skin[6].serial&&!r.graphicsAt&&!r.lastAppliedAt);
}
void GraphicsRejectsAndBounds(){
    using namespace aimp;auto component=SetupGraphics();auto& r=rows[0];
    PackGraphics(component,P(image)+0x5F70EF);BindGraphics(component);assert(packCalls==1&&bindCalls==1&&!r.applied&&!r.graphicsUploaded);
    component=SetupGraphics();W(P(image)+0x15CD080+8,uint32_t(component+0xE4));PackGraphics(component);
    assert(packCalls==1&&!r.graphicsUploaded&&r.graphicsRejectStage==2);
    component=SetupGraphics();W(P(image)+0x15D0210,64);PackGraphics(component);
    assert(packCalls==1&&!r.graphicsUploaded&&r.graphicsRejectStage==3); // Native rejects end==capacity, not just end>capacity.
    component=SetupGraphics();reinterpret_cast<float*>(Word(component+0x100))[12]+=1;PackGraphics(component);
    assert(packCalls==1&&!r.graphicsUploaded&&r.graphicsRejectStage==3);
    component=SetupGraphics();packBad=true;PackGraphics(component);assert(packCalls==1&&!r.graphicsUploaded&&r.graphicsRejectStage==4);
    component=SetupGraphics();packChangesGeneration=true;PackGraphics(component);assert(packCalls==1&&!r.graphicsUploaded&&r.graphicsRejectStage==4);
    component=SetupGraphics();clockMs+=251;r.observedAt=clockMs;r.samples[r.first].receivedAt=clockMs;PackGraphics(component);
    assert(packCalls==1&&!r.graphicsUploaded&&r.graphicsRejectStage==1); // Fresh packet clock does not revive old native matrices.
    component=SetupGraphics();PackGraphics(component);reinterpret_cast<float*>(Word(P(image)+0x15D021C)+16)[0]+=1;
    BindGraphics(component);assert(bindCalls==1&&!r.applied&&r.graphicsRejectStage==6);
    component=SetupGraphics();PackGraphics(component);bindBad=true;BindGraphics(component);
    assert(bindCalls==1&&!r.applied&&r.graphicsRejectStage==7);
    component=SetupGraphics();PackGraphics(component);bindChangesAsset=true;BindGraphics(component);
    assert(bindCalls==1&&!r.applied&&r.graphicsRejectStage==7);
    component=SetupGraphics();PackGraphics(component);clockMs+=251;r.observedAt=clockMs;r.samples[r.first].receivedAt=clockMs;
    BindGraphics(component);assert(bindCalls==1&&!r.applied&&r.graphicsRejectStage==5);
    component=SetupGraphics();PackGraphics(component);W(P(image)+0x15D0204,0);BindGraphics(component);
    assert(bindCalls==1&&!r.applied&&r.graphicsRejectStage==6);
    // Another native model reuses exactly the same staging range and bytes.
    // CRC equality alone must not let the old actor keep that upload lease.
    component=SetupGraphics();PackGraphics(component);const auto source=r.actor.body+0x6900;
    memcpy(reinterpret_cast<void*>(source),reinterpret_cast<const void*>(Word(component+0x100)),64);
    RunSkinPack(reinterpret_cast<void*>(P(image)+0x15CD080),1,reinterpret_cast<float*>(Word(P(image)+0x15D021C)+16),
        reinterpret_cast<const float*>(source),P(image)+0x5F70EE);
    BindGraphics(component);assert(packCalls==2&&bindCalls==1&&!r.skin[6].uploaded&&!r.applied&&r.graphicsRejectStage==5);
}
void VisualRejectsAndRevocation(){
    using namespace aimp;auto animator=SetupVisual();auto& r=rows[0];alignas(16) bones::Trs mapped;
    auto token=NpcPoseAnimationBegin(animator);NpcPoseProcessArray(r.rig.pose,r.rig.pose+0x10,P(image)+0x2A5298);auto* w=AnimationCurrent();
    mappingBad=true;RunMapPose(reinterpret_cast<void*>(w->mapper),output[1].values,reinterpret_cast<const bones::Trs*>(w->reference),&mapped,2,P(image)+0x2A531F);
    assert(!w->mapped&&r.mappingRejected==1&&!r.applied);mappingBad=false;
    RunMapPose(reinterpret_cast<void*>(w->mapper),output[1].values,reinterpret_cast<const bones::Trs*>(w->reference),&mapped,2,P(image)+0x2A531F);
    const auto component=Word(animator+0x3E4);weightedWrongLifetime=true;
    RunWeightedPose(reinterpret_cast<void*>(component),&mapped,1,P(image)+0x2A536F);
    assert(r.visualRejected==1&&!r.applied&&!r.lastRenderApplied);NpcPoseAnimationEnd(token,animator);
    animator=SetupVisual(false);token=NpcPoseAnimationBegin(animator);
    NpcPoseProcessArray(r.rig.pose,r.rig.pose+0x10,P(image)+0x2A5298);assert(!AnimationCurrent()->mapper);
    RunWeightedPose(reinterpret_cast<void*>(Word(animator+0x3E4)),output[1].values,1,P(image)+0x2A536F);
    assert(r.visualReadbacks==1&&!r.mappingReadbacks);
    HANDLE begun=CreateEventW(nullptr,TRUE,FALSE,nullptr),finished=CreateEventW(nullptr,TRUE,FALSE,nullptr);
    const auto path=r.actor.path;
    std::thread retire([&]{SetEvent(begun);NpcPoseRemove(path);SetEvent(finished);});
    assert(WaitForSingleObject(begun,10000)==WAIT_OBJECT_0&&WaitForSingleObject(finished,20)==WAIT_TIMEOUT);
    NpcPoseAnimationEnd(token,animator);assert(WaitForSingleObject(finished,10000)==WAIT_OBJECT_0);retire.join();
    CloseHandle(begun);CloseHandle(finished);assert(!r.admitted&&!r.lastAppliedAt);
    // Native no-mapper path must not expose an undersized source to a larger
    // destination count. It retains the original native input instead.
    animator=SetupVisual(false);W(r.actor.body+0x631C,2);token=NpcPoseAnimationBegin(animator);
    assert(NpcPoseProcessArray(r.rig.pose,r.rig.pose+0x10,P(image)+0x2A5298)==r.rig.pose+0x10);
    NpcPoseAnimationEnd(token,animator);
}
// The pose codec's rig is the pinned actor's own, re-keyed on every read.
void RigForCodec(){
    using namespace aimp;SetupQuery();auto& r=rows[0];pose_codec::Rig rig;
    assert(NpcPoseRig(r.actor,rig)&&rig.key==r.rigKey&&rig.count==1&&rig.hashes[0]==123&&rig.parents[0]==-1&&rig.bits[0]==11);
    auto other=r.actor;++other.id;assert(!NpcPoseRig(other,rig)&&!rig.key&&!rig.count);
    // Native reference data that no longer matches the pinned key never feeds a decoder.
    const float moved=.5f;memcpy(reinterpret_cast<void*>(r.rig.reference),&moved,4);assert(!NpcPoseRig(r.actor,rig)&&!rig.key);
}
// A declared host cadence (ANP2 period) widens the received-pose windows: one
// lost pose tolerated at any period. Without one, exactly the 20 Hz windows.
void DeclaredCadenceWindows(){
    using namespace aimp;
    const auto submit=[](Row& r,uint32_t tick,uint32_t sequence,uint32_t period,float x){
        npc_snapshot::Frame f;f.binding=r.binding;f.hostTick=tick;f.maxHealth=f.presentation.health=6400;
        f.presentation.bones.count=1;f.presentation.bones.sequence=sequence;f.presentation.bones.hash[0]=123;
        f.presentation.bones.model[0].t[0]=x;f.presentation.bones.model[0].t[1]=2;f.presentation.bones.model[0].t[2]=3;
        return NpcPoseSubmit(r.actor,f,clockMs,period);};
    const auto query=[](Row& r){const auto animator=r.actor.body+0x3F0;auto* out=reinterpret_cast<float*>(animator+QueryDestinations[0]);
        const auto verified=r.queryVerified;RunBoneQuery(reinterpret_cast<void*>(animator),0,7,out,P(image)+QueryCallers[0]);
        return r.queryVerified==verified+1?out[12]:-1.f;};
    const auto advance=[](Row& r,uint32_t ms){clockMs+=ms;presentationTick+=ms;r.observedAt=clockMs;};
    for(uint32_t period:{0u,400u}){
        SetupQuery();auto& r=rows[0];assert(submit(r,1001,10,period,1));
        assert(!submit(r,1002,11,1001,1)); // a promise beyond 1 s is refused
        // 150 ms past the newest pose: a 20 Hz stream holds at most 100 ms.
        advance(r,150);assert((query(r)==1.f)==(period!=0));
        // 600 ms without a pose: stale at 20 Hz, held under a 400 ms promise (850 ms window, 750 ms hold).
        advance(r,450);assert((query(r)==1.f)==(period!=0));
        if(period){assert(NpcPoseGameplayReady(r.actor,r.binding));advance(r,251);
            assert(query(r)==-1.f&&!NpcPoseGameplayReady(r.actor,r.binding));} // past 850 ms: native again
    }
    // Interpolation across a 400 ms gap needs the sender's declared period.
    for(uint32_t period:{0u,400u}){
        SetupQuery();auto& r=rows[0];assert(submit(r,1001,10,period,1));clockMs+=400;r.observedAt=clockMs;
        assert(submit(r,1401,11,period,5));presentationTick=1201;
        const auto x=query(r);assert(period?std::fabs(x-3)<.01f:x==-1.f);
    }
}

// [net] npc_pose_hold_ms: a hitch of the stream leaves the last picture standing instead of the neutral stance.
void LatePoseIsHeld(){
    using namespace aimp;
    const auto advance=[](Row& r,uint32_t ms){clockMs+=ms;r.observedAt=clockMs;};
    for(uint32_t hold:{0u,1000u}){
        SetupQuery();NpcPoseSetHold(hold);auto& r=rows[0];Output out;Composition made;
        assert(Compose(r,out,clockMs,made));
        presentationEnabled=false;advance(r,400);assert(Compose(r,out,clockMs,made)==(hold!=0));        // no place and no pose for 400 ms
        const auto health=Word(r.actor.body+0x33C);W(r.actor.body+0x33C,health&0xffff0000u);
        assert(!Compose(r,out,clockMs,made));W(r.actor.body+0x33C,health);                              // a dead one lies by itself
        pairedOwned=true;assert(!Compose(r,out,clockMs,made));pairedOwned=false;                         // a grab has its own animation
        advance(r,700);assert(!Compose(r,out,clockMs,made));                                            // 1.1 s: not late, gone
        // After a hitch its body is 1.7 m behind: drawn at the host's place for a second, on the same floor only. Without a hitch before it: not.
        SetupQuery();auto place=presented;presented.root[0]+=1.7f;assert(!Compose(r,out,clockMs,made));presented=place;
        assert(Compose(r,out,clockMs,made));advance(r,200);presented.root[0]+=1.7f;assert(Compose(r,out,clockMs,made)==(hold!=0));
        presented.root[1]+=1.f;assert(!Compose(r,out,clockMs,made));presented=place;
        SetupQuery();clockMs+=300;assert(Compose(r,out,clockMs,made)==(hold!=0));                         // a stall of this PC: not looked at for 300 ms
        presentationEnabled=true;NpcPoseSetHold(0);
    }
}

}
DWORD TestPoseClock(){return clockMs;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return generation;}
bool AlienReplicaOwnerCapture(NpcPositionActor&){return false;}
bool NpcReplicaNativePresentation(const NpcPositionActor& actor,npc_position::State& out,uint32_t& tick){
    out=presented;out.path=actor.path;tick=presentationTick;return presentationEnabled;}
bool AlienReplicaNativePresentation(const NpcPositionActor& actor,npc_position::State& out,uint32_t& tick){
    out=presented;out.path=actor.path;tick=presentationTick;return presentationEnabled;}
AlienReplicaNativeSnapshot AlienReplicaNativeRead(){return alienMotion;}
bool NpcPairedNativeOwned(const NpcPositionActor&,uint64_t){return pairedOwned;}
bool PlayerHidingKillNativeOwns(const NpcPositionActor&){return hidingOwned;}
bool NpcNativeActionOwns(const NpcPositionActor&){return false;}
uintptr_t testLetGo=0;
bool NpcDeathFallShowsHost(uintptr_t body){return body==testLetGo;}
void LogWrite(const char*,const char*,...){}
unsigned testDropped=0;bool testDropDone=false;
unsigned testAgain=0;float testLift=0;
void NpcDeathFallDropped(uintptr_t,unsigned frames,bool done,unsigned again,float,float lift){testDropped=frames;testDropDone=done;testAgain=again;testLift=lift;}
bool HookFunction(void*,void*,void**){return false;}
}
// A body with health 0 is not drawn with the host's pose, but for the one the Alien has just let go ([net] npc_kill_picture).
void DeadBody(){using namespace aimp;SetupQuery();auto s=presented;const auto& r=rows[0];s.path=r.actor.path;assert(SelectedLifetime(r,s));s.health=0;assert(!SelectedLifetime(r,s));
    testLetGo=r.actor.body+1;assert(!SelectedLifetime(r,s));testLetGo=r.actor.body;assert(SelectedLifetime(r,s));s.paired=true;assert(!SelectedLifetime(r,s));testLetGo=0;}
// It drops from the host's pose: that pose is in its own animation pose, model space right and local out of date, and its bodies are told to go there.
void DeadBodyDrops(){using namespace aimp;SetupQuery();auto& r=rows[0];const auto body=r.actor.body,animator=body+0x3F0;
    alignas(16) static uint8_t rag[0x200]{};static uint32_t flags[bones::MaxBones]{};rag[0x138]=1;
    W(animator+0x324,uint32_t(P(rag)));W(animator+0x730,uint32_t(body));W(r.rig.pose+0x1C,uint32_t(P(flags)));W(r.rig.pose+0x20,r.rig.count);
    const auto health=Word(body+0x33C);auto* model=reinterpret_cast<bones::Trs*>(r.rig.model);
    NpcPoseDrop(animator);assert(!rag[0x144]);                                               // nobody let it go
    testLetGo=body;NpcPoseDrop(animator);assert(!rag[0x144]);                                // it lives
    W(body+0x33C,(health&0xffff0000u)|1);Prepare(r,clockMs);assert(r.heldBody==body);     // held: its last picture is kept
    r.dropBody=0;W(body+0x33C,health&0xffff0000u);presented.health=0;
    testDropped=0;NpcPoseDrop(animator);assert(rag[0x144]==1&&!testDropped&&flags[0]==1&&model[0].t[0]==1&&model[0].t[1]==2&&model[0].t[2]==3);
    assert(reinterpret_cast<uint8_t*>(r.rig.pose+0x28)[0]==1&&reinterpret_cast<uint8_t*>(r.rig.pose+0x28)[1]==0);
    // Its lowest part is 0.25 m under the floor: the whole body goes up until that part is 0.02 m over it.
    alignas(16) static uint8_t part[0x200]{},instance[0x40]{};static uint32_t parts[1]{uint32_t(P(part))};W(P(part),uint32_t(P(image)+0x1013974));
    W(P(rag)+0x80,uint32_t(P(instance)));W(P(instance)+8,uint32_t(P(parts)));W(P(instance)+0xC,1);
    float floor[3]{};memcpy(floor,reinterpret_cast<void*>(body+0x70),12);auto* at=reinterpret_cast<float*>(P(part)+0x120);at[0]=floor[0];at[1]=floor[1]-.25f;at[2]=floor[2];
    rag[0x144]=0;rag[0x13A]=rag[0x13B]=1;NpcPoseDrop(animator);assert(rag[0x144]==1&&testDropped>=2&&testDropDone&&std::fabs(testLift-.27f)<1e-4f&&std::fabs(model[0].t[1]-2.27f)<1e-4f);
    assert(!NpcPoseDropWantsCollision(P(rag)));                                                    // not in the update that places it: 293060 comes last there
    rag[0x144]=0;at[1]=floor[1]+.05f;model[0].t[1]=9;NpcPoseDrop(animator);assert(!rag[0x144]&&std::fabs(model[0].t[1]-2.27f)<1e-4f);       // it lies: not placed again, but the neutral stance does not come back
    clockMs+=701;model[0].t[1]=9;NpcPoseDrop(animator);assert(model[0].t[1]==9);                    // the ragdoll has it now
    assert(!NpcPoseDropWantsCollision(P(rag)+4)&&NpcPoseDropWantsCollision(P(rag))&&NpcPoseDropWantsCollision(P(rag))&&!NpcPoseDropWantsCollision(P(rag)));     // twice after it
    at[1]=floor[1]-3;NpcPoseDrop(animator);assert(rag[0x144]==1&&testAgain==1&&std::fabs(model[0].t[1]-2.47f)<1e-4f);       // it fell through: back, a little higher
    rag[0x144]=0;NpcPoseDrop(animator);assert(rag[0x144]==1&&testAgain==2);rag[0x144]=0;NpcPoseDrop(animator);assert(!rag[0x144]);      // twice at most
    r.dropBody=0;testAgain=0;
    W(animator+0x324,0);testDropped=0;NpcPoseDrop(animator);assert(testDropped&&!testDropDone);      // no ragdoll: its ordinary fall
    testLetGo=0;W(body+0x33C,health);presented.health=6400;}
void HeldBodyIsDrawnFromAfar(){using namespace aimp;SetupQuery();auto& r=rows[0];const auto body=r.actor.body;const auto health=Word(body+0x33C);Output out;Composition made;
    const auto root=presented;presented.root[0]+=1.7f;assert(!Compose(r,out,clockMs,made));               // a living one 1.7 m off: not
    W(body+0x33C,(health&0xffff0000u)|1);assert(Compose(r,out,clockMs,made)&&made.residual>1.6f);          // the Alien's victim: yes
    NpcPoseSetKillPicture(false);assert(!Compose(r,out,clockMs,made));NpcPoseSetKillPicture(true);         // the option off: as it was
    presented.root[0]+=9;assert(!Compose(r,out,clockMs,made));presented=root;W(body+0x33C,health);}
int main(){DeadBody();DeadBodyDrops();HeldBodyIsDrawnFromAfar();LatePoseIsHeld();ParallelWorkerContention();MissingCompletionAndLifetime();SchedulingFreshnessAndContention();
    QueryConsumerReadback();QueryRejectsUnprovedOutput();
    ReplicaItemGoesWithTheDrawnPose();AlienTypedRequestGameplayQuery();
    QueryRootNestedAndMandatory();WeightedConsumerReceipt();
    ParallelReceiverWorkers();VisualConsumerReadback();VisualRejectsAndRevocation();
    GraphicsConsumerReceipts();GraphicsRejectsAndBounds();RigForCodec();DeclaredCadenceWindows();
    std::puts("npc_pose_batch: post-join capture, scoped gameplay query/matrix readback, native root composition, nested calls, mandatory receipt freshness and weighted destination lifetime PASS (synthetic native memory)");}
