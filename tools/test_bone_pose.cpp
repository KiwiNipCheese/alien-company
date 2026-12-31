#include "game/clone_pose.cpp"
#include "npc_pose_test_stubs.h"
#include "game/evaluated_pose_snapshot.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include "game/copy_pose.h"
namespace aimp {
uintptr_t CopyPoseProcess(uintptr_t,uintptr_t array,unsigned){return array;}
void NpcPoseDrop(uintptr_t){}void NpcPoseDropBatch(const uintptr_t*,unsigned,bool){}
void RagdollPoseBefore(uintptr_t){}void RagdollPoseAfter(uintptr_t){}
}
namespace aimp {void LogWrite(const char*,const char*,...){} bool HookFunction(void*,void*,void**){return false;}}
namespace aimp {
bool CloneSightSourceRead(uintptr_t,uint32_t,uint32_t,sight::Basis& out){out={1,{0,1.6f,0},{0,.24f,0}};return true;}
avatar::Frame testPeerFrame;bool testPeerFresh=false;uint64_t testPeerStream=99;uint32_t testPeerAt=0;
bool AvatarChannelRead(uint64_t id,avatar::Frame& f,uint64_t& s,uint32_t& g,uint32_t* at){
    if(id!=77)return false;s=testPeerStream;g=1;if(!testPeerFresh)return false;
    f=testPeerFrame;if(at)*at=testPeerAt;return true;
}}
using namespace aimp;
namespace {
uintptr_t mem,player,clone;
unsigned phaseOrder=0;
unsigned batchOrder=0,batchOriginalCalls=0;
void BatchBegin(const uintptr_t* bodies,unsigned count,NpcPoseSourceBatch& batch){
    assert(batchOrder==0&&bodies&&count==2);batch.count=2;batchOrder=1;
}
void __cdecl BatchOriginal(const uintptr_t* bodies,unsigned count){
    assert(bodies&&count==2&&(batchOrder==0||batchOrder==1));++batchOriginalCalls;batchOrder=2;
}
void BatchComplete(NpcPoseSourceBatch& batch,uint32_t completed){
    assert(batchOrder==2&&batch.count==2&&uint32_t(GetTickCount()-completed)<100);batchOrder=3;batch.count=0;
}
void __fastcall PhaseOriginal(void* animator,void*){assert(reinterpret_cast<uintptr_t>(animator)==1234&&phaseOrder==0);phaseOrder=1;}
void PhaseCapture(uintptr_t animator){assert(animator==1234&&phaseOrder==1);phaseOrder=2;}
void W(uintptr_t at,uint32_t value){memcpy(reinterpret_cast<void*>(at),&value,4);}
void SetupRig(uintptr_t body,uintptr_t start,unsigned count){
    W(body+0x718,start);W(start+0x24,start+0x100);
    W(body+0x61C,start+0x200);W(start+0x200,poseBase+0x102940C);W(start+0x21C,start+0x300);
    W(body+0x63C,start+0x400);W(start+0x400,start+0x300);W(start+0x138,start+0x300);
    W(start+0x31C,count);W(start+0x310,count);W(start+0x30C,start+0x900);
    W(start+0x324,start+0xC00);W(start+0x328,count);
    W(start+0x410,start+0x600);W(start+0x414,count);W(start+0x180,count);
    W(start+0x178,start+0xA00);W(start+0x17C,start+0xB00);
    for(unsigned i=0;i<count;++i){
        // Sorted-table value index deliberately differs from Havok bone index.
        W(start+0xA00+i*8,100+i);W(start+0xA04+i*8,count-1-i);W(start+0xB00+(count-1-i)*4,i);
        int16_t parent=int16_t(i)-1;memcpy(reinterpret_cast<void*>(start+0x900+i*2),&parent,2);
        bones::Trs trs;trs.t[0]=float(i);memcpy(reinterpret_cast<void*>(start+0x600+i*48),&trs,48);
        memcpy(reinterpret_cast<void*>(start+0xC00+i*48),&trs,48);
    }
}
void Setup(){
    memset(reinterpret_cast<void*>(mem),0,0x1400000);poseBase=mem;poseState={};player=mem+0x2000;clone=mem+0x8000;
    W(mem+0x1307A48,player);W(mem+0x1307A48+0xB0,clone);
    W(player,mem+0xEF5D80);W(player+0x50,1);W(player+0x7C8,111);
    W(clone,mem+0xEF5D80);W(clone+0x50,10);W(clone+0x7C8,222);
    W(clone+0x54,123);W(clone+0x58,456);W(clone+0x33C,1000);W(clone+0x2CF0,1);
    SetupRig(player,mem+0x10000,2);SetupRig(clone,mem+0x13000,3);
    W(mem+0x12F0C88,mem+0x18000);W(mem+0x18008,mem+0x18100);
    W(mem+0x18184,1);W(mem+0x18180,mem+0x18200);W(mem+0x18200,player);
    assert(ReadCloneMovementIdentity(mem,clone,10,PoseRead,poseState.identity,true));
    assert(ReadRig(player,poseState.source));assert(ReadRig(clone,poseState.target));
    assert(poseState.source.hashes[0]==100 && poseState.source.hashes[1]==101);
    poseState.active=true;poseState.start=GetTickCount();
}
}
int main(){
    static_assert(sizeof(uintptr_t)==4);
    // Actual wrapper ordering: no source read before the complete original
    // phase, no extra native evaluation/getter, and no renderer callback.
    originalAnimationPhase=reinterpret_cast<AnimationPhaseFn>(&PhaseOriginal);
    npc_pose_test::animationComplete=&PhaseCapture;
    AnimationPhase(reinterpret_cast<void*>(1234),nullptr);assert(phaseOrder==2);
    npc_pose_test::animationComplete=nullptr;
    originalAnimationBatch=&BatchOriginal;npc_pose_test::batchBegin=&BatchBegin;npc_pose_test::batchComplete=&BatchComplete;
    const uintptr_t batchBodies[]={1234,5678};RunAnimationBatch(batchBodies,2,true);
    assert(batchOrder==3&&batchOriginalCalls==1);
    batchOrder=0;RunAnimationBatch(batchBodies,2,false);assert(batchOrder==2&&batchOriginalCalls==2);
    npc_pose_test::batchBegin=nullptr;npc_pose_test::batchComplete=nullptr;
    // Mixed native local/model validity must not copy stale model entries.
    // Parent scale is deliberately nonuniform: retail syncModel omits it from
    // translation, unlike ordinary bones::Compose. Inputs remain immutable.
    {
        int16_t parent[]={-1,0,1};uint32_t flags[]={1,2,0};
        bones::Trs model[3],local[3],reference[3],out[3];
        model[0].t[0]=2;model[0].q[1]=.70710678f;model[0].q[3]=.70710678f;
        model[0].s[0]=2;model[0].s[1]=3;model[0].s[2]=4;
        model[1].t[0]=999;local[1].t[0]=1;local[1].s[1]=2;
        model[2].t[0]=9;model[2].t[2]=8;
        bones::Trs beforeModel[3],beforeLocal[3];memcpy(beforeModel,model,sizeof(model));memcpy(beforeLocal,local,sizeof(local));
        unsigned fallback=0,composed=0;
        assert(evaluated_pose::SnapshotModel(3,parent,false,flags,model,local,reference,out,fallback,composed));
        assert(!fallback&&composed==1&&std::fabs(out[1].t[0]-2)<.00001f&&std::fabs(out[1].t[2]+1)<.00001f);
        assert(out[1].s[0]==2&&out[1].s[1]==6&&out[1].s[2]==4&&out[2].t[0]==9&&out[2].t[2]==8);
        assert(!memcmp(beforeModel,model,sizeof(model))&&!memcmp(beforeLocal,local,sizeof(local))&&flags[1]==2);
        assert(evaluated_pose::SnapshotModel(3,parent,true,flags,model,local,reference,out,fallback,composed));
        assert(!composed&&out[1].t[0]==999); // Global model-in-sync is the native fast path.
        flags[1]=3;assert(!evaluated_pose::SnapshotModel(3,parent,false,flags,model,local,reference,out,fallback,composed));
        flags[1]=2;local[1].q[3]=0;reference[1].t[2]=2;
        assert(evaluated_pose::SnapshotModel(3,parent,false,flags,model,local,reference,out,fallback,composed));
        assert(fallback==1&&composed==1&&std::fabs(out[1].t[0]-4)<.00001f);
        parent[2]=2;assert(!evaluated_pose::SnapshotModel(3,parent,false,flags,model,local,reference,out,fallback,composed));
    }
    TestLeaseBegin(7);assert(TestLeaseActive() && PoseFocus());
    assert(TestLeasePoll(8));assert(!TestLeaseActive());assert(!TestLeasePoll(8));
    TestLeaseBegin(8);testUntil.store(GetTickCount()-1);assert(!TestLeaseActive());assert(TestLeasePoll(8));
    TestLeaseEnd();
    bones::Frame source,decoded;source.count=2;source.sequence=42;source.hash[0]=100;source.hash[1]=101;
    source.model[0].t[1]=3;source.model[1].t[1]=4;
    uint8_t bytes[bones::MaxBytes];auto size=bones::Encode(source,bytes,sizeof(bytes));assert(size==104);
    assert(bones::Decode(bytes,size,decoded));assert(decoded.sequence==42 && decoded.model[1].t[1]==4);
    assert(!bones::Decode(bytes,size-1,decoded));assert(!bones::Decode(bytes,size+1,decoded));
    bones::Put(bytes+12,257);assert(!bones::Decode(bytes,size,decoded));
    size=bones::Encode(source,bytes,sizeof(bytes));bones::Put(bytes+16+44,100);assert(!bones::Decode(bytes,size,decoded));
    source.model[1].t[0]=std::numeric_limits<float>::infinity();assert(!bones::Encode(source,bytes,sizeof(bytes)));
    source.model[1].t[0]=0;source.model[1].q[3]=0;assert(!bones::Encode(source,bytes,sizeof(bytes)));source.model[1].q[3]=1;
    uint32_t hashes[]={100,101,102};int16_t parents[]={-1,0,1};bones::Trs native[3],mapped[3];native[2].t[2]=2;unsigned matched=0;
    assert(bones::Map(source,3,hashes,parents,native,mapped,matched));assert(matched==2 && mapped[2].t[1]==4 && mapped[2].t[2]==2);
    parents[2]=2;assert(!bones::Map(source,3,hashes,parents,native,mapped,matched));parents[2]=1;
    bones::Trs reference[3];reference[2].t[2]=2;native[2].q[3]=0;
    assert(!bones::Map(source,3,hashes,parents,native,mapped,matched));
    assert(bones::Map(source,3,hashes,parents,native,mapped,matched,reference));assert(mapped[2].t[1]==4 && mapped[2].t[2]==2);
    bones::Trs p,c;p.t[0]=2;p.q[1]=0.70710678f;p.q[3]=0.70710678f;p.s[0]=2;p.s[1]=3;p.s[2]=4;c.t[0]=1;c.t[1]=2;c.t[2]=3;
    auto roundtrip=bones::Relative(p,bones::Compose(p,c));for(unsigned i=0;i<3;++i)assert(std::fabs(roundtrip.t[i]-c.t[i])<0.00001f);
    mem=reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(mem);Setup();
    auto s=poseState.source,t=poseState.target;uint8_t before[144];memcpy(before,reinterpret_cast<void*>(t.model),sizeof(before));
    assert(ProcessPose(s.pose,s.pose+0x10,mem+0x1234)==s.pose+0x10 && !poseState.captured);
    assert(ProcessPose(s.pose,s.pose+0x10,mem+0x2A5298)==s.pose+0x10 && poseState.captured==1);
    auto out=ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298);assert(out!=t.pose+0x10 && poseState.applied==1 && poseState.matched==2);
    assert(!memcmp(before,reinterpret_cast<void*>(t.model),sizeof(before))); // No native pose writes.
    assert(PoseWord(out+4)==3 && PoseWord(out)!=t.model);
    poseState.receivedAt=GetTickCount()-251;assert(ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298)==t.pose+0x10);
    poseState.receivedAt=GetTickCount();W(clone+0x294,0x01000000);assert(ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298)==t.pose+0x10 && !poseState.active);
    Setup();W(mem+0x1307A48,0);assert(LivePose()); // Player survives controller-slot reassignment on reload.
    W(mem+0x18200,0);assert(!LivePose()); // Missing native player must still end the lease.
    Setup();W(clone+0x33C,0);assert(!LivePose());Setup();W(clone+0x63C,123);assert(!LivePose());
    Setup();W(player+0x50,2);assert(!LivePose());Setup();poseState.start=GetTickCount()-120001;assert(!LivePose());
    Setup();W(mem+0x13B00,1);assert(!ReadRig(clone,t)); // Duplicate remap index.
    // Peer rendering must consume the packet cache, not the local player pose.
    Setup();t=poseState.target;
    W(mem+0x12F0C88,mem+0x18000);W(mem+0x18008,mem+0x19000);
    W(mem+0x19084,1);W(mem+0x19080,mem+0x1A000);W(mem+0x1A000,player);
    poseState.peer=77;poseState.stream=99;poseState.generation=1;
    testPeerFresh=true;testPeerAt=GetTickCount();testPeerFrame.bones=source;
    testPeerFrame.bones.sequence=91;testPeerFrame.bones.model[0].t[0]=5;
    testPeerFrame.health=100;testPeerFrame.sight={1,{0,1.6f,0},{0,.24f,0}};
    assert(!ClonePoseLocalActive());
    sight::Basis replay;assert(!ClonePosePeerSightRead(10,clone,77,99,1,replay)); // No mapped pose yet.
    out=ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298);assert(out!=t.pose+0x10);
    assert(ClonePosePeerSightRead(10,clone,77,99,1,replay)&&replay.upper.y==1.6f);
    assert(!ClonePosePeerSightRead(11,clone,77,99,1,replay));
    testPeerFrame.bones.sequence=92;testPeerFrame.sight.upper.y=1.2f;
    // New packets cannot advance sight ahead of the successfully rendered pose.
    assert(ClonePosePeerSightRead(10,clone,77,99,1,replay)&&replay.upper.y==1.6f);
    out=ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298);assert(out!=t.pose+0x10);
    assert(ClonePosePeerSightRead(10,clone,77,99,1,replay)&&replay.upper.y==1.2f);
    // A fresh packet with unmappable bone identities falls back to native
    // rendering and must invalidate the previously rendered sight basis.
    testPeerFrame.bones.sequence=93;testPeerFrame.bones.hash[0]=999;
    assert(ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298)==t.pose+0x10);
    assert(!ClonePosePeerSightRead(10,clone,77,99,1,replay));
    testPeerFrame.bones.sequence=94;testPeerFrame.bones.hash[0]=100;
    out=ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298);assert(out!=t.pose+0x10);
    auto* peerValues=reinterpret_cast<bones::Trs*>(PoseWord(out));assert(peerValues[0].t[0]==5);
    testPeerFresh=false;poseState.receivedAt=GetTickCount()-251;
    assert(!ClonePosePeerSightRead(10,clone,77,99,1,replay));
    assert(ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298)==t.pose+0x10 && poseState.active);
    testPeerStream=100;assert(ProcessPose(t.pose,t.pose+0x10,mem+0x2A5298)==t.pose+0x10 && !poseState.active);
    // The sender captures without an active clone playback, including metadata.
    streamSource={};streamSource.enabled=true;streamSource.body=player;streamSource.id=1;
    streamSource.link=111;streamSource.generation=2;streamSource.rig=poseState.source;
    W(player+0x33C,712);W(player+0x2CF0,5);W(player+0x2AF,1);
    CaptureStream(streamSource.rig.pose,streamSource.rig.pose+0x10);
    assert(streamSource.sequence==1 && streamSource.frame.health==712 && streamSource.frame.mode==5 && streamSource.frame.posture==1);
    assert(avatar::Valid(streamSource.frame));streamSource.at=GetTickCount()-51;
    assert(streamSource.frame.sight.valid&&streamSource.frame.sight.upper.y==1.6f);
    W(player+0x50,2);CaptureStream(streamSource.rig.pose,streamSource.rig.pose+0x10);assert(streamSource.sequence==1);
    VirtualFree(reinterpret_cast<void*>(mem),0,MEM_RELEASE);
    puts("bone pose PASS: codec bounds/finite/duplicate checks, model mapping + extra children, native value indirection, render-call filtering, independent output, stale/combat/death/identity guards (mock native memory)");
}
