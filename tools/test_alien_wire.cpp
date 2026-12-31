#include "net/alien_wire.h"
#include "net/alien_source_capture.h"
#include "net/npc_timeline.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <utility>
namespace aw=aimp::alien_wire;namespace np=aimp::npc_position;
namespace {
void NativeDriveTimeline(){
    using namespace aimp;alien_drive::Buffer b;alien_drive::Cursor c;double spent=0;
    alien_drive::Sample a{1,1,1000,true,true,0,.01},z{2,1,1100,true,true,.65,.02};
    uint8_t payload[alien_drive::Bytes],bytes[aw::MaxBytes];aw::Packet p;p.kind=aw::Kind::Drive;p.epoch={1,2,3,4};
    p.loadSequence=1;p.present=true;p.incarnation=1;p.revision=1;p.payload=payload;
    p.size=alien_drive::Encode(a,payload,sizeof(payload));aw::Packet decoded;auto size=aw::Encode(p,bytes,sizeof(bytes));
    assert(size&&aw::Decode(bytes,size,decoded));alien_drive::Sample roundtrip;
    assert(alien_drive::Decode(decoded.payload,decoded.size,roundtrip)&&alien_drive::Same(a,roundtrip));
    assert(payload[4]==alien_drive::Version&&alien_drive::Version==2);
    payload[4]=1;assert(!alien_drive::Decode(payload,sizeof(payload),roundtrip));payload[4]=alien_drive::Version;
    p.relocationRevision=0xabcdef0011223344ULL;size=aw::Encode(p,bytes,sizeof(bytes));
    assert(size&&aw::Decode(bytes,size,decoded)&&decoded.relocationRevision==p.relocationRevision);
    bytes[aw::HeaderBytes+20]=1;assert(!aw::Decode(bytes,size,decoded));
    assert(b.Push(a)&&b.Push(z));assert(!c.Spend(b.At(1000),spent));
    assert(c.Spend(b.At(1050),spent)&&std::fabs(spent-.325)<1e-10);
    assert(!c.Spend(b.At(1050),spent)&&spent==0);
    assert(!c.Spend(b.At(1049),spent));assert(!c.Spend(b.At(1050),spent));
    assert(c.Spend(b.At(1100),spent)&&std::fabs(spent-.325)<1e-10);
    assert(!c.Spend(b.At(1150),spent)); // no invented root drive beyond capture
    // Gravity is evidence, not a discontinuity in full accepted commands.
    // A changed native branch must not drop the first bounded vertical step.
    auto changed=z;changed.sequence=3;changed.sourceMs=1150;changed.gravity=false;changed.displacement=.93;changed.simulationSeconds=.024;
    assert(b.Push(changed));assert(b.At(1125).valid&&!b.At(1125).sample.gravity);
    assert(c.Spend(b.At(1125),spent)&&std::fabs(spent-.14)<1e-10);
    assert(c.Spend(b.At(1150),spent)&&std::fabs(spent-.14)<1e-10);
    auto reset=changed;reset.sequence=4;reset.sourceMs=1200;reset.segment=2;reset.displacement=0;reset.simulationSeconds=0;
    assert(b.Push(reset));assert(!b.At(1175).valid);assert(!c.Spend(b.At(1200),spent));
    assert(!b.At(1451).valid);auto duplicate=reset;duplicate.displacement=1;assert(!b.Push(duplicate));
    auto impossible=reset;impossible.sequence=5;impossible.sourceMs=1250;impossible.displacement=2;impossible.simulationSeconds=.01;
    assert(!alien_drive::Valid(impossible)&&!b.Push(impossible));
    alien_drive::Buffer capped;auto capA=a;capA.displacement=1;capA.simulationSeconds=1;assert(capped.Push(capA));
    auto capB=capA;capB.sequence++;capB.sourceMs++;capB.displacement=2;capB.simulationSeconds+=.001;
    assert(alien_drive::Valid(capB)&&!capped.Push(capB)); // cumulative bound alone is insufficient
    b.Clear();c.Reset();a.sourceMs=UINT32_MAX-49;z.sourceMs=50;z.sequence=2;
    assert(b.Push(a)&&b.Push(z));assert(!c.Spend(b.At(a.sourceMs),spent));
    assert(c.Spend(b.At(0),spent)&&std::fabs(spent-.325)<1e-10);
    npc_timeline::Buffer motion;np::State pre;pre.epoch=p.epoch;pre.incarnation=1;pre.path=authored_alien::Candidate().path;
    pre.sequence=1;pre.sampleTimeMs=100;assert(motion.Push(pre));auto post=pre;post.sequence=2;post.sampleTimeMs=200;post.root[1]=post.physics[1]=-9;
    assert(motion.Push(post));motion.DiscardBefore(150);assert(motion.At(175).state.root[1]==-9); // no cross-warp -6.75 interpolation
}
void PoseRelocationDependency(){
    using namespace aimp;static npc_snapshot::Frame frame;
    frame.binding={1,3,npc_pose_wire::PathKey(authored_alien::Candidate().path),1,7,1,np::Manifest};
    frame.hostTick=1000;frame.maxHealth=100;frame.presentation.health=100;
    frame.presentation.bones.sequence=1;frame.presentation.bones.count=1;frame.presentation.bones.hash[0]=123;
    static uint8_t encoded[npc_snapshot::MaxBytes];const auto total=npc_snapshot::Encode(frame,encoded,sizeof(encoded));assert(total);
    uint8_t chunk[npc_snapshot::MaxPacket],bytes[aw::MaxBytes];aw::Packet p,decoded;
    p.kind=aw::Kind::Pose;p.epoch={1,2,3,4};p.loadSequence=1;p.incarnation=1;p.revision=2;p.present=true;
    p.rig=7;p.relocationRevision=0x100000009ULL;p.payload=chunk;
    p.size=npc_snapshot::Chunk(frame,encoded,total,0,chunk);assert(p.size);
    const auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&size<=1200&&aw::Decode(bytes,size,decoded));
    assert(decoded.relocationRevision==p.relocationRevision&&decoded.rig==p.rig);
    // Altering envelope version or truncating its 64-bit dependency cannot be
    // interpreted as the old 68-byte header or as a default zero dependency.
    for(uint8_t old:{1,2,3,4}){bytes[4]=old;assert(!aw::Decode(bytes,size,decoded));}bytes[4]=aw::Version;
    assert(!aw::Decode(bytes,aw::HeaderBytes-1,decoded));
}
void SourceCaptureClocks(){
    aimp::alien_source::Cursor cursor;aimp::npc_timeline::Buffer timeline;
    aimp::avatar::Frame frame;frame.root[0]=20;frame.yaw=.5f;frame.mode=3;
    float physical[3]={20,0,0};uint32_t sequence=0,poses=0,motions=0;
    auto capture=[&](uint32_t now,uint32_t rawTick,float rawRoot,uint32_t mode,bool pose,uint32_t poseTick){
        np::State raw;raw.epoch={1,2,3,4};raw.path=aimp::authored_alien::Candidate().path;raw.incarnation=1;
        raw.sequence=++sequence;raw.sampleTimeMs=rawTick;raw.root[0]=raw.physics[0]=rawRoot;raw.yaw=.25f;raw.yawValid=true;raw.health=87;
        const auto selected=aimp::alien_source::Select(cursor,raw,mode,pose,frame,poseTick,physical,now);
        if(selected.motionReady){
            // Exercise the actual packet and receiver timeline contract. Every
            // emitted sample must decode with its selected mode and be newer.
            uint8_t payload[np::MaxBytes]{},bytes[aw::MaxBytes]{};
            aw::Packet packet;packet.kind=aw::Kind::Motion;packet.epoch=raw.epoch;packet.loadSequence=1;
            packet.present=true;packet.incarnation=1;packet.revision=1;packet.sourceMs=now;packet.sourceMode=selected.mode;
            packet.activity={selected.motion.sampleTimeMs,9,false,false,false,7};
            packet.payload=payload;packet.size=np::Encode(false,selected.motion,payload,sizeof(payload));
            const auto size=aw::Encode(packet,bytes,sizeof(bytes));aw::Packet decoded;np::State motion;
            assert(size&&aw::Decode(bytes,size,decoded)&&decoded.sourceMode==selected.mode);
            assert(np::Decode(false,decoded.payload,decoded.size,motion)&&timeline.Push(motion));++motions;
        }
        if(selected.poseReady)++poses;
        assert(selected.motion.health==raw.health&&selected.motion.sequence==raw.sequence);
        return selected;
    };
    auto s=capture(1000,1000,10,2,false,0);
    assert(s.motionReady&&!s.poseFresh&&s.mode==2&&s.motion.root[0]==10&&cursor.motionMs==1000);
    // A newly published but older completed pose is still eligible for pose
    // transmission; its mode/root must not replace the newer raw movement.
    s=capture(1050,1050,11,1,true,990);
    assert(s.poseReady&&!s.motionFromPose&&s.motionReady&&s.mode==1&&s.motion.sampleTimeMs==1050&&s.motion.root[0]==11);
    assert(cursor.poseMs==990&&frame.root[0]==20&&frame.mode==3);
    s=capture(1100,1100,12,2,true,990);
    assert(s.poseFresh&&!s.poseReady&&!s.motionFromPose&&s.motionReady&&s.mode==2&&s.motion.root[0]==12);
    frame.mode=2;frame.root[0]=physical[0]=22;
    s=capture(1150,1150,13,1,true,1125);
    assert(s.poseReady&&s.motionFromPose&&s.motion.sampleTimeMs==1125&&s.mode==2&&s.motion.root[0]==22&&s.motion.physics[0]==22);
    s=capture(1150,1150,14,1,true,1125);
    assert(!s.poseReady&&!s.motionFromPose&&s.motionReady&&s.motion.sampleTimeMs==1150&&s.mode==1);
    s=capture(1200,1200,15,3,true,1130);
    assert(s.poseReady&&!s.motionFromPose&&s.motionReady&&s.mode==3&&s.motion.root[0]==15);
    // Expired/future pose captures cannot refresh readiness or either cursor.
    s=capture(1400,1400,16,2,true,1140);
    assert(!s.poseFresh&&!s.poseReady&&s.motionReady&&cursor.poseMs==1130);
    s=capture(1450,1450,17,2,true,1300);
    assert(s.poseReady&&!s.motionFromPose&&s.motionReady&&cursor.poseMs==1300);
    const auto priorMotions=motions;
    s=capture(1450,1450,17,2,true,1350);
    assert(s.poseReady&&!s.motionReady&&motions==priorMotions&&cursor.poseMs==1350);
    s=capture(1500,1500,18,2,true,1340);
    assert(s.poseFresh&&!s.poseReady&&s.motionReady&&cursor.poseMs==1350);
    s=capture(1500,1500,18,2,true,1501);
    assert(!s.poseFresh&&!s.poseReady&&!s.motionReady&&cursor.poseMs==1350);
    assert(poses==5);
    // Serial tick wrap and tick zero do not reset either independent clock.
    cursor={};timeline.Clear();motions=poses=0;sequence=0;
    s=capture(0xffffffe0u,0xffffffe0u,1,2,false,0);assert(s.motionReady);
    s=capture(0x10,0x10,2,1,true,0xfffffff0u);
    assert(s.motionFromPose&&s.motion.sampleTimeMs==0xfffffff0u);
    s=capture(0x20,0x20,3,1,true,0xfffffff0u);
    assert(!s.poseReady&&s.motionReady&&s.motion.sampleTimeMs==0x20&&s.mode==1);
    s=capture(0x30,0x30,4,2,true,0);
    assert(s.poseReady&&!s.motionFromPose&&s.motionReady&&cursor.poseMs==0);
    s=capture(0x40,0x40,5,2,true,0);
    assert(!s.poseReady&&s.motionReady&&cursor.poseMs==0);
    s=capture(0x50,0x50,6,2,true,0x45);
    assert(s.poseReady&&s.motionFromPose&&s.motion.sampleTimeMs==0x45&&poses==3&&motions==6);
}
void RawActivityClockAndPose(){
    using namespace aimp;alien_source::Cursor cursor;
    np::State raw;raw.epoch={1,2,3,4};raw.path=authored_alien::Candidate().path;raw.incarnation=1;raw.sequence=1;
    raw.sampleTimeMs=1000;raw.root[0]=raw.physics[0]=12;raw.health=100;
    avatar::Frame pose;pose.root[0]=33;pose.mode=3;float physical[3]={33,0,0};
    alien_activity::Sample activity{1000,77,false,true,true,11};
    // This is the production HostTick option: presentation has a genuine but
    // different clock and no matching native activity receipt. Never promote
    // its mode/root into the raw motion + activity packet.
    const auto selected=alien_source::Select(cursor,raw,1,true,pose,990,physical,1000,false);
    assert(selected.poseReady&&selected.motionReady&&!selected.motionFromPose&&selected.mode==1&&
        selected.motion.sampleTimeMs==activity.sourceMs&&selected.motion.root[0]==12);
    uint8_t state[np::MaxBytes],bytes[aw::MaxBytes];aw::Packet packet,decoded;
    packet.kind=aw::Kind::Motion;packet.epoch=raw.epoch;packet.loadSequence=1;packet.revision=1;packet.incarnation=1;packet.present=true;
    packet.sourceMs=1000;packet.sourceMode=selected.mode;packet.activity=activity;
    packet.payload=state;packet.size=np::Encode(false,selected.motion,state,sizeof(state));
    const auto size=aw::Encode(packet,bytes,sizeof(bytes));assert(size&&aw::Decode(bytes,size,decoded));
    assert(decoded.sourceMode==1&&decoded.activity.hidden77&&!decoded.activity.hiddenBody&&decoded.activity.hiddenMode);
    // A native mode1 packet can still describe action77. Conversely visible
    // flags cannot be manufactured from a locomotion mode or an old pose.
    raw.sequence=2;raw.sampleTimeMs=1010;activity={1010,9,true,false,false,12};
    auto next=alien_source::Select(cursor,raw,2,true,pose,1005,physical,1010,false);
    assert(next.poseReady&&next.motionReady&&!next.motionFromPose&&next.motion.sampleTimeMs==1010&&next.mode==2);
    packet.activity=activity;packet.sourceMode=next.mode;packet.sourceMs=1010;
    packet.size=np::Encode(false,next.motion,state,sizeof(state));assert(aw::Encode(packet,bytes,sizeof(bytes)));
    raw.sequence=3;raw.sampleTimeMs=1011;
    next=alien_source::Select(cursor,raw,2,true,pose,1259,physical,1262,false);
    assert(next.poseReady&&!next.motionReady); // A fresh pose cannot renew stale raw activity.
}
void NativeActivityEnvelope(){
    using namespace aimp;np::State state;state.epoch={1,2,3,4};state.path=authored_alien::Candidate().path;
    state.incarnation=1;state.sequence=1;state.sampleTimeMs=100;state.health=100;
    uint8_t payload[np::MaxBytes],bytes[aw::MaxBytes];aw::Packet p,decoded;
    p.kind=aw::Kind::Motion;p.epoch=state.epoch;p.loadSequence=1;p.incarnation=1;p.revision=1;p.present=true;
    p.sourceMs=100;p.sourceMode=1;p.payload=payload;p.size=np::Encode(false,state,payload,sizeof(payload));
    for(uint8_t action:{uint8_t(9),uint8_t(77)})for(unsigned flags=0;flags<4;++flags){
        p.activity={100,action,(flags&1)!=0,(flags&2)!=0,action==77,action==77?8u:7u};
        const auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size==aw::HeaderBytes+p.size&&bytes[4]==aw::Version&&aw::Decode(bytes,size,decoded));
        assert(alien_activity::Same(p.activity,decoded.activity));
        for(unsigned offset:{81u,82u,83u}){aw::Encode(p,bytes,sizeof(bytes));bytes[offset]=2;assert(!aw::Decode(bytes,size,decoded));}
        aw::Encode(p,bytes,sizeof(bytes));npc_position::Put(bytes+76,101,4);assert(!aw::Decode(bytes,size,decoded));
        aw::Encode(p,bytes,sizeof(bytes));bytes[83]=action==77?0:1;assert(!aw::Decode(bytes,size,decoded));
    }
    p.activity={100,77,false,false,true,8};auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size);
    // Same mode and flags but missing native action77 proof cannot be decoded
    // as an ordinary sample. Native receiver tests own the actual vtable proof.
    bytes[80]=9;assert(!aw::Decode(bytes,size,decoded));
    p.kind=aw::Kind::MotionApplied;assert(aw::Encode(p,bytes,sizeof(bytes)));
    for(auto kind:{aw::Kind::Health,aw::Kind::HealthApplied}){p.kind=kind;p.sourceMode=0;assert(!aw::Valid(p));
        p.activity={};assert(aw::Valid(p));p.activity={100,9,false,false,false,7};}
    p={};p.kind=aw::Kind::Lifecycle;p.epoch={1,2,3,4};p.loadSequence=1;p.revision=1;
    p.activity.sourceMs=1;assert(!aw::Valid(p));p.activity={};size=aw::Encode(p,bytes,sizeof(bytes));assert(size==aw::HeaderBytes);
    bytes[76]=1;assert(!aw::Decode(bytes,size,decoded));
    // A genuine former76-byte envelope is rejected even with valid payload.
    p.kind=aw::Kind::Motion;p.present=true;p.incarnation=1;p.payload=payload;p.size=np::Encode(false,state,payload,sizeof(payload));
    p.activity={100,9,false,false,false,7};size=aw::Encode(p,bytes,sizeof(bytes));assert(size);
    for(const auto old : {std::pair<unsigned,uint8_t>{104,4},{84,3},{76,2}}){
        size=aw::Encode(p,bytes,sizeof(bytes));assert(size);
        std::memmove(bytes+old.first,bytes+aw::HeaderBytes,p.size);bytes[4]=old.second;
        assert(!aw::Decode(bytes,old.first+p.size,decoded));
    }
}
void ActivityReplayClock(){
    using namespace aimp;alien_activity::Sample sample{0x10,77,false,true,true,18};
    np::State state;state.epoch={1,2,3,4};state.path=authored_alien::Candidate().path;
    state.incarnation=1;state.sequence=1;state.sampleTimeMs=0x10;state.health=100;
    uint8_t payload[np::MaxBytes],bytes[aw::MaxBytes];aw::Packet p,decoded;
    p.kind=aw::Kind::Motion;p.epoch=state.epoch;p.loadSequence=1;p.incarnation=1;p.present=true;p.revision=1;
    p.activity=sample;p.payload=payload;p.size=np::Encode(false,state,payload,sizeof(payload));assert(aw::Valid(p));
    state.sampleTimeMs=500+uint32_t(state.sampleTimeMs-0xfffffff0u);
    p.size=np::Encode(false,state,payload,sizeof(payload));assert(!aw::Valid(p)); // No old activity clock on rebased motion.
    alien_activity::Rebase(p.activity,0xfffffff0u,500);
    assert(p.activity.sourceMs==532&&p.activity.actionType==77&&!p.activity.hiddenBody&&p.activity.hiddenMode&&p.activity.hidden77);
    auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&aw::Decode(bytes,size,decoded)&&decoded.activity.sourceMs==state.sampleTimeMs);
    // Destination wrap is valid as well, including a real sample at tick zero.
    sample={32,9,true,false,false,19};alien_activity::Rebase(sample,0,0xffffffe0u);
    assert(sample.sourceMs==0&&sample.actionType==9&&sample.hiddenBody&&!sample.hiddenMode&&!sample.hidden77);
}
void TypedNativeTargets(){
    using namespace aimp;np::State state;state.epoch={1,2,3,4};state.path=authored_alien::Candidate().path;
    state.incarnation=1;state.sequence=1;state.sampleTimeMs=100;state.health=100;
    uint8_t payload[np::MaxBytes],bytes[aw::MaxBytes];aw::Packet p,decoded;
    p.kind=aw::Kind::Motion;p.epoch=state.epoch;p.loadSequence=1;p.incarnation=1;p.revision=1;p.present=true;
    p.sourceMs=100;p.payload=payload;p.size=np::Encode(false,state,payload,sizeof(payload));
    for(uint8_t action:{uint8_t(75),uint8_t(76)})for(uint32_t speed=0;speed<3;++speed){
        p.sourceMode=action==76?5:2;
        p.activity={100,action,true,true,false,action==76?19u:18u};
        p.activity.target[0]=12;p.activity.target[1]=7.7f;p.activity.target[2]=-4;p.activity.speedIndex=speed;
        if(action==75&&speed){assert(!aw::Encode(p,bytes,sizeof(bytes)));continue;}
        const auto n=aw::Encode(p,bytes,sizeof(bytes));assert(n&&aw::Decode(bytes,n,decoded)&&alien_activity::Same(p.activity,decoded.activity));
        assert(decoded.activity.actionRevision==(action==76?19u:18u)&&decoded.activity.speedIndex==speed);
        auto rebased=p.activity;alien_activity::Rebase(rebased,0xfffffff0u,500);
        assert(rebased.sourceMs==616&&alien_activity::SameAction(p.activity,rebased)&&
            rebased.speedIndex==speed&&!std::memcmp(rebased.target,p.activity.target,12));
        np::Put(bytes+84,0,4);assert(!aw::Decode(bytes,n,decoded)); // No inferred action revision.
        aw::Encode(p,bytes,sizeof(bytes));np::Put(bytes+100,3,4);assert(!aw::Decode(bytes,n,decoded));
        for(float invalid:{std::numeric_limits<float>::infinity(),std::numeric_limits<float>::quiet_NaN()}){
            aw::Encode(p,bytes,sizeof(bytes));np::PutFloat(bytes+88,invalid);assert(!aw::Decode(bytes,n,decoded));}
        aw::Encode(p,bytes,sizeof(bytes));bytes[80]=9;assert(!aw::Decode(bytes,n,decoded)); // Target cannot masquerade as ordinary locomotion.
        auto immutable=p.activity;immutable.sourceMs=110;immutable.hiddenBody=false;immutable.hiddenMode=false;
        assert(alien_activity::SameAction(p.activity,immutable)&&!alien_activity::Same(p.activity,immutable));
        immutable.target[0]+=.01f;assert(!alien_activity::SameAction(p.activity,immutable));
        immutable=p.activity;++immutable.actionRevision;assert(!alien_activity::SameAction(p.activity,immutable));
        immutable=p.activity;immutable.speedIndex=speed==2?0:2;assert(!alien_activity::SameAction(p.activity,immutable));
    }
}
void AuthoredAnimationDescriptorEnvelope(){
    using namespace aimp;np::State state;state.epoch={1,2,3,4};state.path=authored_alien::Candidate().path;
    state.incarnation=1;state.sequence=1;state.sampleTimeMs=100;state.health=100;
    uint8_t payload[np::MaxBytes],bytes[aw::MaxBytes+1];aw::Packet p,decoded;
    p.kind=aw::Kind::Motion;p.epoch=state.epoch;p.loadSequence=1;p.incarnation=1;p.revision=1;p.present=true;
    p.sourceMs=100;p.sourceMode=3;p.payload=payload;p.size=np::Encode(false,state,payload,sizeof(payload));
    p.activity={100,18,true,true,false,24};assert(!aw::Encode(p,bytes,sizeof(bytes))); // No invented description.
    auto& d=p.activity.descriptor;d.captured=true;d.scalar20=.25f;d.keys[0]=0xC3D42101u;
    d.scalars38[0]=1;d.scalars38[4]=.5f;d.mask=3;d.flags=0x80000000u;d.extra=17;
    // Complete authored paths are codec identities here; native asset lookup
    // and original action construction have their own boundary fixture.
    d.references[0]=authored_alien::Candidate().path;
    d.references[2].count=2;d.references[2].ids[0]=1257266174u;d.references[2].ids[1]=0x12345678u;
    const auto extension=alien_activity::DescriptorBytes(p.activity);
    auto n=aw::Encode(p,bytes,sizeof(bytes));assert(n==aw::HeaderBytes+extension+p.size&&n<=aw::MaxBytes);
    assert(aw::Decode(bytes,n,decoded)&&alien_activity::Same(p.activity,decoded.activity)&&np::Get(bytes+48,4)==p.size);
    assert(decoded.payload==bytes+aw::HeaderBytes+extension&&decoded.size==p.size);
    for(size_t size=0;size<n;++size)assert(!aw::Decode(bytes,size,decoded));
    assert(!aw::Decode(bytes,n+1,decoded));
    auto later=p.activity;later.hiddenBody=later.hiddenMode=false;later.sourceMs=125;
    assert(alien_activity::SameAction(p.activity,later)&&!alien_activity::Same(p.activity,later));
    alien_activity::Rebase(later,0xfffffff0u,500);assert(later.sourceMs==641&&alien_activity::SameAction(p.activity,later));
    later.descriptor.keys[0]^=1;assert(!alien_activity::SameAction(p.activity,later));
    p.kind=aw::Kind::MotionApplied;assert(aw::Encode(p,bytes,sizeof(bytes))&&aw::Decode(bytes,n,decoded));
    for(uint8_t badCount:{uint8_t(1),uint8_t(65)}){aw::Encode(p,bytes,sizeof(bytes));bytes[aw::HeaderBytes]=badCount;assert(!aw::Decode(bytes,n,decoded));}
    aw::Encode(p,bytes,sizeof(bytes));np::Put(bytes+aw::HeaderBytes+4,0,4);assert(!aw::Decode(bytes,n,decoded)); // Full-path root is mandatory.
    const auto scalarOffset=aw::HeaderBytes+extension-60;
    aw::Encode(p,bytes,sizeof(bytes));np::Put(bytes+scalarOffset,0x7f800000u,4);assert(!aw::Decode(bytes,n,decoded));
    aw::Encode(p,bytes,sizeof(bytes));bytes[80]=9;assert(!aw::Decode(bytes,n,decoded)); // Extension cannot migrate to another action kind.
    auto malformed=p;malformed.activity.descriptor.references[1].count=1;
    assert(!aw::Encode(malformed,bytes,sizeof(bytes)));
    malformed=p;malformed.activity.actionType=9;assert(!aw::Valid(malformed));
    malformed=p;for(auto& path:malformed.activity.descriptor.references){path={};path.count=path.Capacity;
        path.ids[0]=1257266174u;for(unsigned i=1;i<path.count;++i)path.ids[i]=0x1000u+i;}
    assert(AlienActivityDescriptorValid(malformed.activity.descriptor)&&!aw::Encode(malformed,bytes,sizeof(bytes))); // Never truncate to fit1200.
}
void ExactMotionDriveDependency(){
    using namespace aimp;np::State state;state.epoch={1,2,3,4};state.path=authored_alien::Candidate().path;
    state.incarnation=1;state.sequence=4;state.sampleTimeMs=0x10;state.health=100;
    uint8_t payload[np::MaxBytes],bytes[aw::MaxBytes];aw::Packet p,decoded;
    p.kind=aw::Kind::Motion;p.epoch=state.epoch;p.loadSequence=1;p.incarnation=1;p.revision=2;p.present=true;
    p.activity={state.sampleTimeMs,55,false,false,false,9};p.sourceMode=2;
    p.payload=payload;p.size=np::Encode(false,state,payload,sizeof(payload));
    assert(aw::Valid(p)); // Initial enrollment can precede its first completed native command.
    p.driveSequence=0x12345678;p.driveSegment=7;
    auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&bytes[4]==5&&aw::Decode(bytes,size,decoded));
    assert(decoded.driveSequence==p.driveSequence&&decoded.driveSegment==7&&
        np::Get(bytes+104,4)==p.driveSequence&&np::Get(bytes+108,4)==p.driveSegment);
    p.kind=aw::Kind::MotionApplied;assert(aw::Encode(p,bytes,sizeof(bytes))); // Exact receipt echoes both IDs.
    for(unsigned offset:{104u,108u}){aw::Encode(p,bytes,sizeof(bytes));np::Put(bytes+offset,0,4);assert(!aw::Decode(bytes,size,decoded));}
    auto half=p;half.driveSegment=0;assert(!aw::Valid(half));half=p;half.driveSequence=0;assert(!aw::Valid(half));
    auto other=p;other.kind=aw::Kind::Health;other.activity={};other.sourceMode=0;assert(!aw::Valid(other));
    other.driveSequence=other.driveSegment=0;assert(aw::Valid(other));
    // A replay rebases source clocks, never native sequence/segment identity.
    p.kind=aw::Kind::Motion;state.sampleTimeMs=500+uint32_t(state.sampleTimeMs-0xfffffff0u);
    p.size=np::Encode(false,state,payload,sizeof(payload));alien_activity::Rebase(p.activity,0xfffffff0u,500);
    size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&aw::Decode(bytes,size,decoded)&&
        decoded.activity.sourceMs==532&&decoded.driveSequence==0x12345678&&decoded.driveSegment==7);
    for(uint8_t old:{1,2,3,4}){bytes[4]=old;assert(!aw::Decode(bytes,size,decoded));}
}
}
int main(){
    SourceCaptureClocks();RawActivityClockAndPose();NativeActivityEnvelope();ActivityReplayClock();TypedNativeTargets();AuthoredAnimationDescriptorEnvelope();NativeDriveTimeline();PoseRelocationDependency();ExactMotionDriveDependency();
    aw::Packet p;p.epoch={1,2,3,4};p.loadSequence=5;p.kind=aw::Kind::Lifecycle;p.revision=1;
    uint8_t bytes[aw::MaxBytes+1]{};auto n=aw::Encode(p,bytes,sizeof(bytes));assert(n==aw::HeaderBytes);
    aw::Packet decoded;assert(aw::Decode(bytes,n,decoded)&&!decoded.present&&!decoded.incarnation);
    p.present=true;assert(!aw::Valid(p));p.incarnation=1;assert(aw::Valid(p));
    np::State state;state.epoch=p.epoch;state.path=aimp::authored_alien::Candidate().path;state.incarnation=1;
    state.sequence=1;state.sampleTimeMs=100;state.health=100;state.yawValid=true;
    uint8_t payload[np::MaxBytes];p.size=np::Encode(false,state,payload,sizeof(payload));p.payload=payload;assert(p.size);
    for(auto kind:{aw::Kind::Motion,aw::Kind::MotionApplied,aw::Kind::Health,aw::Kind::HealthApplied}){
        p.kind=kind;p.activity={};if(kind==aw::Kind::Motion||kind==aw::Kind::MotionApplied)p.activity={100,9,false,false,false,7};
        n=aw::Encode(p,bytes,sizeof(bytes));assert(n&&aw::Decode(bytes,n,decoded));
        for(unsigned i=0;i<n;++i)assert(!aw::Decode(bytes,i,decoded));assert(!aw::Decode(bytes,n+1,decoded));
        for(unsigned offset:{4u,6u,7u}){aw::Encode(p,bytes,sizeof(bytes));bytes[offset]=offset==4?1:2;assert(!aw::Decode(bytes,n,decoded));}
        auto bad=p;++bad.epoch.clientGeneration;assert(!aw::Valid(bad));bad=p;++bad.incarnation;assert(!aw::Valid(bad));
    }
    p.kind=aw::Kind::Motion;p.activity={100,9,false,false,false,7};p.sourceMode=2;assert(aw::Valid(p));
    p.kind=aw::Kind::Health;p.activity={};assert(!aw::Valid(p));p.sourceMode=0;
    // The explicit native relocation is a dependency of kinematics, never a
    // substitute for the event or an inferred property of health/ACK packets.
    p.kind=aw::Kind::Motion;p.activity={100,9,false,false,false,7};p.relocationRevision=0x100000002ULL;
    n=aw::Encode(p,bytes,sizeof(bytes));assert(n==aw::HeaderBytes+p.size&&bytes[4]==aw::Version&&aw::Decode(bytes,n,decoded));
    assert(decoded.relocationRevision==p.relocationRevision&&np::Get(bytes+68,8)==p.relocationRevision);
    bytes[4]=1;assert(!aw::Decode(bytes,n,decoded)); // v1 fails explicitly, even with extra bytes
    for(auto kind:{aw::Kind::MotionApplied,aw::Kind::Health,aw::Kind::HealthApplied}){p.kind=kind;assert(!aw::Valid(p));}
    p.kind=aw::Kind::Motion;p.relocationRevision=0;
    ++state.path.ids[3];p.size=np::Encode(false,state,payload,sizeof(payload));assert(!aw::Valid(p));
    aimp::alien_traversal::Event traversal;traversal.revision=7;traversal.sequence=9;
    traversal.sourceMs=200;traversal.beganMs=150;traversal.goal[0]=12;traversal.origin[0]=10;
    p.activity={};p.size=aimp::alien_traversal::Encode(traversal,payload,sizeof(payload));assert(p.size);
    for(auto kind:{aw::Kind::Traversal,aw::Kind::TraversalApplied,aw::Kind::TraversalHeartbeat}){
        p.kind=kind;n=aw::Encode(p,bytes,sizeof(bytes));assert(n&&aw::Decode(bytes,n,decoded));
        aimp::alien_traversal::Event roundtrip;
        assert(aimp::alien_traversal::Decode(decoded.payload,decoded.size,roundtrip)&&aimp::alien_traversal::SameAction(traversal,roundtrip));
        auto changed=traversal;++changed.sequence;changed.sourceMs+=100;
        assert(aimp::alien_traversal::SameAction(traversal,changed));++changed.beganMs;
        assert(!aimp::alien_traversal::SameAction(traversal,changed));
    }
    traversal.phase=aimp::alien_traversal::Phase::Ended;traversal.end=aimp::alien_traversal::End::Completed;
    p.size=aimp::alien_traversal::Encode(traversal,payload,sizeof(payload));assert(p.size&&!aw::Valid(p));
    p.kind=aw::Kind::Traversal;assert(aw::Valid(p));
    traversal.parameters[0]=1;assert(!aimp::alien_traversal::Valid(traversal));
    traversal.variant=aimp::alien_traversal::Variant::Back;assert(aimp::alien_traversal::Valid(traversal));
    traversal.speed=4;assert(!aimp::alien_traversal::Valid(traversal));
    aimp::alien_relocation::Event relocation;relocation.revision=2;relocation.sourceMs=1000;relocation.beganMs=950;
    relocation.origin[1]=17.7f;relocation.target[1]=7.7f;
    p.size=aimp::alien_relocation::Encode(relocation,payload,sizeof(payload));assert(p.size);
    for(auto kind:{aw::Kind::Relocation,aw::Kind::RelocationApplied}){p.kind=kind;n=aw::Encode(p,bytes,sizeof(bytes));
        assert(n&&aw::Decode(bytes,n,decoded));aimp::alien_relocation::Event copy;
        assert(aimp::alien_relocation::Decode(decoded.payload,decoded.size,copy)&&aimp::alien_relocation::Same(relocation,copy));
        p.relocationRevision=relocation.revision;assert(!aw::Valid(p));p.relocationRevision=0;}
    p={};p.kind=aw::Kind::Ready;p.epoch={1,2,3,4};p.loadSequence=5;assert(aw::Valid(p));p.revision=1;assert(!aw::Valid(p));
    std::puts("Alien envelope: load epoch, exact authored species identity, native incarnation and malformed ingress checks PASS");
}
