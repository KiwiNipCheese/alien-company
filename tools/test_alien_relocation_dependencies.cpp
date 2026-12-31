#include "net/alien_relocation_dependencies.h"
#include "net/alien_wire.h"
#include <cassert>
#include <cstdio>

namespace ar=aimp::alien_relocation;
namespace aw=aimp::alien_wire;
namespace np=aimp::npc_position;
namespace {
ar::Event Event(uint64_t revision=7,uint32_t tick=1000){
    ar::Event e;e.revision=revision;e.beganMs=tick-5;e.sourceMs=tick;
    e.origin[0]=2;e.origin[1]=4;e.target[0]=12;e.target[1]=4;e.yawValid=true;e.yaw=.25f;
    assert(ar::Valid(e));return e;
}
aw::Packet Envelope(aw::Kind kind,uint64_t dependency=0){
    aw::Packet p;p.kind=kind;p.epoch={1,2,3,4};p.loadSequence=1;p.present=true;p.incarnation=1;p.revision=1;
    p.sourceMs=1005;p.relocationRevision=dependency;return p;
}
void Kinematics(ar::Dependencies& state,uint64_t revision,uint32_t source,uint32_t received){
    // Exercise the actual ALN decoder before the same Observe calls used by
    // AlienChannelReceive. No test copy of the dependency predicate is used.
    uint8_t payload[np::MaxBytes],bytes[aw::MaxBytes];aw::Packet decoded;
    np::State motion;motion.epoch={1,2,3,4};motion.path=aimp::authored_alien::Candidate().path;
    motion.incarnation=1;motion.sequence=1;motion.sampleTimeMs=source;motion.health=6400;
    auto p=Envelope(aw::Kind::Motion,revision);p.sourceMs=source+5;p.payload=payload;p.size=np::Encode(false,motion,payload,sizeof(payload));
    p.activity={source,9,false,false,false,3}; // Exact ordinary native action lifetime, independent of motion/reset revisions.
    auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&aw::Decode(bytes,size,decoded));
    np::State parsed;assert(np::Decode(false,decoded.payload,decoded.size,parsed));
    state.ObserveMotion(decoded.relocationRevision,parsed.sampleTimeMs,received);
    aimp::alien_drive::Sample drive{1,1,source,true,true,0,.01};p=Envelope(aw::Kind::Drive,revision);
    p.sourceMs=source+5;p.payload=payload;p.size=aimp::alien_drive::Encode(drive,payload,sizeof(payload));
    size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&aw::Decode(bytes,size,decoded));
    assert(aimp::alien_drive::Decode(decoded.payload,decoded.size,drive));
    state.ObserveDrive(decoded.relocationRevision,drive.sourceMs,received-20);
}
ar::Event Queue(ar::Dependencies& state,const ar::Event& event,uint32_t received){
    uint8_t payload[ar::Bytes],bytes[aw::MaxBytes];auto p=Envelope(aw::Kind::Relocation);
    p.sourceMs=event.sourceMs+5;p.payload=payload;p.size=ar::Encode(event,payload,sizeof(payload));
    aw::Packet decoded;auto size=aw::Encode(p,bytes,sizeof(bytes));assert(size&&aw::Decode(bytes,size,decoded));
    ar::Event parsed;assert(ar::Decode(decoded.payload,decoded.size,parsed));
    state.relocations.push_back({parsed,received});return parsed;
}
void ArrivalAndExactReceipt(){
    ar::Dependencies state;const auto event=Event();Kinematics(state,event.revision,event.sourceMs,1100);
    assert(!state.MotionReady(1100)&&!state.DriveReady(1100));
    const auto parsed=Queue(state,event,1090);
    assert(!state.NativeReceiptReady(parsed)&&!state.CommitNativeReceipt(parsed)); // mere queue admission
    assert(state.LifecycleBlocked(1,2)&&!state.LifecycleBlocked(1,1));
    state.relocations.front().clockValidated=state.relocations.front().submitted=true;
    auto wrong=parsed;wrong.target[0]+=.1f;
    assert(!state.NativeReceiptReady(wrong)&&!state.CommitNativeReceipt(wrong));
    wrong=parsed;wrong.yaw+=.1f;assert(!state.CommitNativeReceipt(wrong));
    wrong=parsed;++wrong.revision;assert(!state.CommitNativeReceipt(wrong));
    // Native readback alone leaves the barrier intact while ACK enqueue waits.
    assert(state.NativeReceiptReady(parsed)&&!state.MotionReady(1200)&&state.LifecycleBlocked(1,2));
    assert(state.CommitNativeReceipt(parsed));
    assert(state.MotionReady(1200)&&state.DriveReady(1200)&&!state.LifecycleBlocked(1,2));
    assert(state.motionReceived==1100&&state.driveReceived==1080);
    assert(state.MotionReady(1331)&&!state.DriveReady(1331));
    assert(state.MotionReady(1350)&&!state.MotionReady(1351));
    assert(!state.CommitNativeReceipt(parsed)&&state.motionReceived==1100); // duplicate cannot renew samples
}
void DelayedReceiptAndOldFloor(){
    ar::Dependencies state;const auto event=Event();Kinematics(state,7,1000,1100);Queue(state,event,1100);
    state.relocations.front().submitted=true;assert(state.CommitNativeReceipt(event));
    // A late readback does not resurrect a sample past its original 250 ms.
    assert(!state.MotionReady(1400)&&!state.DriveReady(1400));
    Kinematics(state,0,1010,1410);assert(!state.MotionReady(1410)&&!state.DriveReady(1410));
    Kinematics(state,7,999,1420);assert(!state.MotionReady(1420)&&!state.DriveReady(1420));
    Kinematics(state,7,1000,1430);assert(state.MotionReady(1430)&&state.DriveReady(1430));
    assert(!state.SampleReady(8,1100)&&!state.SampleReady(0,1100)&&!state.SampleReady(7,999));
    assert(state.SampleReady(7,1000)); // exact production pose floor
}
void QueuedLifetimeAndWrap(){
    ar::Dependencies state;const auto first=Event(7,1000),second=Event(8,1100);
    Queue(state,first,1200);Queue(state,second,1200);Kinematics(state,8,1100,1200);
    state.relocations.front().submitted=true;
    assert(!state.CommitNativeReceipt(second)&&state.relocations.size()==2);
    assert(state.CommitNativeReceipt(first)&&state.LifecycleBlocked(1,2)&&!state.MotionReady(1250));
    assert(!state.CommitNativeReceipt(second));state.relocations.front().submitted=true;
    assert(state.CommitNativeReceipt(second)&&!state.LifecycleBlocked(1,2)&&state.MotionReady(1250));
    state.ResetDependencies();assert(!state.MotionReady(0)&&!state.DriveReady(0)&&state.appliedRelocation.revision==0);
    const auto wrap=Event(1,0x20);Queue(state,wrap,0xffffffe0u);state.relocations.front().submitted=true;
    Kinematics(state,1,0x20,0xffffffe0u);assert(!state.MotionReady(0x30));
    assert(state.CommitNativeReceipt(wrap)&&state.MotionReady(0x30)&&state.DriveReady(0x30));
    assert(!state.SampleReady(1,0xfffffff0u));
    assert(state.MotionReady(0xdau)&&!state.MotionReady(0xdbu));
    // Tick zero is a real receipt anchor, not an inactive timer sentinel.
    state.ObserveMotion(1,0x20,0);assert(state.MotionReady(250)&&!state.MotionReady(251));
}
}
int main(){ArrivalAndExactReceipt();DelayedReceiptAndOldFloor();QueuedLifetimeAndWrap();
    std::puts("Alien production dependency state: overtaking samples, exact native receipt, immutable age, reset floor and lifecycle drain PASS");}
