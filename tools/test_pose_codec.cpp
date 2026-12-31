// Compact NPC pose codec (net/pose_codec.h, ANP2 in net/npc_pose_wire.h) and
// the host cadence policy (net/npc_pose_rate.h). Real rigs and poses from a
// twin host dump (pose_codec_fixture.inc: Joe 72, first-person 69, full-body
// 155) plus procedural 113-bone human and 127-bone Alien rigs. Asserts the
// quantization error budget, wire sizes, independence of every datagram
// (loss, duplication, reordering) and corruption refusal.
#include "net/npc_pose_wire.h"
#include "net/npc_pose_rate.h"
#include "pose_codec_fixture.inc"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <memory>
#include <random>
#include <vector>
using namespace aimp;
namespace {
constexpr double Pi=3.14159265358979323846;
constexpr double AngleBudgetDeg=0.5,PositionBudgetM=0.001;
// The codec's own guarantees at full precision, well inside the budget: the
// smallest-three worst case at 11 bits (0.137 deg), and sqrt(3) x the 0.4 mm
// per-axis residual tolerance (0.693 mm). Measured poses stay below these.
const double AngleTightDeg=pose_codec::RotationStepRadians(pose_codec::MinRotationBits)*180/Pi*1.001;
constexpr double PositionTightM=0.0007;
using Rig=pose_codec::Rig;
bones::Trs Row(const float* f){bones::Trs t;for(unsigned j=0;j<3;++j){t.t[j]=f[j];t.s[j]=f[7+j];}for(unsigned j=0;j<4;++j)t.q[j]=f[3+j];t.t[3]=t.s[3]=0;return t;}
std::unique_ptr<Rig> RigFrom(unsigned n,const uint32_t* hashes,const int16_t* parents,const float* reference){
    auto r=std::make_unique<Rig>();r->count=n;
    for(unsigned i=0;i<n;++i){r->hashes[i]=hashes[i];r->parents[i]=parents[i];r->reference[i]=Row(reference+10*i);}
    assert(pose_codec::Prepare(*r)&&r->key==evaluated_pose::ReferenceKey(n,r->hashes,r->parents,r->reference));
    return r;
}
// ---- procedural rigs -------------------------------------------------------
struct Builder {
    std::unique_ptr<Rig> rig=std::make_unique<Rig>();std::mt19937 rng;
    explicit Builder(uint32_t seed):rng(seed){}
    float U(float a,float b){return std::uniform_real_distribution<float>(a,b)(rng);}
    int Add(int parent,float x,float y,float z){
        const unsigned i=rig->count++;assert(i<bones::MaxBones);
        rig->hashes[i]=0x9E3779B9u*(i+1)^0x5bd1e995u;rig->parents[i]=int16_t(parent);
        auto& t=rig->reference[i];t.t[0]=x;t.t[1]=y;t.t[2]=z;
        // Authored local rotations are arbitrary orientations, as in retail rigs.
        float axis[3]={U(-1,1),U(-1,1),U(-1,1)};const float len=std::sqrt(axis[0]*axis[0]+axis[1]*axis[1]+axis[2]*axis[2])+1e-6f;
        const float angle=U(-3.1f,3.1f);for(unsigned j=0;j<3;++j)t.q[j]=axis[j]/len*std::sin(angle*.5f);t.q[3]=std::cos(angle*.5f);
        return int(i);
    }
    int Chain(int parent,unsigned n,float length){for(unsigned k=0;k<n;++k)parent=Add(parent,length,U(-.01f,.01f),U(-.01f,.01f));return parent;}
    void Leaves(int parent,unsigned n,float reach){for(unsigned k=0;k<n;++k)Add(parent,U(-reach,reach),U(-reach,reach),U(-reach,reach));}
    std::unique_ptr<Rig> Done(unsigned expected){assert(rig->count==expected&&pose_codec::Prepare(*rig));return std::move(rig);}
};
// A humanoid like the retail human archetypes: 113 bones.
std::unique_ptr<Rig> HumanRig(){
    Builder b(113);const int root=b.Add(-1,0,0,0),pelvis=b.Add(root,0,1.02f,0);
    const int spine=b.Chain(pelvis,4,.12f),neck=b.Chain(spine,2,.08f),head=b.Add(neck,.1f,0,0);
    b.Leaves(head,30,.09f); // face
    for(int side=0;side<2;++side){
        const int clavicle=b.Add(spine,.05f,.02f,side?.07f:-.07f),arm=b.Chain(clavicle,3,.28f),hand=b.Add(arm,.08f,0,0);
        b.Add(arm,-.12f,0,0);b.Add(clavicle,.12f,0,0); // twist helpers
        for(int finger=0;finger<5;++finger)b.Chain(hand,3,.03f);
        const int thigh=b.Add(pelvis,0,-.05f,side?.1f:-.1f),leg=b.Chain(thigh,2,.43f),foot=b.Add(leg,.08f,-.05f,0);
        b.Chain(foot,2,.06f);b.Add(thigh,.2f,0,0);
    }
    b.Leaves(root,113-b.rig->count,.3f); // weapon, camera and IK helpers
    return b.Done(113);
}
// The Alien: digitigrade legs, long arms, a 2.4 m tail, head and jaws: 127 bones.
std::unique_ptr<Rig> AlienRig(){
    Builder b(127);const int root=b.Add(-1,0,0,0),pelvis=b.Add(root,0,1.25f,0);
    const int spine=b.Chain(pelvis,5,.16f),neck=b.Chain(spine,3,.1f),head=b.Add(neck,.25f,0,0);
    const int jaw=b.Add(head,.1f,-.06f,0);b.Chain(jaw,4,.05f);b.Leaves(head,8,.15f);
    for(int tube=0;tube<4;++tube)b.Chain(spine,2,.15f); // dorsal tubes
    for(int side=0;side<2;++side){
        const int clavicle=b.Add(spine,.05f,.02f,side?.1f:-.1f),arm=b.Chain(clavicle,3,.45f),hand=b.Add(arm,.12f,0,0);
        for(int finger=0;finger<4;++finger)b.Chain(hand,3,.06f);
        const int thigh=b.Add(pelvis,0,-.05f,side?.14f:-.14f),leg=b.Chain(thigh,4,.38f);
        for(int toe=0;toe<3;++toe)b.Chain(leg,2,.07f);
    }
    b.Chain(pelvis,20,.12f); // tail
    b.Leaves(root,127-b.rig->count,.4f);
    return b.Done(127);
}
// Native syncModel composition of a local pose (the space retail evaluates).
void Compose(const Rig& rig,const bones::Trs* local,bones::Trs* model){
    for(unsigned i=0;i<rig.count;++i){const auto p=rig.parents[i];
        model[i]=p<0?local[i]:evaluated_pose::ComposeNativeModel(model[p],local[i]);model[i].t[3]=model[i].s[3]=0;}
}
// An animated pose: every joint up to `degrees` off its reference, a fraction
// of bones with translation tracks, root motion. phase moves it smoothly.
void Animate(const Rig& rig,uint32_t seed,float degrees,float phase,bones::Trs* model,float translationShare=.15f){
    std::mt19937 rng(seed);std::uniform_real_distribution<float> u(-1,1);
    std::vector<bones::Trs> local(rig.count);
    for(unsigned i=0;i<rig.count;++i){
        auto& l=local[i];l=rig.reference[i];
        float axis[3]={u(rng),u(rng),u(rng)};const float len=std::sqrt(axis[0]*axis[0]+axis[1]*axis[1]+axis[2]*axis[2])+1e-6f;
        const float amplitude=u(rng)*degrees*float(Pi/180),speed=1+u(rng);
        const float angle=amplitude*std::sin(phase*speed+float(i));
        float d[4]={axis[0]/len*std::sin(angle*.5f),axis[1]/len*std::sin(angle*.5f),axis[2]/len*std::sin(angle*.5f),std::cos(angle*.5f)};
        float q[4];bones::Mul(rig.reference[i].q,d,q);for(unsigned j=0;j<4;++j)l.q[j]=q[j];
        const bool track=(u(rng)*.5f+.5f)<translationShare;
        for(unsigned j=0;j<3;++j)l.t[j]+=track?.03f*u(rng)*std::sin(phase+float(j)):0.f;
        if(rig.parents[i]<0)for(unsigned j=0;j<3;++j)l.t[j]+=.4f*std::sin(phase*.7f+float(j));
    }
    Compose(rig,local.data(),model);
}
// ---- frames ----------------------------------------------------------------
npc_position::Epoch TestEpoch(){return {0x1122334455667788ULL,0x8877665544332211ULL,3,7};}
entity_path::Path TestPath(){entity_path::Path p;p.count=6;p.ids={0x4AF05BFE,0x7560F209,0x6B437243,0xCBB09D48,0x1571CE30,0xB360341C};return p;}
std::unique_ptr<npc_snapshot::Frame> MakeFrame(const Rig& rig,const bones::Trs* model,uint32_t sequence,uint64_t templateKey=2){
    auto f=std::make_unique<npc_snapshot::Frame>();const auto e=TestEpoch();
    f->binding={e.hostNonce,e.hostGeneration,npc_pose_wire::PathKey(TestPath()),templateKey,rig.key,12,npc_position::Manifest};
    f->hostTick=1000+sequence*50;f->maxHealth=6400;auto& p=f->presentation;p.health=6400;p.mode=1;p.posture=5;
    p.root[0]=12.5f;p.root[1]=-3.25f;p.root[2]=77.f;p.yaw=-1.75f;
    p.bones.sequence=sequence;p.bones.count=rig.count;
    for(unsigned i=0;i<rig.count;++i){p.bones.hash[i]=rig.hashes[i];p.bones.model[i]=model[i];}
    return f;
}
struct Errors {double angleDeg=0,positionM=0;};
Errors Compare(const bones::Frame& a,const bones::Frame& b){
    Errors e;assert(a.count==b.count);
    for(unsigned i=0;i<a.count;++i){const auto& x=a.model[i];const auto& y=b.model[i];
        double dot=0,nx=0,ny=0;for(unsigned j=0;j<4;++j){dot+=double(x.q[j])*y.q[j];nx+=double(x.q[j])*x.q[j];ny+=double(y.q[j])*y.q[j];}
        assert(dot>=0); // the sign bit keeps each quaternion in its source hemisphere
        const double c=(std::min)(1.0,std::fabs(dot)/std::sqrt(nx*ny));
        e.angleDeg=(std::max)(e.angleDeg,2*std::acos(c)*180/Pi);
        double d=0;for(unsigned j=0;j<3;++j)d+=(double(x.t[j])-y.t[j])*(double(x.t[j])-y.t[j]);
        e.positionM=(std::max)(e.positionM,std::sqrt(d));
        for(unsigned j=0;j<3;++j)assert(std::fabs(x.s[j]-y.s[j])<=pose_codec::ScaleTolerance*2);
    }
    return e;
}
bones::Trs scratch[bones::MaxBones];
struct Trip {size_t size=0;unsigned level=0;Errors errors;};
// Encode one frame, decode it on a separate rig copy, check every field.
Trip RoundTrip(const Rig& rig,const npc_snapshot::Frame& frame,uint32_t periodMs=50){
    std::vector<uint8_t> packet(npc_pose_wire::MaxPacket);npc_pose_wire::EncodeResult result;
    const auto n=npc_pose_wire::Encode(TestEpoch(),frame,rig,periodMs,scratch,packet.data(),packet.size(),&result);
    assert(n&&n<=1200&&n==result.size);
    std::vector<uint8_t> again(npc_pose_wire::MaxPacket);
    assert(npc_pose_wire::Encode(TestEpoch(),frame,rig,periodMs,scratch,again.data(),again.size())==n&&!memcmp(again.data(),packet.data(),n));
    auto receiverRig=std::make_unique<Rig>(rig); // the client's own copy of the rig
    auto out=std::make_unique<npc_snapshot::Frame>();npc_pose_wire::Header h;
    assert(npc_pose_wire::Decode(TestEpoch(),*receiverRig,packet.data(),n,*out,h));
    assert(out->binding==frame.binding&&out->hostTick==frame.hostTick&&out->maxHealth==frame.maxHealth);
    const auto& a=out->presentation;const auto& b=frame.presentation;
    assert(!memcmp(a.root,b.root,12)&&a.yaw==b.yaw&&a.health==b.health&&a.mode==b.mode&&a.posture==b.posture);
    assert(a.bones.sequence==b.bones.sequence&&a.bones.count==b.bones.count&&!memcmp(a.bones.hash,b.bones.hash,4*b.bones.count));
    assert(a.sight.valid==b.sight.valid&&!memcmp(&a.sight.upper,&b.sight.upper,12)&&!memcmp(&a.sight.lower,&b.sight.lower,12));
    assert(!memcmp(out->velocity,frame.velocity,12)&&out->action.revision==frame.action.revision&&out->action.SameTransition(frame.action)&&
           out->action.elapsedMs==frame.action.elapsedMs);
    assert(h.periodMs==(std::max)(10u,(periodMs?periodMs:50u)+9)/10*10||periodMs>1000);
    // Decoded values equal the encoder's closed-loop reconstruction.
    for(unsigned i=0;i<rig.count;++i){const auto& d=a.bones.model[i];
        for(unsigned j=0;j<3;++j)assert(d.t[j]==scratch[i].t[j]&&d.s[j]==scratch[i].s[j]);
        for(unsigned j=0;j<4;++j)assert(d.q[j]==scratch[i].q[j]);}
    Trip trip;trip.size=n;trip.level=result.level;trip.errors=Compare(a.bones,b.bones);
    assert(trip.errors.angleDeg<=result.stats.maxAngleRadians*180/Pi+1e-3&&trip.errors.positionM<=result.stats.maxPositionM+1e-6);
    return trip;
}
struct Summary {size_t maxSize=0,total=0;unsigned frames=0;Errors worst;};
void Note(Summary& s,const Trip& t){s.maxSize=(std::max)(s.maxSize,t.size);s.total+=t.size;++s.frames;
    s.worst.angleDeg=(std::max)(s.worst.angleDeg,t.errors.angleDeg);s.worst.positionM=(std::max)(s.worst.positionM,t.errors.positionM);}
void Report(const char* name,unsigned bones,const Summary& s,size_t legacy){
    std::printf("%-26s %3u bones: max %4zu B mean %4zu B (ANP1 %4zu B, %.1fx)  max error %.4f deg %.3f mm\n",name,bones,s.maxSize,
        s.total/s.frames,legacy,double(legacy)/double(s.total/s.frames),s.worst.angleDeg,s.worst.positionM*1000);
}
// ANP1: 152+60+16+44 per bone, 960-byte chunks with a 132-byte envelope each.
size_t LegacyBytes(unsigned bones){const size_t snapshot=228+44*size_t(bones);return snapshot+132*((snapshot+959)/960);}
// ---- tests -----------------------------------------------------------------
void RealRigs(){
    auto joe=RigFrom(pose_fixture::joeCount,pose_fixture::joeHashes,pose_fixture::joeParents,pose_fixture::joeReference);
    // The authored rig's widths: 11 bits for leaves, more where a joint carries a long chain.
    unsigned wide=0;for(unsigned i=0;i<joe->count;++i){assert(joe->bits[i]>=11&&joe->bits[i]<=15);wide+=joe->bits[i]>11;}
    assert(wide>0&&joe->bits[0]>=14);
    Summary real;
    for(unsigned k=0;k<pose_fixture::joePoseCount;++k){
        std::vector<bones::Trs> model(joe->count);for(unsigned i=0;i<joe->count;++i)model[i]=Row(pose_fixture::joePoses[k]+10*i);
        const auto trip=RoundTrip(*joe,*MakeFrame(*joe,model.data(),k+1));
        assert(trip.level==0&&trip.size<=500);Note(real,trip);
    }
    Report("Joe (real, twin dump)",joe->count,real,LegacyBytes(joe->count));
    assert(real.worst.angleDeg<AngleTightDeg&&real.worst.positionM<PositionTightM);
    Summary animated;
    for(uint32_t seed=1;seed<=40;++seed){std::vector<bones::Trs> model(joe->count);Animate(*joe,seed,40,seed*.37f,model.data());
        const auto trip=RoundTrip(*joe,*MakeFrame(*joe,model.data(),seed));assert(trip.level==0&&trip.size<=520);Note(animated,trip);}
    Report("Joe (animated +-40 deg)",joe->count,animated,LegacyBytes(joe->count));
    assert(animated.worst.angleDeg<AngleTightDeg&&animated.worst.positionM<PositionTightM);
    auto fp=RigFrom(pose_fixture::firstPersonCount,pose_fixture::firstPersonHashes,pose_fixture::firstPersonParents,pose_fixture::firstPersonReference);
    std::vector<bones::Trs> model(fp->count);for(unsigned i=0;i<fp->count;++i)model[i]=Row(pose_fixture::firstPersonPose+10*i);
    Summary first;Note(first,RoundTrip(*fp,*MakeFrame(*fp,model.data(),1)));
    Report("first person (real)",fp->count,first,LegacyBytes(fp->count));
    assert(first.maxSize<=520&&first.worst.angleDeg<AngleTightDeg&&first.worst.positionM<PositionTightM);
    auto full=RigFrom(pose_fixture::fullBodyCount,pose_fixture::fullBodyHashes,pose_fixture::fullBodyParents,pose_fixture::fullBodyReference);
    model.assign(full->count,{});for(unsigned i=0;i<full->count;++i)model[i]=Row(pose_fixture::fullBodyPose+10*i);
    Summary fullBody;const auto trip=RoundTrip(*full,*MakeFrame(*full,model.data(),1));Note(fullBody,trip);
    Report("full body (real)",full->count,fullBody,LegacyBytes(full->count));
    assert(trip.level==0&&fullBody.maxSize<=920&&fullBody.worst.angleDeg<AngleTightDeg&&fullBody.worst.positionM<PositionTightM);
}
void ProceduralRigs(){
    for(int which=0;which<2;++which){
        auto rig=which?AlienRig():HumanRig();Summary s;
        for(uint32_t seed=1;seed<=40;++seed){std::vector<bones::Trs> model(rig->count);Animate(*rig,seed*7+which,45,seed*.29f,model.data());
            const auto trip=RoundTrip(*rig,*MakeFrame(*rig,model.data(),seed,which?1:3));
            assert(trip.level==0&&trip.size<=(which?860u:760u));Note(s,trip);}
        Report(which?"Alien (procedural)":"human (procedural)",rig->count,s,LegacyBytes(rig->count));
        assert(s.worst.angleDeg<AngleTightDeg&&s.worst.positionM<PositionTightM);
        assert(s.worst.angleDeg<AngleBudgetDeg&&s.worst.positionM<PositionBudgetM);
    }
}
void ExactFieldsAndScale(){
    auto rig=HumanRig();std::vector<bones::Trs> model(rig->count);Animate(*rig,5,30,1,model.data());
    auto f=MakeFrame(*rig,model.data(),9,3);
    f->presentation.sight.valid=1;f->presentation.sight.upper={.1f,1.7f,-.2f};f->presentation.sight.lower={.05f,.9f,.3f};
    f->velocity[0]=1.5f;f->velocity[2]=-.25f;
    f->action.kind=npc_snapshot::Activity::Attack;f->action.revision=0x1234567890ULL;f->action.target=0xfeedULL;f->action.targetIncarnation=77;
    f->action.phase=65535;f->action.elapsedMs=3600000;f->presentation.health=0;f->action.kind=npc_snapshot::Activity::Dead;
    // Scale exceptions travel exactly; their children predict from them.
    f->presentation.bones.model[7].s[0]=1.25f;f->presentation.bones.model[40].s[2]=.5f;
    const auto trip=RoundTrip(*rig,*f,400);assert(trip.size<=1200);
    std::vector<uint8_t> packet(1200);
    const auto n=npc_pose_wire::Encode(TestEpoch(),*f,*rig,400,scratch,packet.data(),packet.size());
    assert(n&&(packet[5]&npc_pose_wire::FlagScale)&&(packet[5]&npc_pose_wire::FlagSight)&&(packet[5]&npc_pose_wire::FlagVelocity)&&
           (packet[5]&npc_pose_wire::FlagAction)&&packet[7]==40);
    // A pose without exceptions writes no scale flags at all.
    auto plain=MakeFrame(*rig,model.data(),10,3);
    assert(npc_pose_wire::Encode(TestEpoch(),*plain,*rig,50,scratch,packet.data(),packet.size())&&!(packet[5]&0x0F));
    // Period promise rounding and bounds.
    for(uint32_t period:{0u,10u,49u,51u,999u,1000u,5000u}){
        const auto m=npc_pose_wire::Encode(TestEpoch(),*plain,*rig,period,scratch,packet.data(),packet.size());assert(m);
        npc_pose_wire::Header h;assert(npc_pose_wire::Peek(packet.data(),m,h));
        assert(h.periodMs==(period==0?50:period>=1000?1000:(period+9)/10*10));
    }
}
void Refusals(){
    auto joe=RigFrom(pose_fixture::joeCount,pose_fixture::joeHashes,pose_fixture::joeParents,pose_fixture::joeReference);
    std::vector<bones::Trs> model(joe->count);for(unsigned i=0;i<joe->count;++i)model[i]=Row(pose_fixture::joePoses[0]+10*i);
    auto f=MakeFrame(*joe,model.data(),3);std::vector<uint8_t> packet(1200);
    const auto n=npc_pose_wire::Encode(TestEpoch(),*f,*joe,50,scratch,packet.data(),packet.size());assert(n);
    auto out=std::make_unique<npc_snapshot::Frame>();npc_pose_wire::Header h;
    // Every single-bit corruption is refused (checksum), never misread.
    for(size_t bit=0;bit<n*8;++bit){auto p=packet;p[bit/8]^=uint8_t(1u<<(bit%8));
        assert(!npc_pose_wire::Decode(TestEpoch(),*joe,p.data(),n,*out,h));}
    for(size_t size=0;size<n;++size)assert(!npc_pose_wire::Decode(TestEpoch(),*joe,packet.data(),size,*out,h));
    auto longer=packet;longer[n]=0;assert(!npc_pose_wire::Decode(TestEpoch(),*joe,longer.data(),n+1,*out,h));
    // Another epoch: either load generation, either nonce.
    for(int field=0;field<4;++field){auto e=TestEpoch();
        if(field==0)++e.hostNonce;else if(field==1)++e.clientNonce;else if(field==2)++e.hostGeneration;else ++e.clientGeneration;
        assert(!npc_pose_wire::Decode(e,*joe,packet.data(),n,*out,h));}
    // A receiver whose own rig differs (other key) never reads a bone.
    auto other=std::make_unique<pose_codec::Rig>(*joe);other->reference[5].t[0]+=.001f;assert(pose_codec::Prepare(*other)&&other->key!=joe->key);
    assert(!npc_pose_wire::Decode(TestEpoch(),*other,packet.data(),n,*out,h));
    // Same key but different derived widths (a divergent build): checksum refuses.
    auto widths=std::make_unique<pose_codec::Rig>(*joe);widths->bits[3]^=1;
    assert(!npc_pose_wire::Decode(TestEpoch(),*widths,packet.data(),n,*out,h));
    assert(npc_pose_wire::Decode(TestEpoch(),*joe,packet.data(),n,*out,h));
    // The encoder refuses frames that do not describe this epoch, rig or species.
    auto bad=MakeFrame(*joe,model.data(),3);bad->binding.rigKey^=1;assert(!npc_pose_wire::Encode(TestEpoch(),*bad,*joe,50,scratch,packet.data(),1200));
    bad=MakeFrame(*joe,model.data(),3);bad->presentation.bones.hash[4]^=1;assert(!npc_pose_wire::Encode(TestEpoch(),*bad,*joe,50,scratch,packet.data(),1200));
    bad=MakeFrame(*joe,model.data(),3);bad->binding.session^=1;assert(!npc_pose_wire::Encode(TestEpoch(),*bad,*joe,50,scratch,packet.data(),1200));
    bad=MakeFrame(*joe,model.data(),3,12);assert(!npc_pose_wire::Encode(TestEpoch(),*bad,*joe,50,scratch,packet.data(),1200));
    bad=MakeFrame(*joe,model.data(),3);bad->presentation.bones.model[2].q[3]=std::nanf("");assert(!npc_pose_wire::Encode(TestEpoch(),*bad,*joe,50,scratch,packet.data(),1200));
    const auto original=packet;
    assert(!npc_pose_wire::Encode(TestEpoch(),*f,*joe,50,scratch,packet.data(),200)); // no room: no partial datagram
    // Bit errors in the bone stream behind a valid checksum (a hostile or
    // broken sender): each decodes to a Valid frame or is refused, never more.
    std::mt19937 rng(7);unsigned decoded=0;
    for(unsigned trial=0;trial<3000;++trial){auto p=original;const size_t at=npc_pose_wire::HeaderBytes;
        for(unsigned k=1+rng()%2;k-->0;)p[at+rng()%(n-at)]^=uint8_t(1u<<(rng()%8));
        npc_position::Put(p.data()+68,npc_pose_wire::Checksum(*joe,p.data(),n),4);
        if(npc_pose_wire::Decode(TestEpoch(),*joe,p.data(),n,*out,h)){++decoded;assert(npc_snapshot::Valid(*out));}}
    std::printf("fuzzed checksum-valid streams: %u of 3000 decoded, all Valid\n",decoded);
    assert(decoded>100&&decoded<3000);
}
void PacketLossAndOrder(){
    auto rig=AlienRig();std::mt19937 rng(99);
    struct Sent {std::vector<uint8_t> bytes;uint32_t sequence=0;std::unique_ptr<npc_snapshot::Frame> frame;};
    std::vector<Sent> stream;
    for(uint32_t k=1;k<=150;++k){std::vector<bones::Trs> model(rig->count);Animate(*rig,4242,50,k*.05f,model.data(),.1f);
        Sent s;s.frame=MakeFrame(*rig,model.data(),k,1);s.sequence=k;s.bytes.resize(1200);
        const auto n=npc_pose_wire::Encode(TestEpoch(),*s.frame,*rig,50,scratch,s.bytes.data(),s.bytes.size());assert(n);
        s.bytes.resize(n);stream.push_back(std::move(s));}
    // 30% loss, 10% duplicates, adjacent reordering.
    std::vector<size_t> delivered;
    for(size_t i=0;i<stream.size();++i){if(rng()%10<3)continue;delivered.push_back(i);if(rng()%10==0)delivered.push_back(i);}
    for(size_t i=1;i<delivered.size();++i)if(rng()%10==0)std::swap(delivered[i-1],delivered[i]);
    npc_pose_wire::Receiver receiver;const auto& first=*stream.front().frame;assert(receiver.Begin(9,first.binding));
    uint32_t high=0;unsigned accepted=0,refused=0;auto out=std::make_unique<npc_snapshot::Frame>();npc_pose_wire::Header h;uint64_t now=1000;
    for(auto index:delivered){const auto& s=stream[index];now+=20;
        // Each datagram decodes alone: no state from any earlier packet is needed.
        assert(npc_pose_wire::Decode(TestEpoch(),*rig,s.bytes.data(),s.bytes.size(),*out,h)&&h.sequence==s.sequence);
        const auto error=Compare(out->presentation.bones,s.frame->presentation.bones);
        assert(error.angleDeg<AngleTightDeg&&error.positionM<PositionTightM);
        const bool newer=s.sequence>high;
        const auto result=receiver.Accept(9,*out,h.periodMs,now);
        assert((result==npc_pose_wire::Result::Complete)==newer);
        if(newer){high=s.sequence;++accepted;npc_snapshot::Frame latest;assert(receiver.Read(now,latest)&&latest.presentation.bones.sequence==high);}
        else ++refused;
    }
    assert(accepted>80&&refused>5);
    std::printf("loss/duplicate/reorder stream: %zu sent, %zu delivered, %u accepted, %u stale or duplicate refused\n",
        stream.size(),delivered.size(),accepted,refused);
}
void ReceiverRules(){
    auto rig=HumanRig();std::vector<bones::Trs> model(rig->count);Animate(*rig,3,20,0,model.data());
    auto f=MakeFrame(*rig,model.data(),5,3);npc_pose_wire::Receiver r;
    assert(!r.Begin(0,f->binding));auto unbound=f->binding;unbound.rigKey=0;assert(!r.Begin(9,unbound));
    assert(r.Begin(9,f->binding));
    assert(r.Accept(8,*f,50,100)==npc_pose_wire::Result::Rejected);           // sender
    auto other=MakeFrame(*rig,model.data(),5,3);other->binding.incarnation++;
    assert(r.Accept(9,*other,50,100)==npc_pose_wire::Result::Rejected);       // lifetime
    assert(r.Accept(9,*f,50,100)==npc_pose_wire::Result::Complete);
    assert(r.Accept(9,*f,50,110)==npc_pose_wire::Result::Rejected);           // duplicate cannot renew
    assert(r.Fresh(350)&&!r.Fresh(351)&&!r.Fresh(99));                        // 250 ms at 20 Hz
    auto older=MakeFrame(*rig,model.data(),4,3);assert(r.Accept(9,*older,50,120)==npc_pose_wire::Result::Rejected);
    auto slow=MakeFrame(*rig,model.data(),6,3);assert(r.Accept(9,*slow,400,130)==npc_pose_wire::Result::Complete);
    assert(r.PeriodMs()==400&&r.Fresh(130+850)&&!r.Fresh(130+851));          // a 2.5 Hz promise: 850 ms
    auto rewind=MakeFrame(*rig,model.data(),7,3);rewind->hostTick=100;assert(r.Accept(9,*rewind,50,140)==npc_pose_wire::Result::Rejected);
    assert(r.Accept(9,*f,50,90)==npc_pose_wire::Result::Rejected);            // local clock went back
    auto dead=MakeFrame(*rig,model.data(),8,3);dead->presentation.health=0;dead->action.kind=npc_snapshot::Activity::Dead;dead->action.revision=1;
    assert(r.Accept(9,*dead,50,150)==npc_pose_wire::Result::Complete);
    auto alive=MakeFrame(*rig,model.data(),9,3);alive->action=dead->action;alive->action.kind=npc_snapshot::Activity::Idle;alive->action.revision=2;
    assert(r.Accept(9,*alive,50,160)==npc_pose_wire::Result::Rejected);       // death latches
    auto wrap=MakeFrame(*rig,model.data(),0xFFFFFFFF,3);npc_pose_wire::Receiver w;assert(w.Begin(9,wrap->binding));
    assert(w.Accept(9,*wrap,50,10)==npc_pose_wire::Result::Complete);
    auto next=MakeFrame(*rig,model.data(),1,3);next->hostTick=wrap->hostTick+50;assert(w.Accept(9,*next,50,20)==npc_pose_wire::Result::Complete);
    // Receive windows: exactly the historical 250/100 ms up to a 100 ms period.
    using namespace npc_pose_wire;
    assert(ReceiveWindowMs(0)==250&&ReceiveWindowMs(100)==250&&HoldWindowMs(0)==100&&HoldWindowMs(70)==100);
    assert(ReceiveWindowMs(200)==450&&HoldWindowMs(200)==350&&ReceiveWindowMs(400)==850&&HoldWindowMs(400)==750);
    assert(ReceiveWindowMs(600)==1000&&ReceiveWindowMs(5000)==1000);
}
void PrecisionLevels(){
    // A rig beyond any retail NPC: 250 bones in ten long chains. Precision
    // steps down (fewer rotation bits) until one datagram holds the pose.
    Builder b(250);int last=b.Add(-1,0,0,0);
    for(int chain=0;chain<10;++chain){last=b.Add(0,0,.5f,0);b.Chain(last,23,.05f);}
    while(b.rig->count<250)b.Add(0,.1f,.1f,.1f);
    auto rig=b.Done(250);std::vector<bones::Trs> model(rig->count);Animate(*rig,11,60,1,model.data(),0);
    const auto trip=RoundTrip(*rig,*MakeFrame(*rig,model.data(),1,4));
    std::printf("250-bone stress rig: level %u, %zu B, %.3f deg, %.3f mm\n",trip.level,trip.size,trip.errors.angleDeg,trip.errors.positionM*1000);
    // Level n removes n bits per component: leaves reach 0.27 deg at level 2,
    // 0.55 deg at 3. Positions stay closed-loop.
    const double levelBound=pose_codec::RotationStepRadians(pose_codec::MinRotationBits-trip.level)*180/Pi;
    assert(trip.level>=1&&trip.size<=1200&&trip.errors.angleDeg<=levelBound*1.01&&trip.errors.positionM<PositionBudgetM);
    // Every bone far from its prediction: no level fits; nothing is sent.
    for(unsigned i=0;i<rig->count;++i)for(unsigned j=0;j<3;++j)model[i].t[j]=float(int(i%7)-3)*3.9f+float(j);
    std::vector<uint8_t> packet(1200);
    assert(!npc_pose_wire::Encode(TestEpoch(),*MakeFrame(*rig,model.data(),2,4),*rig,50,scratch,packet.data(),packet.size()));
}
void RatePolicy(){
    using namespace npc_pose_rate;Input in;
    assert(PeriodMs(in)==200);                                 // unknown distance: the near tier, idle
    in.changeRadians=1;assert(PeriodMs(in)==50);in.changeRadians=0;
    in.distanceKnown=true;in.distanceM=5;assert(PeriodMs(in)==200); // near, idle
    in.changeRadians=.01f;assert(PeriodMs(in)==50);            // near, a joint moved 0.57 deg
    in.changeRadians=0;in.changeM=.005f;assert(PeriodMs(in)==50);
    in.changeM=0;in.distanceM=20;assert(PeriodMs(in)==300);in.changeRadians=.02f;assert(PeriodMs(in)==100);
    in.distanceM=50;assert(PeriodMs(in)==400);in.changeRadians=.04f;assert(PeriodMs(in)==200);
    in.distanceM=5;in.hidden=true;in.changeRadians=0;assert(PeriodMs(in)==400);
    in.urgent=true;assert(PeriodMs(in)==50&&!Idle(in));
    // Never promise faster than this host's own frames can send.
    Input slow;slow.changeRadians=1;slow.frameMs=123;assert(PeriodMs(slow)==130);slow.frameMs=5000;assert(PeriodMs(slow)==400);
    slow.distanceKnown=true;slow.distanceM=100;assert(PeriodMs(slow)==400);slow.distanceM=std::nanf("");assert(TierOf(slow)==0);
    assert(Due(false,0,0,0,400));
    assert(!Due(true,1170,1000,200,200)&&Due(true,1175,1000,200,200));     // half a tick of slack
    assert(Due(true,1030,1000,400,50));                                    // a faster new period is due at once
    assert(!Due(true,1100,1000,200,400)&&Due(true,1180,1000,200,400));     // a slower one keeps the last promise
    std::vector<bones::Trs> a(3),c(3);float rad=0,m=0;Change(a.data(),c.data(),3,rad,m);assert(rad==0&&m==0);
    c[1].q[0]=std::sin(.5f*float(Pi/180));c[1].q[3]=std::cos(.5f*float(Pi/180));c[2].t[1]=.003f;
    Change(a.data(),c.data(),3,rad,m);assert(std::fabs(rad-float(Pi/180))<1e-4f&&std::fabs(m-.003f)<1e-6f);
}
void Bandwidth(){
    // Host upload of the pose stream alone, bytes per second (UDP/Steam framing excluded).
    auto joe=RigFrom(pose_fixture::joeCount,pose_fixture::joeHashes,pose_fixture::joeParents,pose_fixture::joeReference);
    auto alien=AlienRig();size_t joeBytes=0,alienBytes=0;
    for(uint32_t seed=1;seed<=20;++seed){std::vector<bones::Trs> model(joe->count);Animate(*joe,seed,40,seed*.3f,model.data());
        std::vector<uint8_t> packet(1200);joeBytes+=npc_pose_wire::Encode(TestEpoch(),*MakeFrame(*joe,model.data(),seed),*joe,50,scratch,packet.data(),1200);
        model.assign(alien->count,{});Animate(*alien,seed,45,seed*.3f,model.data());
        alienBytes+=npc_pose_wire::Encode(TestEpoch(),*MakeFrame(*alien,model.data(),seed,1),*alien,50,scratch,packet.data(),1200);}
    joeBytes/=20;alienBytes/=20;
    const double before=8*20.0*LegacyBytes(72)+20.0*LegacyBytes(127);
    const double codec=8*20.0*joeBytes+20.0*alienBytes;
    // A TECH_COMMS mix: 2 Joes near and moving (20 Hz), 2 near idle (5 Hz),
    // 2 mid moving (10 Hz), 2 far idle (2.5 Hz); the Alien near and moving.
    const double mixed=joeBytes*(2*20.0+2*5+2*10+2*2.5)+alienBytes*20.0;
    std::printf("pose upload, 8 Joes + Alien: ANP1 %.0f B/s (%u+%u datagrams/s) -> ANP2 at 20 Hz %.0f B/s (%.1fx, 180 datagrams/s) "
        "-> with cadence mix %.0f B/s (%.1fx)\n",before,unsigned(8*20*4),unsigned(20*7),codec,before/codec,mixed,before/mixed);
    assert(before/codec>=7.0&&before/mixed>=12.0);
}
}
int main(){
    std::setvbuf(stdout,nullptr,_IONBF,0); // keep progress lines ahead of an assertion
    RealRigs();ProceduralRigs();ExactFieldsAndScale();Refusals();PacketLossAndOrder();ReceiverRules();PrecisionLevels();RatePolicy();Bandwidth();
    std::puts("pose codec: real and procedural rigs within 0.14 deg / 0.7 mm (budget 0.5 deg / 1 mm), one datagram per pose, corruption/epoch/rig refusal, loss independence, receiver order and death rules, cadence policy passed");
}
