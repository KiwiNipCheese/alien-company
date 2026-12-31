#pragma once
#include "game/full_player_input.h"
#include "game/full_player_equipment.h"
#include "game/full_player_heal.h"
#include "net/session_timeouts.h"
#include "net/frame_window.h"
#include <cstdint>
#include <cstring>
#include <cmath>

namespace aimp::player_wire {
constexpr uint32_t Magic=0x31524C50; // PLR1, distinct from legacy camera poses.
// Baseline = State plus the sender's own native HP/maximum (u16 each at 196):
// the host's copy of the client is constructed at full HP, and lane 1 must
// start from the client's loaded HP, not from that default (SendHealth seed).
// State 196..251: the traversal cue (serial u16, index u8, kind u8, leaf u32, 3x4 matrix; a World cue: parent u32, time f32 for the matrix).
// State 46: hidden (own_acts_policy.h PackHidden), 47: its place (1 + catalogue number); 125: torch level; 126: scripted protection bits (<= 7).
constexpr unsigned HeaderBytes=40, StateBytes=252, BaselineBytes=256, EquipmentBytes=940, HealthBytes=64, MedicalBytes=68, MaxBytes=940;
// Continuous State/Baseline: the sender sends only its newest capture, at most
// frame_window::SourceAge(kStateSendFloorMs, its own frame) old (100 ms at 15+
// fps). The codec admits the largest such age; the receiver's movement lease
// (Receiver::Accept) judges freshness.
constexpr uint32_t kStateSendFloorMs=100;
constexpr uint32_t kStateMaxAgeMs=frame_window::SourceAge(kStateSendFloorMs,frame_window::kMaxFrameMs);
enum class Kind:uint8_t {Hello=1,Ack=2,State=3,Baseline=4,Applied=5,Transition=6,TransitionApplied=7,Equipment=8,EquipmentApplied=9,Health=10,HealthApplied=11,TransitionRetired=12,PairedHold=13,TransitionRetireRequest=14,HealthDrainComplete=15,ScriptedHold=16,ScriptedRetireRequest=17,Medical=18,MedicalApplied=19};
inline bool Medical(Kind k){return k==Kind::Medical||k==Kind::MedicalApplied;}
inline bool RetiresInput(Kind k){return k==Kind::TransitionRetireRequest||k==Kind::ScriptedRetireRequest;}
inline bool HoldsInput(Kind k){return k==Kind::PairedHold||k==Kind::ScriptedHold;}
inline bool Snapshot(Kind k){return k==Kind::State||k==Kind::Baseline;}
inline bool CarriesState(Kind k){return Snapshot(k)||k==Kind::Transition;}
inline unsigned Size(Kind k){return k==Kind::Baseline?BaselineBytes:CarriesState(k)?StateBytes:(k==Kind::Equipment?EquipmentBytes:(Medical(k)?MedicalBytes:((k==Kind::Health||k==Kind::HealthApplied)?HealthBytes:(HoldsInput(k)?44:HeaderBytes))));}
struct Epoch {
    uint64_t session=0;uint32_t generation=0;
    bool Valid()const{return session&&generation;}
    bool operator==(const Epoch&)const=default;
};
struct Packet {
    Kind kind=Kind::Hello;Epoch source{},target{};
    full_player_input::Frame input{};
    float root[3]{};bool rootValid=false;uint16_t ageMs=0;
    // State dependency, Transition's contiguous revision, or cumulative ack.
    uint32_t revision=0;
    uint32_t equipmentRevision=0;
    FullPlayerEquipmentState equipment{};
    FullPlayerHealEvent medical{};
    uint32_t healthCapturedMs=0,health=0,maximumHealth=0;uint8_t healthLane=0;bool terminalHealth=false;
    bool pairedHeld=false;uint32_t holdRevision=0;
};
inline void Put(uint8_t* p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)p[i]=uint8_t(v>>(8*i));}
inline uint64_t Get(const uint8_t* p,unsigned n){uint64_t v=0;for(unsigned i=0;i<n;++i)v|=uint64_t(p[i])<<(8*i);return v;}
inline void Float(uint8_t* p,float f){uint32_t v;std::memcpy(&v,&f,4);Put(p,v,4);}
inline float Float(const uint8_t* p){uint32_t v=uint32_t(Get(p,4));float f;std::memcpy(&f,&v,4);return f;}
inline bool Valid(const Packet& p){
    if(!p.source.Valid())return false;
    if(p.kind==Kind::Hello)return !p.target.session&&!p.target.generation&&!p.revision;
    if(!p.target.Valid())return false;
    if(p.kind==Kind::Ack||p.kind==Kind::Applied)return !p.revision;
    // Ordered, acknowledged events carry their source age up to the shared
    // ordered-event window; continuous State keeps kStateMaxAgeMs below.
    if(Medical(p.kind))return p.revision==p.medical.revision&&p.ageMs<=session_timeouts::kOrderedEventMaxAgeMs&&FullPlayerHealValid(p.medical);
    if(RetiresInput(p.kind)||p.kind==Kind::HealthDrainComplete)return p.revision&&p.holdRevision;
    if(p.kind==Kind::TransitionApplied||p.kind==Kind::TransitionRetired||
       HoldsInput(p.kind)||p.kind==Kind::EquipmentApplied)return p.revision!=0;
    if(p.kind==Kind::Health||p.kind==Kind::HealthApplied)return p.revision&&p.healthLane<2&&p.ageMs<=session_timeouts::kOrderedEventMaxAgeMs&&
        p.maximumHealth&&p.maximumHealth<=65535&&p.health<=p.maximumHealth;
    if(p.kind==Kind::Equipment){
        return p.equipment.revision==p.revision&&p.ageMs<=session_timeouts::kOrderedEventMaxAgeMs&&FullPlayerEquipmentValid(p.equipment);
    }
    if(!CarriesState(p.kind)||p.ageMs>(p.kind==Kind::Transition?session_timeouts::kOrderedEventMaxAgeMs:kStateMaxAgeMs)||!p.rootValid||
       (p.kind==Kind::Transition&&!p.revision)||(p.kind==Kind::Baseline&&p.revision)||
       !full_player_input::Valid(p.input,p.source.generation,p.input.capturedMs))return false;
    // Only a Baseline reports HP: unknown (0/0) or a living value within its maximum.
    if(p.kind==Kind::Baseline?(p.maximumHealth>65535||p.health>p.maximumHealth||(p.maximumHealth&&!p.health)):
       (p.health||p.maximumHealth))return false;
    for(float v:p.root)if(!std::isfinite(v)||std::abs(v)>100000)return false;
    return true;
}
inline unsigned Encode(const Packet& p,uint8_t* out,unsigned capacity){
    const unsigned size=Size(p.kind);
    if(!out||capacity<size||!Valid(p))return 0;
    std::memset(out,0,size);Put(out,Magic,4);out[4]=4;out[5]=uint8_t(p.kind);
    Put(out+8,p.source.session,8);Put(out+16,p.source.generation,4);
    Put(out+20,p.target.session,8);Put(out+28,p.target.generation,4);
    if(CarriesState(p.kind)){
        Put(out+32,p.input.sequence,4);Put(out+36,p.revision,4);Put(out+40,p.input.capturedMs,4);Put(out+44,p.ageMs,2);
        out[46]=p.input.hidden;out[47]=p.input.hidingSpot;
        std::memcpy(out+48,p.input.actions,41);out[89]=p.input.enabled;out[90]=p.input.direction;out[91]=p.rootValid;
        Float(out+92,p.input.lateral);Float(out+96,p.input.forward);Float(out+100,p.input.magnitude);Float(out+104,p.input.heading);
        for(unsigned i=0;i<3;++i)Float(out+108+4*i,p.root[i]);
        Put(out+120,p.equipmentRevision,4);
        const auto& a=p.input.aim;out[124]=a.valid;out[125]=p.input.torch;out[126]=p.input.protection;out[127]=p.input.peek;
        const float aim[]={a.bodyYaw,a.cameraOffset[0],a.cameraOffset[1],a.cameraOffset[2],
            a.direction[0],a.direction[1],a.direction[2],a.distance,a.headPitch,a.headYaw,
            a.look[0],a.look[1],a.recoil[0],a.recoil[1]};
        for(unsigned i=0;i<14;++i)Float(out+128+4*i,aim[i]);
        for(unsigned i=0;i<3;++i)Float(out+184+4*i,a.throwOffset[i]);
        const auto& t=p.input.traversal;Put(out+196,t.serial,2);out[198]=t.index;out[199]=t.kind;Put(out+200,t.leaf,4);
        if(t.kind){Put(out+204,t.parent,4);Float(out+208,t.time);for(unsigned i=0;i<6;++i)Float(out+212+4*i,t.hands[i]);}else for(unsigned i=0;i<12;++i)Float(out+204+4*i,t.matrix[i]);
        if(p.kind==Kind::Baseline){Put(out+252,p.health,2);Put(out+254,p.maximumHealth,2);}
    }else if(p.kind==Kind::Equipment){
        Put(out+32,p.revision,4);Put(out+40,p.equipment.capturedMs,4);
        out[44]=p.equipment.presentMask;out[45]=p.equipment.selected;out[46]=p.equipment.enabled;
        for(unsigned i=0;i<7;++i)Put(out+48+4*i,p.equipment.ammo[i],4);
        Put(out+76,p.equipment.afterTransitionRevision,4);Put(out+80,p.ageMs,2);
        for(unsigned i=0;i<7;++i)Put(out+84+4*i,p.equipment.ammoKind[i],4);
        out[112]=p.equipment.reserveCount;
        for(unsigned i=0;i<p.equipment.reserveCount;++i){const auto& r=p.equipment.reserves[i];
            Put(out+116+16*i,r.itemKey,4);Put(out+120+16*i,r.weaponKey,4);
            Put(out+124+16*i,r.kind,4);Put(out+128+16*i,r.count,4);
        }
        out[628]=p.equipment.materialCount;
        for(unsigned i=0;i<p.equipment.materialCount;++i){const auto& m=p.equipment.materials[i];Put(out+632+8*i,m.itemKey,4);Put(out+636+8*i,m.count,4);}
        out[760]=p.equipment.gatingToolMask;
        for(unsigned i=0;i<8;++i)Put(out+764+4*i,p.equipment.gatingToolLevel[i],4);
        out[796]=p.equipment.held.count;out[797]=p.equipment.held.flags;Put(out+800,p.equipment.held.itemKey,4);
        for(unsigned i=0;i<p.equipment.held.count;++i){Put(out+804+8*i,p.equipment.held.items[i].key,4);Put(out+808+8*i,p.equipment.held.items[i].count,4);}
        Float(out+932,p.equipment.held.remainingSeconds);
        Put(out+936,p.equipment.afterMedicalRevision,4);
    }else if(Medical(p.kind)){
        Put(out+32,p.revision,4);Put(out+40,p.medical.sourceMs,4);Put(out+44,p.medical.itemKey,4);
        Put(out+48,p.medical.beforeCount,4);Put(out+52,p.medical.equipmentRevision,4);
        Put(out+56,p.medical.afterTransitionRevision,4);Put(out+60,p.medical.recipeLevel,4);Put(out+64,p.ageMs,2);
    }else if(p.kind==Kind::Health||p.kind==Kind::HealthApplied){
        Put(out+32,p.revision,4);Put(out+40,p.healthCapturedMs,4);out[44]=p.healthLane;out[45]=p.terminalHealth;
        Put(out+48,p.health,4);Put(out+52,p.maximumHealth,4);Put(out+56,p.ageMs,2);
    }else{Put(out+32,p.revision,4);if(HoldsInput(p.kind))out[40]=p.pairedHeld;
        if(RetiresInput(p.kind)||p.kind==Kind::HealthDrainComplete)Put(out+36,p.holdRevision,4);}
    return size;
}
inline bool Decode(const uint8_t* in,unsigned size,Packet& out){
    out={};if(!in||size<HeaderBytes||Get(in,4)!=Magic||in[4]!=4||in[6]||in[7])return false;
    Packet p;p.kind=Kind(in[5]);p.source={Get(in+8,8),uint32_t(Get(in+16,4))};p.target={Get(in+20,8),uint32_t(Get(in+28,4))};
    if(size!=Size(p.kind))return false;
    if(CarriesState(p.kind)){
        if(!own_acts::HiddenValid(in[46],in[47])||in[91]>1)return false;
        p.input.hidden=in[46];p.input.hidingSpot=in[47];
        p.input.generation=p.source.generation;p.input.sequence=uint32_t(Get(in+32,4));
        p.revision=uint32_t(Get(in+36,4));
        p.input.capturedMs=uint32_t(Get(in+40,4));p.ageMs=uint16_t(Get(in+44,2));
        std::memcpy(p.input.actions,in+48,41);p.input.enabled=in[89];p.input.direction=in[90];p.rootValid=in[91]!=0;
        p.input.lateral=Float(in+92);p.input.forward=Float(in+96);p.input.magnitude=Float(in+100);p.input.heading=Float(in+104);
        for(unsigned i=0;i<3;++i)p.root[i]=Float(in+108+4*i);
        p.equipmentRevision=uint32_t(Get(in+120,4));
        if(in[125]>1||in[126]>7||in[127]>15)return false;
        p.input.torch=in[125];p.input.protection=in[126];p.input.peek=in[127];
        auto& a=p.input.aim;a.valid=in[124];a.bodyYaw=Float(in+128);
        for(unsigned i=0;i<3;++i){a.cameraOffset[i]=Float(in+132+4*i);a.direction[i]=Float(in+144+4*i);}
        a.distance=Float(in+156);a.headPitch=Float(in+160);a.headYaw=Float(in+164);
        a.look[0]=Float(in+168);a.look[1]=Float(in+172);a.recoil[0]=Float(in+176);a.recoil[1]=Float(in+180);
        for(unsigned i=0;i<3;++i)a.throwOffset[i]=Float(in+184+4*i);
        if(in[199]>full_player_input::TraversalCue::WorldEnd)return false;
        auto& t=p.input.traversal;t.serial=uint16_t(Get(in+196,2));t.index=in[198];t.leaf=uint32_t(Get(in+200,4));t.kind=in[199];
        if(t.kind){t.parent=uint32_t(Get(in+204,4));t.time=Float(in+208);for(unsigned i=0;i<6;++i)t.hands[i]=Float(in+212+4*i);}else for(unsigned i=0;i<12;++i)t.matrix[i]=Float(in+204+4*i);
        if(p.kind==Kind::Baseline){p.health=uint32_t(Get(in+252,2));p.maximumHealth=uint32_t(Get(in+254,2));}
    }else{
        if(RetiresInput(p.kind)||p.kind==Kind::HealthDrainComplete)p.holdRevision=uint32_t(Get(in+36,4));
        else if(Get(in+36,4))return false;
        p.revision=uint32_t(Get(in+32,4));
        if(p.kind==Kind::Equipment){
            if(in[47]||in[82]||in[83]||in[113]||in[114]||in[115]||in[629]||in[630]||in[631]||in[761]||in[762]||in[763]||in[798]||in[799])return false;
            p.equipment.revision=p.revision;p.equipment.capturedMs=uint32_t(Get(in+40,4));
            p.equipment.presentMask=in[44];p.equipment.selected=in[45];p.equipment.enabled=in[46];
            for(unsigned i=0;i<7;++i)p.equipment.ammo[i]=uint32_t(Get(in+48+4*i,4));
            p.equipment.afterTransitionRevision=uint32_t(Get(in+76,4));p.ageMs=uint16_t(Get(in+80,2));
            for(unsigned i=0;i<7;++i)p.equipment.ammoKind[i]=uint32_t(Get(in+84+4*i,4));
            p.equipment.reserveCount=in[112];
            for(unsigned i=0;i<FullPlayerEquipmentReserveKinds;++i){auto& r=p.equipment.reserves[i];
                r.itemKey=uint32_t(Get(in+116+16*i,4));r.weaponKey=uint32_t(Get(in+120+16*i,4));
                r.kind=uint32_t(Get(in+124+16*i,4));r.count=uint32_t(Get(in+128+16*i,4));
            }
            p.equipment.materialCount=in[628];
            for(unsigned i=0;i<FullPlayerEquipmentMaterialKinds;++i){auto& m=p.equipment.materials[i];m.itemKey=uint32_t(Get(in+632+8*i,4));m.count=uint32_t(Get(in+636+8*i,4));}
            p.equipment.gatingToolMask=in[760];for(unsigned i=0;i<8;++i)p.equipment.gatingToolLevel[i]=uint32_t(Get(in+764+4*i,4));
            p.equipment.held.count=in[796];p.equipment.held.flags=in[797];p.equipment.held.itemKey=uint32_t(Get(in+800,4));
            for(unsigned i=0;i<FullPlayerHeldKinds;++i){p.equipment.held.items[i].key=uint32_t(Get(in+804+8*i,4));p.equipment.held.items[i].count=uint32_t(Get(in+808+8*i,4));}
            p.equipment.held.remainingSeconds=Float(in+932);
            p.equipment.afterMedicalRevision=uint32_t(Get(in+936,4));
        }else if(Medical(p.kind)){
            if(in[66]||in[67])return false;p.medical.revision=p.revision;p.medical.sourceMs=uint32_t(Get(in+40,4));
            p.medical.itemKey=uint32_t(Get(in+44,4));p.medical.beforeCount=uint32_t(Get(in+48,4));
            p.medical.equipmentRevision=uint32_t(Get(in+52,4));p.medical.afterTransitionRevision=uint32_t(Get(in+56,4));
            p.medical.recipeLevel=uint32_t(Get(in+60,4));p.ageMs=uint16_t(Get(in+64,2));
        }else if(HoldsInput(p.kind)){
            if(in[40]>1||Get(in+41,3))return false;p.pairedHeld=in[40]!=0;
        }else if(p.kind==Kind::Health||p.kind==Kind::HealthApplied){
            if(in[45]>1||in[46]||in[47]||Get(in+58,6))return false;
            p.terminalHealth=in[45]!=0;
            p.healthCapturedMs=uint32_t(Get(in+40,4));p.healthLane=in[44];
            p.health=uint32_t(Get(in+48,4));p.maximumHealth=uint32_t(Get(in+52,4));p.ageMs=uint16_t(Get(in+56,2));
        }
    }
    if(!Valid(p))return false;out=p;return true;
}
// Admission is local (lobby + load barrier). An unacknowledged Hello cannot
// establish an incarnation or construct a native body. Ack echoes our nonce.
struct Receiver {
    uint64_t peer=0;Epoch local{},remote{};uint32_t sequence=0;
    bool bound=false,restartRequired=false,baselineReceived=false,clockReady=false;
    uint32_t clockSource=0,clockLocal=0,acceptedAge=0,lastSource=0;
    uint32_t transitionRevision=0,transitionSequence=0,transitionSource=0;
    // The peer's frame as its State stream shows it: source-clock spacing of
    // accepted samples and their declared capture->send age. leaseMs is the
    // movement lease of the latest accepted sample (frame_window::Lease).
    frame_window::Recent peerFrames,peerAges;uint32_t leaseMs=0;
    // Two PCs never share a clock (npc_timeline::Clock has the full story).
    // MapAge re-anchors only on an EARLIER arrival, so a peer clock slower than
    // ours (10-100 ppm) or a slower route (direct -> Steam relay) makes every
    // State later than the anchor until the lease refuses them all (client movement refused on the host after 36-71 min at 50-100 ppm, for
    // good after a +250 ms route change). The movement State stream (20 Hz,
    // unreliable) is min-filtered: after kClockWindowMs with at least
    // kClockWindowSamples in-order States, if even the least delayed one was
    // more than kClockDeadbandMs later than the anchor, the anchor moves later
    // by the excess, at most kClockStepMs per window (the deadband is jitter and
    // frame-quantized receipt, which the next early arrival would take back
    // anyway). Refused States count (a route change that pushed every sample
    // past the lease is exactly what must be corrected); ordered events and
    // interaction admissions never feed the window, and any earlier arrival
    // (MapAge's re-anchor) restarts it.
    static constexpr uint32_t kClockWindowMs=2000,kClockWindowSamples=10,kClockStepMs=250,kClockDeadbandMs=10;
    uint32_t clockWindowStart=0,clockWindowCount=0;int32_t clockWindowExtra=0;
    uint32_t clockLater=0,clockLaterMs=0; // diagnostics: later re-anchors and their total
    void Begin(uint64_t id,Epoch epoch){*this={};peer=id;local=epoch;}
    bool Acknowledge(uint64_t sender,const Packet& p){
        if(!peer||sender!=peer||p.kind!=Kind::Ack||!(p.target==local)||!Valid(p)||restartRequired)return false;
        if(bound&&!(p.source==remote)){restartRequired=true;return false;}
        remote=p.source;bound=true;return true;
    }
    bool Matches(uint64_t sender,const Packet& p)const{
        return bound&&!restartRequired&&sender==peer&&p.source==remote&&p.target==local&&Valid(p);
    }
    // limit: the movement lease for continuous input (Accept); ordered events
    // pass the shared kOrderedEventMaxAgeMs window (session_timeouts.h).
    bool MapAge(uint32_t captured,uint32_t age,uint32_t now,uint32_t limit=full_player_input::kMovementLeaseMs){
        if(clockReady){
            const int32_t excess=int32_t(now-clockLocal)-int32_t(captured-clockSource);
            // A mapped source timeline measures additional transit delay after
            // admission. Constant initial transit is unknown without clock sync.
            if(excess>int32_t(limit))return false;
            acceptedAge=excess>int32_t(age)?uint32_t(excess):age;
            if(excess<int32_t(age)){clockSource=captured;clockLocal=now-age;clockWindowCount=0;}
        }else{clockReady=true;clockSource=captured;clockLocal=now-age;acceptedAge=age;clockWindowCount=0;}
        return acceptedAge<=limit;
    }
    // One in-order movement State's transit beyond the anchor (the window above).
    void ObserveTransit(uint32_t captured,uint32_t age,uint32_t now){
        if(!clockReady)return;
        const int32_t extra=int32_t(now-clockLocal)-int32_t(captured-clockSource)-int32_t(age);
        if(!clockWindowCount){clockWindowStart=now;clockWindowExtra=extra;}else if(extra<clockWindowExtra)clockWindowExtra=extra;
        if(++clockWindowCount<kClockWindowSamples||uint32_t(now-clockWindowStart)<kClockWindowMs)return;
        clockWindowCount=0;const int64_t beyond=int64_t(clockWindowExtra)-int64_t(kClockDeadbandMs);if(beyond<=0)return;
        const auto step=uint32_t((std::min)(beyond,int64_t(kClockStepMs)));
        clockLocal+=step;++clockLater;clockLaterMs+=step;
    }
    // localFrameMs: this receiver's longest recent frame (frame_window::LocalFrameMs).
    // The admission limit is the sample's movement lease: the 250 ms floor at
    // 20+ fps on both ends, stretched only by the peer's measured frame spacing
    // and send age and by our own frame, never by transit delay.
    bool Accept(uint64_t sender,const Packet& p,uint32_t now,uint32_t localFrameMs=0){
        if(!Matches(sender,p)||!Snapshot(p.kind))return false;
        if(!baselineReceived&&p.kind!=Kind::Baseline)return false;
        if(sequence&&int32_t(p.input.sequence-sequence)<=0)return false;
        if(clockReady&&int32_t(p.input.capturedMs-lastSource)<0)return false;
        ObserveTransit(p.input.capturedMs,p.ageMs,now);
        auto frames=peerFrames,ages=peerAges;
        if(baselineReceived)frames.Add(p.input.capturedMs-lastSource);
        ages.Add(p.ageMs,frame_window::kSourceAgeMaxMs);
        const auto lease=frame_window::Lease(full_player_input::kMovementLeaseMs,frames.Max(),ages.Max(),localFrameMs);
        if(!MapAge(p.input.capturedMs,p.ageMs,now,lease))return false;
        sequence=p.input.sequence;lastSource=p.input.capturedMs;baselineReceived=true;
        peerFrames=frames;peerAges=ages;leaseMs=lease;return true;
    }
    bool AcceptTransition(uint64_t sender,const Packet& p,uint32_t now){
        // A sender clamps an expired edge's declared age to the window (codec
        // bound). Such an edge is retired, never admitted: a clamped age must
        // not rebase the shared input clock through MapAge.
        if(!Matches(sender,p)||!baselineReceived||p.kind!=Kind::Transition||p.revision!=transitionRevision+1||
           p.ageMs>=session_timeouts::kOrderedEventMaxAgeMs||
           (transitionSequence&&int32_t(p.input.sequence-transitionSequence)<=0)||
           (transitionRevision&&int32_t(p.input.capturedMs-transitionSource)<0)||
           !MapAge(p.input.capturedMs,p.ageMs,now,session_timeouts::kOrderedEventMaxAgeMs))return false;
        transitionRevision=p.revision;transitionSequence=p.input.sequence;transitionSource=p.input.capturedMs;return true;
    }
    // Used after the exact native paired owner declares input superseded, and
    // for an in-order edge older than the ordered-event window (a stall on
    // either side). Stale samples may be retired, never refreshed/applied.
    // No clock mutation.
    bool RetireTransition(uint64_t sender,const Packet& p){
        if(!Matches(sender,p)||!baselineReceived||p.kind!=Kind::Transition||p.revision!=transitionRevision+1||
           (transitionSequence&&int32_t(p.input.sequence-transitionSequence)<=0)||
           (transitionRevision&&int32_t(p.input.capturedMs-transitionSource)<0))return false;
        transitionRevision=p.revision;transitionSequence=p.input.sequence;transitionSource=p.input.capturedMs;return true;
    }
    bool RetireRevision(uint64_t sender,const Packet& p){
        if(!Matches(sender,p)||!baselineReceived||!RetiresInput(p.kind)||p.revision!=transitionRevision+1)return false;
        transitionRevision=p.revision;return true;
    }
};
}
