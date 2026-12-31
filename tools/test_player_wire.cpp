#include "net/player_wire.h"
#include "net/player_replay.h"
#include "game/full_player_copy.h"
#include <cassert>
#include <sstream>
#include <limits>
#include <cstdio>
#include <cmath>
namespace {
using namespace aimp::player_wire;
Packet Movement(uint32_t sequence,uint32_t captured,Kind kind=Kind::State){
    Packet p;p.kind=kind;p.source={31,2};p.target={72,7};p.input.generation=2;p.input.sequence=sequence;p.input.capturedMs=captured;
    p.input.enabled=1;p.input.aim.valid=1;p.input.aim.direction[2]=1;p.input.aim.distance=100;p.rootValid=true;p.ageMs=8;return p;
}
Receiver Bound(){Receiver r;r.Begin(8,{72,7});Packet ack;ack.kind=Kind::Ack;ack.source={31,2};ack.target={72,7};assert(r.Acknowledge(8,ack));return r;}
// Two PCs: the client's movement State at 20 Hz, 8 ms old when sent, from a
// clock ppm off the host's, over a 30 ms path (+changeMs from changeAtS on) with
// 0..jitter ms; the host admits it with its 250 ms lease (30 fps both ends).
struct ClockRun {unsigned sent=0,refused=0,refusedAfter=0;Receiver r;};
ClockRun Drive(double ppm,double seconds,double changeAtS=-1,double changeMs=0,uint32_t jitter=20,double settleS=0){
    ClockRun out;out.r=Bound();uint32_t noise=12345;
    for(uint32_t k=1;k*50.0<=seconds*1000;++k){
        const double t=k*50.0;noise=noise*1664525u+1013904223u;
        const double arrive=t+8+30+(changeAtS>=0&&t>=changeAtS*1000?changeMs:0)+(jitter?(noise>>8)%(jitter+1):0);
        const auto p=Movement(k,uint32_t(0x7FF00000u+std::llround(t*(1+ppm*1e-6))),k==1?Kind::Baseline:Kind::State);
        const bool ok=out.r.Accept(8,p,uint32_t(0x10000000u+std::llround(arrive)),33);
        ++out.sent;if(!ok){++out.refused;if(t>=settleS*1000)++out.refusedAfter;}
    }
    return out;
}
void ClockDriftAndRouteChanges(){
    // Crystal drift: a client clock 50/100 ppm slower than the host's. The old
    // receiver refused >5% of the client's movement after 71/36 min and froze
    // it after 74 min at 100 ppm. Now the anchor follows in ~1 ms
    // steps and nothing is refused.
    for(double ppm:{-50.0,-100.0}){
        const double seconds=ppm==-50.0?3600:7200;const auto run=Drive(ppm,seconds);
        std::printf("  client clock %+.0f ppm, %.0f min: %u/%u States refused, %u later re-anchors (%u ms)\n",
            ppm,seconds/60,run.refused,run.sent,run.r.clockLater,run.r.clockLaterMs);
        // Jitter also moves the anchor by a ms now and then, undone by the next
        // earlier arrival; the drift itself is the floor of the later total.
        const auto expected=-ppm*seconds/1000;
        assert(!run.refused&&run.r.clockLaterMs>=expected*0.8);
        const auto last=Movement(run.r.sequence+1,run.r.lastSource+50);const auto mapped=run.r.clockLocal+(last.input.capturedMs-run.r.clockSource);
        auto probe=run.r;assert(probe.Accept(8,last,mapped+8+30+190,33)); // full headroom at the end
    }
    // A faster clock re-anchors earlier by itself (jitter alone may still move
    // the anchor later by a ms now and then; the next earlier arrival takes it back).
    {const auto run=Drive(+100,3600);assert(!run.refused);}
    {const auto run=Drive(+100,3600,-1,0,0);assert(!run.refused&&!run.r.clockLater);}
    // A route change of +250 ms: every State past the lease. The old receiver
    // refused them for the rest of the session; now within two windows.
    {const auto run=Drive(0,180,60,250,20,66);
     std::printf("  +250 ms route change: %u/%u States refused, none 6 s after it; %u ms later\n",run.refused,run.sent,run.r.clockLaterMs);
     assert(!run.refusedAfter&&run.refused<=80&&run.r.clockLaterMs>=230&&run.r.clockLaterMs<=270);}
    // +80 ms fits the lease, but it used up the headroom: the old receiver then
    // refused a State only 171 ms late. The re-anchor gives the headroom back.
    {auto run=Drive(0,120,60,80,0);assert(!run.refused&&run.r.clockLater==1&&run.r.clockLaterMs==80-Receiver::kClockDeadbandMs);
     const auto mapped=run.r.clockLocal+(run.r.lastSource+50-run.r.clockSource);
     auto late=Movement(run.r.sequence+1,run.r.lastSource+50);assert(run.r.Accept(8,late,mapped+8+200,33));}
    // Protections. A single late State per window (one retransmitted burst, a
    // Wi-Fi spike) never moves the anchor: the window's least delayed decides.
    {auto r=Bound();uint32_t captured=1000,now=5000;assert(r.Accept(8,Movement(1,captured,Kind::Baseline),now+8,33));
     for(uint32_t k=2;k<400;++k){captured+=50;now+=50;r.Accept(8,Movement(k,captured),now+8+(k%15==0?240:0),33);}
     assert(!r.clockLater&&r.clockLocal==5000);}
    // Late ordered events (reliable, retransmitted) never feed the window.
    {auto r=Bound();uint32_t captured=1000,now=5000;assert(r.Accept(8,Movement(1,captured,Kind::Baseline),now+8,33));
     for(uint32_t k=1;k<=100;++k){auto edge=Movement(1000+k,captured+k*30,Kind::Transition);edge.revision=k;edge.ageMs=0;
         assert(r.AcceptTransition(8,edge,now+k*30+400));}
     assert(!r.clockLater&&r.clockLocal==5000);}
    // The receiver's own stall: three seconds of States drained in one frame.
    // The newest of the burst is fresh, so nothing moves.
    {auto r=Bound();uint32_t captured=1000,now=5000;assert(r.Accept(8,Movement(1,captured,Kind::Baseline),now+8,33));uint32_t k=2;
     for(;k<40;++k){captured+=50;now+=50;r.Accept(8,Movement(k,captured),now+8,33);}
     const auto drained=now+3008;for(unsigned i=0;i<60;++i,++k){captured+=50;now+=50;r.Accept(8,Movement(k,captured),drained,33);}
     for(unsigned i=0;i<60;++i,++k){captured+=50;now+=50;r.Accept(8,Movement(k,captured),now+8,33);}
     assert(!r.clockLater&&r.clockLocal==5000);}
    // An earlier arrival restarts the window (MapAge's re-anchor).
    {auto r=Bound();uint32_t captured=1000,now=5000;assert(r.Accept(8,Movement(1,captured,Kind::Baseline),now+8+30,33));
     for(uint32_t k=2;k<30;++k){captured+=50;now+=50;r.Accept(8,Movement(k,captured),now+8+30,33);}
     assert(r.clockWindowCount==28);captured+=50;now+=50;assert(r.Accept(8,Movement(30,captured),now+8,33));
     assert(!r.clockWindowCount&&!r.clockLater&&r.clockLocal==now);}
}
}
int main(){
    using namespace aimp::player_wire;
    ClockDriftAndRouteChanges();
    Packet p;p.kind=Kind::State;p.source={31,2};p.target={72,7};p.input.generation=2;p.input.sequence=1;p.input.capturedMs=100;p.input.enabled=1;p.input.aim.valid=1;p.input.aim.direction[2]=1;p.input.aim.distance=100;p.rootValid=true;p.root[1]=5;
    p.input.heading=-0.75f;p.input.aim.bodyYaw=0.5f;p.input.aim.cameraOffset[1]=1.6f;
    p.input.aim.direction[1]=0.6f;p.input.aim.direction[2]=0.8f;
    p.input.aim.headPitch=0.25f;p.input.aim.headYaw=-0.5f;
    p.input.aim.look[0]=0.1f;p.input.aim.look[1]=-0.2f;
    p.input.aim.recoil[0]=0.03f;p.input.aim.recoil[1]=0.04f;
    uint8_t b[MaxBytes];assert(Encode(p,b,sizeof(b))==StateBytes);Packet copy;
    assert(Decode(b,StateBytes,copy)&&copy.root[1]==5&&copy.input.sequence==1);
    assert(copy.input.heading==-0.75f&&copy.input.aim.bodyYaw==0.5f&&copy.input.aim.cameraOffset[1]==1.6f);
    assert(copy.input.aim.direction[1]==0.6f&&copy.input.aim.direction[2]==0.8f&&copy.input.aim.distance==100);
    assert(copy.input.aim.headPitch==0.25f&&copy.input.aim.headYaw==-0.5f);
    assert(copy.input.aim.look[0]==0.1f&&copy.input.aim.look[1]==-0.2f&&copy.input.aim.recoil[0]==0.03f&&copy.input.aim.recoil[1]==0.04f);
    auto invalidAim=p;invalidAim.input.aim.valid=0;assert(!Encode(invalidAim,b,sizeof(b)));
    invalidAim=p;invalidAim.input.aim.direction[0]=1;assert(!Encode(invalidAim,b,sizeof(b)));
    invalidAim=p;invalidAim.input.aim.distance=0;assert(!Encode(invalidAim,b,sizeof(b)));
    invalidAim=p;invalidAim.input.aim.cameraOffset[1]=21;assert(!Encode(invalidAim,b,sizeof(b)));
    invalidAim=p;invalidAim.input.aim.headPitch=std::numeric_limits<float>::quiet_NaN();assert(!Encode(invalidAim,b,sizeof(b)));
    assert(Encode(p,b,sizeof(b))==StateBytes);b[125]=2;assert(!Decode(b,StateBytes,copy));b[125]=0;
    // Hidden on the sender's own screen (own_acts_policy.h): byte 46, its place in 47; the size stays.
    {auto in=p;in.input.hidden=aimp::own_acts::PackHidden((1u<<13)|(1u<<31),true);in.input.hidingSpot=18;assert(Encode(in,b,sizeof(b))==StateBytes&&b[46]==in.input.hidden&&b[47]==18&&
        Decode(b,StateBytes,copy)&&copy.input.hidden==in.input.hidden&&copy.input.hidingSpot==18);
     b[46]=0;assert(!Decode(b,StateBytes,copy));in.input.hidden=0;assert(!Encode(in,b,sizeof(b)));}
    {auto lit=p;lit.input.torch=1;assert(Encode(lit,b,sizeof(b))==StateBytes&&b[125]==1&&Decode(b,StateBytes,copy)&&copy.input.torch==1);
     lit.input.torch=2;assert(!Encode(lit,b,sizeof(b)));assert(Encode(p,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&!copy.input.torch);}
    // Scripted protection bits (game/full_player_protection.h) travel in byte 126, the lean (body+293) in 127.
    {auto scene=p;scene.input.protection=5;assert(Encode(scene,b,sizeof(b))==StateBytes&&b[126]==5&&b[125]==0&&!b[127]&&
        Decode(b,StateBytes,copy)&&copy.input.protection==5&&!copy.input.torch);
     scene.input.protection=7;assert(Encode(scene,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&copy.input.protection==7);
     b[126]=8;assert(!Decode(b,StateBytes,copy));b[126]=7;b[127]=16;assert(!Decode(b,StateBytes,copy));b[127]=15;assert(Decode(b,StateBytes,copy)&&copy.input.peek==15);
     scene.input.protection=8;assert(!Encode(scene,b,sizeof(b)));
     assert(Encode(p,b,sizeof(b))==StateBytes&&!b[126]&&Decode(b,StateBytes,copy)&&!copy.input.protection);}
    {auto cue=p;auto& t=cue.input.traversal;t.serial=7;t.index=2;t.leaf=0x7B080F53;for(unsigned i=0;i<12;++i)t.matrix[i]=float(i)-5.5f;
     assert(Encode(cue,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&copy.input.traversal.serial==7&&copy.input.traversal.index==2&&
            copy.input.traversal.leaf==0x7B080F53&&copy.input.traversal.matrix[11]==5.5f);
     b[199]=3;assert(!Decode(b,StateBytes,copy));
     t.index=aimp::full_player_input::kTraversalCatalogSize;assert(!Encode(cue,b,sizeof(b)));
     t.index=0;t.serial=0;assert(!Encode(cue,b,sizeof(b)));  // a leaf without a serial
     assert(Encode(p,b,sizeof(b))==StateBytes);}
    // An animation of the level itself (game/world_animation.h): its script pair instead of a catalogue index and a place.
    {auto cue=p;auto& t=cue.input.traversal;t.serial=9;t.kind=t.World;t.leaf=0xD1714F82;t.parent=0x010F6018;
     assert(Encode(cue,b,sizeof(b))==StateBytes&&b[199]==1&&Decode(b,StateBytes,copy)&&copy.input.traversal.kind==t.World&&
            copy.input.traversal.leaf==0xD1714F82&&copy.input.traversal.parent==0x010F6018&&copy.input.traversal.time==-1);
     t.time=1.25f;assert(Encode(cue,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&copy.input.traversal.time==1.25f);
     for(unsigned i=0;i<6;++i)assert(copy.input.traversal.hands[i]==0);                  // an older peer's zeros: not known
     for(unsigned i=0;i<6;++i)t.hands[i]=0.1f*float(i)-0.2f;
     assert(Encode(cue,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&copy.input.traversal.hands[5]==t.hands[5]&&copy.input.traversal.hands[0]==-0.2f);
     t.hands[3]=5.f;assert(!Encode(cue,b,sizeof(b)));t.hands[3]=std::numeric_limits<float>::infinity();assert(!Encode(cue,b,sizeof(b)));
     for(auto& v:t.hands)v=0;
     t.time=std::numeric_limits<float>::quiet_NaN();assert(!Encode(cue,b,sizeof(b)));t.time=-1;
     t.kind=t.WorldEnd;assert(Encode(cue,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&copy.input.traversal.kind==t.WorldEnd);
     t.parent=0;assert(!Encode(cue,b,sizeof(b)));assert(Encode(p,b,sizeof(b))==StateBytes);}
    for(unsigned n=0;n<StateBytes;++n)assert(!Decode(b,n,copy));
    b[4]=2;assert(!Decode(b,StateBytes,copy));b[4]=3;assert(!Decode(b,StateBytes,copy));b[4]=4;
    b[46]=1;assert(!Decode(b,StateBytes,copy));b[46]=0;
    p.root[0]=std::numeric_limits<float>::quiet_NaN();assert(!Encode(p,b,sizeof(b)));p.root[0]=0;
    // State may carry the send age of a 2.5 fps sender's newest capture; the
    // receiver's frame-derived lease decides freshness (test_frame_window).
    p.ageMs=uint16_t(kStateMaxAgeMs);assert(Encode(p,b,sizeof(b))==StateBytes&&Decode(b,StateBytes,copy)&&copy.ageMs==kStateMaxAgeMs);
    p.ageMs=uint16_t(kStateMaxAgeMs+1);assert(!Encode(p,b,sizeof(b)));p.ageMs=0;
    {   // A Baseline reports the sender's own HP (the host seeds its copy with it); nothing else does.
        auto baseline=p;baseline.kind=Kind::Baseline;baseline.health=776;baseline.maximumHealth=1000;
        assert(Size(Kind::Baseline)==BaselineBytes&&Encode(baseline,b,sizeof(b))==BaselineBytes);
        assert(Decode(b,BaselineBytes,copy)&&copy.kind==Kind::Baseline&&copy.health==776&&copy.maximumHealth==1000);
        assert(!Decode(b,StateBytes,copy));
        auto unknown=baseline;unknown.health=unknown.maximumHealth=0;assert(Encode(unknown,b,sizeof(b))==BaselineBytes&&Decode(b,BaselineBytes,copy)&&!copy.maximumHealth);
        auto dead=baseline;dead.health=0;assert(!Encode(dead,b,sizeof(b)));                       // a living value or unknown
        auto over=baseline;over.health=1001;assert(!Encode(over,b,sizeof(b)));
        auto wide=baseline;wide.health=70000;wide.maximumHealth=70000;assert(!Encode(wide,b,sizeof(b)));  // u16 on the wire
        auto state=baseline;state.kind=Kind::State;assert(!Encode(state,b,sizeof(b)));            // State/Transition carry none
        state.health=state.maximumHealth=0;assert(Encode(state,b,sizeof(b))==StateBytes);
        assert(Encode(baseline,b,sizeof(b))==BaselineBytes);b[254]=0;b[255]=0;assert(!Decode(b,BaselineBytes,copy)); // HP above maximum 0
    }
    Receiver r;r.Begin(8,{72,7});assert(!r.Accept(8,p,100));
    Packet ack;ack.kind=Kind::Ack;ack.source={31,2};ack.target={72,7};
    assert(!r.Acknowledge(9,ack));auto wrong=ack;wrong.target.session++;assert(!r.Acknowledge(8,wrong));
    assert(r.Acknowledge(8,ack));assert(!r.Accept(8,p,100));p.kind=Kind::Baseline;
    assert(r.Accept(8,p,100));assert(!r.Accept(8,p,100));
    p.kind=Kind::State;p.input.sequence=2;auto stale=p;stale.source.generation++;assert(!r.Accept(8,stale,100));assert(r.Accept(8,p,100));
    p.input.sequence=3;p.input.capturedMs=150;assert(!r.Accept(8,p,500)); // Delayed newer input cannot revive movement.
    assert(r.Accept(8,p,150));
    ack.source.session++;assert(!r.Acknowledge(8,ack)&&r.restartRequired);p.input.sequence++;assert(!r.Accept(8,p,150));
    Receiver delayed;delayed.Begin(8,{72,7});ack.source={31,2};assert(delayed.Acknowledge(8,ack));
    auto initial=p;initial.kind=Kind::Baseline;initial.input.capturedMs=100;initial.input.sequence=1;assert(delayed.Accept(8,initial,2100));
    initial.kind=Kind::State;initial.input.capturedMs=2200;initial.input.sequence=2;assert(delayed.Accept(8,initial,2200));
    std::stringstream recording(std::ios::in|std::ios::out|std::ios::binary);
    assert(aimp::player_replay::Header(recording));
    Packet equipment;equipment.kind=Kind::Equipment;equipment.source=p.source;equipment.target=p.target;
    equipment.revision=equipment.equipment.revision=1;equipment.equipment.capturedMs=150;
    assert(Encode(equipment,b,sizeof(b))==EquipmentBytes);assert(Decode(b,EquipmentBytes,copy)&&copy.equipment.selected==10);
    equipment.equipment.enabled=1;assert(!Encode(equipment,b,sizeof(b)));equipment.equipment.enabled=0;
    equipment.equipment.presentMask=1;equipment.equipment.ammo[0]=6;equipment.equipment.ammoKind[0]=2;
    equipment.equipment.reserveCount=2;equipment.equipment.reserves[0]={100,200,2,9};equipment.equipment.reserves[1]={101,200,3,0};
    equipment.equipment.materialCount=2;equipment.equipment.materials[0]={300,3};equipment.equipment.materials[1]={400,0};
    equipment.equipment.gatingToolMask=1u<<5;equipment.equipment.gatingToolLevel[5]=3;
    equipment.equipment.held.count=2;equipment.equipment.held.items[0]={500,2};equipment.equipment.held.items[1]={600,0};
    equipment.equipment.held.itemKey=500;equipment.equipment.held.flags=1;equipment.equipment.held.remainingSeconds=87.5f;equipment.equipment.selected=9;equipment.equipment.enabled=1;
    assert(Encode(equipment,b,sizeof(b))==EquipmentBytes&&Decode(b,EquipmentBytes,copy));
    assert(copy.equipment.ammoKind[0]==2&&copy.equipment.reserveCount==2&&copy.equipment.reserves[0].count==9);
    assert(copy.equipment.reserves[1].itemKey==101&&copy.equipment.reserves[1].count==0);
    assert(copy.equipment.materialCount==2&&copy.equipment.materials[0].itemKey==300&&copy.equipment.materials[0].count==3);
    assert(copy.equipment.gatingToolMask==(1u<<5)&&copy.equipment.gatingToolLevel[5]==3);
    assert(copy.equipment.held.count==2&&copy.equipment.held.itemKey==500&&copy.equipment.held.flags==1&&copy.equipment.held.items[1].count==0&&copy.equipment.selected==9);
    assert(copy.equipment.held.remainingSeconds==87.5f);
    equipment.equipment.afterMedicalRevision=4;assert(Encode(equipment,b,sizeof(b))==EquipmentBytes&&Decode(b,EquipmentBytes,copy)&&copy.equipment.afterMedicalRevision==4);
    equipment.equipment.afterMedicalRevision=0;
    for(unsigned slot:{2u,6u}){
        auto tool=equipment;tool.equipment.presentMask|=1u<<slot;tool.equipment.selected=uint8_t(slot);
        assert(Encode(tool,b,sizeof(b))==EquipmentBytes&&Decode(b,EquipmentBytes,copy));
        tool.equipment.ammo[slot]=1;assert(!Encode(tool,b,sizeof(b)));tool.equipment.ammo[slot]=0;
        tool.equipment.ammoKind[slot]=1;assert(!Encode(tool,b,sizeof(b)));
    }
    Packet medical;medical.kind=Kind::Medical;medical.source=p.source;medical.target=p.target;medical.revision=1;
    medical.medical={1,170,700,6,1,0,2};
    assert(Encode(medical,b,sizeof(b))==MedicalBytes&&Decode(b,MedicalBytes,copy)&&aimp::FullPlayerHealSame(copy.medical,medical.medical));
    for(unsigned size=0;size<MedicalBytes;++size)assert(!Decode(b,size,copy));
    b[66]=1;assert(!Decode(b,MedicalBytes,copy));medical.medical.beforeCount=7;assert(!Encode(medical,b,sizeof(b)));
    medical.medical.beforeCount=6;medical.kind=Kind::MedicalApplied;assert(Encode(medical,b,sizeof(b))==MedicalBytes&&Decode(b,MedicalBytes,copy));medical.kind=Kind::Medical;
    auto badReserve=equipment;badReserve.equipment.reserves[1].kind=2;assert(!Encode(badReserve,b,sizeof(b)));
    badReserve=equipment;badReserve.equipment.reserves[1].itemKey=99;assert(!Encode(badReserve,b,sizeof(b)));
    badReserve=equipment;badReserve.equipment.reserves[2]={102,200,4,0};assert(!Encode(badReserve,b,sizeof(b)));
    badReserve=equipment;badReserve.equipment.ammoKind[1]=1;assert(!Encode(badReserve,b,sizeof(b)));
    badReserve=equipment;badReserve.equipment.reserves[0].count=100001;assert(!Encode(badReserve,b,sizeof(b)));
    assert(Encode(equipment,b,sizeof(b))==EquipmentBytes);b[113]=1;assert(!Decode(b,EquipmentBytes,copy));
    for(unsigned at:{629u,630u,631u,648u,761u,762u,763u,798u,799u,820u}){assert(Encode(equipment,b,sizeof(b))==EquipmentBytes);b[at]=1;assert(!Decode(b,EquipmentBytes,copy));}
    auto badHeld=equipment;badHeld.equipment.held.flags=4;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.itemKey=501;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.items[1].key=499;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.items[1].count=11;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.remainingSeconds=120.1f;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.remainingSeconds=-1;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.flags=3;assert(!Encode(badHeld,b,sizeof(b)));
    badHeld=equipment;badHeld.equipment.held.itemKey=0;badHeld.equipment.held.flags=0;assert(!Encode(badHeld,b,sizeof(b)));
    Packet heldControl;heldControl.kind=Kind::ScriptedHold;heldControl.source=p.source;heldControl.target=p.target;heldControl.revision=1;heldControl.pairedHeld=true;
    assert(Encode(heldControl,b,sizeof(b))==44&&Decode(b,44,copy)&&copy.kind==Kind::ScriptedHold&&copy.pairedHeld);
    heldControl.kind=Kind::ScriptedRetireRequest;heldControl.holdRevision=7;
    assert(Encode(heldControl,b,sizeof(b))==40&&Decode(b,40,copy)&&copy.kind==Kind::ScriptedRetireRequest&&copy.holdRevision==7);
    auto badTool=equipment;badTool.equipment.gatingToolLevel[5]=4;assert(!Encode(badTool,b,sizeof(b)));
    auto badMaterial=equipment;badMaterial.equipment.materials[0].count=101;assert(!Encode(badMaterial,b,sizeof(b)));
    badMaterial=equipment;badMaterial.equipment.materials[0].itemKey=100;assert(!Encode(badMaterial,b,sizeof(b)));
    badMaterial=equipment;badMaterial.equipment.materials[1].itemKey=300;assert(!Encode(badMaterial,b,sizeof(b)));
    assert(Encode(equipment,b,sizeof(b))==EquipmentBytes);b[4]=3;assert(!Decode(b,EquipmentBytes,copy));
    assert(aimp::player_replay::Write(recording,0,equipment));p.equipmentRevision=1;
    assert(aimp::player_replay::Write(recording,10,p));
    p.input.sequence++;assert(aimp::player_replay::Write(recording,20,p));
    std::vector<aimp::player_replay::Record> rows;assert(aimp::player_replay::Read(recording,rows)&&rows.size()==3);
    assert(rows[1].packet.input.aim.bodyYaw==0.5f&&rows[1].packet.input.aim.headPitch==0.25f);
    assert(rows[0].packet.equipment.reserveCount==2&&rows[0].packet.equipment.reserves[0].count==9);
    auto oldRecording=recording.str();oldRecording[4]=2;std::istringstream aimless(oldRecording);
    assert(!aimp::player_replay::Read(aimless,rows));
    auto bytes=recording.str();bytes.pop_back();std::istringstream truncated(bytes);assert(!aimp::player_replay::Read(truncated,rows));
    std::stringstream medicalRecording(std::ios::in|std::ios::out|std::ios::binary);assert(aimp::player_replay::Header(medicalRecording));
    assert(aimp::player_replay::Write(medicalRecording,0,equipment));assert(aimp::player_replay::Write(medicalRecording,10,p));
    assert(aimp::player_replay::Write(medicalRecording,20,medical));auto afterDose=equipment;
    afterDose.revision=afterDose.equipment.revision=2;afterDose.equipment.afterMedicalRevision=1;
    assert(aimp::player_replay::Write(medicalRecording,30,afterDose));assert(aimp::player_replay::Read(medicalRecording,rows)&&rows.size()==4);
    std::stringstream overtookMedical(std::ios::in|std::ios::out|std::ios::binary);assert(aimp::player_replay::Header(overtookMedical));
    assert(aimp::player_replay::Write(overtookMedical,0,afterDose));assert(aimp::player_replay::Write(overtookMedical,10,p));assert(!aimp::player_replay::Read(overtookMedical,rows));
    // A newer movement snapshot must not erase a delayed but leased action.
    Receiver ordered;ordered.Begin(8,{72,7});ack.source={31,2};assert(ordered.Acknowledge(8,ack));
    auto baseline=p;baseline.kind=Kind::Baseline;baseline.input.sequence=100;baseline.input.capturedMs=1000;baseline.revision=0;
    assert(ordered.Accept(8,baseline,1000));
    auto edge=baseline;edge.kind=Kind::Transition;edge.revision=1;edge.input.sequence=99;edge.input.capturedMs=990;
    edge.input.actions[0]=0x11;assert(ordered.AcceptTransition(8,edge,1010));
    assert(!ordered.AcceptTransition(8,edge,1020)); // duplicate cannot refresh a lease
    edge.revision=3;edge.input.sequence=101;assert(!ordered.AcceptTransition(8,edge,1020));
    edge.revision=2;edge.input.capturedMs=1000;edge.input.actions[0]=0x10;assert(ordered.AcceptTransition(8,edge,1020));
    // 10-15 fps: capture->peer-native is 200-450 ms. Ordered edges get the
    // shared ordered window; an older edge is refused (and retired upstream).
    edge.revision=3;edge.input.sequence=102;{auto lowFps=ordered;assert(lowFps.AcceptTransition(8,edge,1300)&&lowFps.acceptedAge==300);}
    assert(!ordered.AcceptTransition(8,edge,1000+aimp::session_timeouts::kOrderedEventMaxAgeMs+1));
    {auto clamped=edge;clamped.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs);auto copy=ordered; // sender codec clamp
        assert(Encode(clamped,b,sizeof(b))==StateBytes&&!copy.AcceptTransition(8,clamped,1000)&&copy.clockLocal==ordered.clockLocal);
        clamped.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs+1);assert(!Encode(clamped,b,sizeof(b)));}
    auto before=edge;before.target.generation++;assert(!ordered.AcceptTransition(8,before,1020));
    const auto clockBefore=ordered.clockLocal;assert(ordered.RetireTransition(8,edge));
    assert(ordered.transitionRevision==3&&ordered.clockLocal==clockBefore);
    Packet retirement;retirement.kind=Kind::TransitionRetireRequest;retirement.source={31,2};retirement.target={72,7};retirement.revision=4;
    assert(!Encode(retirement,b,sizeof(b)));retirement.holdRevision=2;
    assert(Encode(retirement,b,sizeof(b))==HeaderBytes&&Decode(b,HeaderBytes,copy)&&copy.holdRevision==2);
    assert(ordered.RetireRevision(8,copy)&&ordered.transitionRevision==4&&ordered.clockLocal==clockBefore);
    assert(!ordered.RetireRevision(8,copy));
    Packet hp;hp.kind=Kind::Health;hp.source={31,2};hp.target={72,7};hp.revision=1;hp.maximumHealth=1000;
    assert(Encode(hp,b,sizeof(b))==HealthBytes&&Decode(b,HealthBytes,copy)&&copy.health==0);
    hp.healthLane=2;assert(!Encode(hp,b,sizeof(b)));hp.healthLane=0;hp.health=1001;assert(!Encode(hp,b,sizeof(b)));
    hp.health=0;hp.terminalHealth=true;assert(Encode(hp,b,sizeof(b))==HealthBytes);
    // Ordered events carry ages up to the ordered window; State keeps kStateMaxAgeMs.
    {auto aged=hp;aged.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs);assert(Encode(aged,b,sizeof(b))==HealthBytes);
        aged.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs+1);assert(!Encode(aged,b,sizeof(b)));
        auto stock=equipment;stock.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs);assert(Encode(stock,b,sizeof(b))==EquipmentBytes);
        stock.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs+1);assert(!Encode(stock,b,sizeof(b)));
        auto dose=medical;dose.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs);assert(Encode(dose,b,sizeof(b))==MedicalBytes);
        dose.ageMs=uint16_t(aimp::session_timeouts::kOrderedEventMaxAgeMs+1);assert(!Encode(dose,b,sizeof(b)));}
    assert(Encode(hp,b,sizeof(b))==HealthBytes); // Restore the terminal HP0 encoding checked next.
    assert(Decode(b,HealthBytes,copy)&&copy.terminalHealth);b[45]=2;assert(!Decode(b,HealthBytes,copy));
    Packet sealed;sealed.kind=Kind::HealthDrainComplete;sealed.source=hp.source;sealed.target=hp.target;sealed.revision=3;sealed.holdRevision=4;
    assert(Encode(sealed,b,sizeof(b))==HeaderBytes&&Decode(b,HeaderBytes,copy)&&copy.revision==3&&copy.holdRevision==4);
    sealed.holdRevision=0;assert(!Encode(sealed,b,sizeof(b)));
    // Capture before consumption: press and release between 20Hz sends remain
    // separate complete native samples, including repeated native bit0 pulses.
    aimp::FullPlayerTransitionJournal<4> journal;journal.Begin(2);aimp::FullPlayerRemoteState source;
    source.input.generation=2;source.input.enabled=1;source.input.aim.valid=1;source.input.aim.direction[2]=1;source.input.aim.distance=100;source.rootValid=true;std::memset(source.input.actions,0x10,41);
    source.input.sequence=1;journal.Capture(source);
    source.input.sequence=2;source.input.actions[0]=0x11;journal.Capture(source);
    source.input.sequence=3;journal.Capture(source); // a second native sample, not duplicate packet
    source.input.sequence=4;source.input.actions[0]=0x10;journal.Capture(source);
    assert(journal.count==4&&!journal.overflow);source.input.sequence=5;source.input.actions[0]=0x11;journal.Capture(source);assert(journal.overflow);
    aimp::FullPlayerInputTransition event;assert(journal.Pop(event)&&event.revision==1);
    assert(journal.Pop(event)&&event.state.input.actions[0]==0x11&&event.state.input.sequence==2);
    assert(journal.Pop(event)&&event.state.input.sequence==3);
    // Full: the newest row holds what was last, under its own number. Nothing is skipped in the order.
    assert(journal.Pop(event)&&event.state.input.actions[0]==0x11&&event.state.input.sequence==5&&event.revision==4&&event.state.transitionRevision==4&&!journal.Pop(event));
    std::puts("player wire: identity, source clocks (drift, route change, window protections), ordered transitions, overflow, equipment/HP and recording contracts PASS");
}
