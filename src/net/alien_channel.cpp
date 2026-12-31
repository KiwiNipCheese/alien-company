#include "net/alien_channel.h"
#include "net/session_timeouts.h"
#include "net/alien_recording.h"
#include "net/alien_wire.h"
#include "net/alien_source_capture.h"
#include "net/alien_relocation_dependencies.h"
#include "net/npc_timeline.h"
#include "net/player_channel.h"
#include "net/load_channel.h"
#include "net/hiding_kill_channel.h"
#include "net/transport.h"
#include "game/alien_lifecycle_native.h"
#include "game/alien_replica_native.h"
#include "game/alien_perception.h"
#include "game/alien_traversal_native.h"
#include "game/alien_relocation_native.h"
#include "game/npc_pose_native.h"
#include "game/npc_paired_native.h"
#include "game/native_health_sync.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <memory>
#include <deque>
#include <fstream>
#include <sstream>
#include <vector>
#include <set>
#include <tuple>
#include <cmath>
#include <algorithm>
#include <cstring>
using namespace aimp::session_timeouts;

namespace aimp {namespace {
namespace aw=alien_wire;namespace np=npc_position;
constexpr uint64_t ReplayHost=0xfffffffffffffffeULL,ReplayClient=0xfffffffffffffffdULL;
struct PendingPair {npc_paired::Event event;uint32_t receivedAt=0,sentAt=0;};
struct PendingTraversal {alien_traversal::Event event;uint32_t receivedAt=0,sentAt=0;};
struct SubmittedMotion {np::State state;uint32_t mode=0;alien_activity::Sample activity;uint32_t driveSequence=0,driveSegment=0;};
struct ReceivedDrive {alien_drive::Sample sample;uint32_t receivedAt=0;uint64_t relocation=0;};
struct Context : alien_relocation::Dependencies {
    AlienChannelSnapshot stats;np::Epoch epoch;uint32_t loadSequence=0;
    uint64_t host=0,self=0,peer=0,peerLocalEpoch=0,ownLocalEpoch=0;
    uint32_t generation=0,started=0,lifeStarted=0,nextLife=0,nextCapture=0,nextHealth=0,nextPair=0,nextAck=0;
    uint32_t sourcePendingAt=0,sourceRetiringAt=0;
    uint32_t terminalAt=0;bool terminalComplete=false;
    uint32_t sourceId=0,sourceBody=0,nextIncarnation=0,motionSequence=0,healthSequence=0;
    alien_source::Cursor sourceCursor;
    NpcPositionActor sourceActor;uint64_t sourceHealthRevision=0;
    bool haveLife=false,motionAcknowledged=false,healthAcknowledged=false,poseSubmitted=false;
    np::State motion,health;bool haveMotion=false,haveHealth=false;
    alien_activity::Sample activity;
    uint32_t motionDriveSequence=0,motionDriveSegment=0;
    std::deque<SubmittedMotion> submitted;
    uint32_t healthReceived=0,healthPendingAt=0,sourceMode=0,submittedMotion=0;
    alien_drive::Sample drive;bool haveDrive=false;
    std::deque<ReceivedDrive> rawDrives;
    uint32_t submittedDrive=0,sourceDriveSequence=0;
    std::unique_ptr<npc_snapshot::Receiver> poses;uint64_t poseRig=0,poseRelocation=0;uint32_t poseSequence=0;
    std::deque<PendingPair> pairs;uint32_t pairApplied=0;
    npc_paired::Event appliedPair;
    npc_timeline::Clock clock;
    npc_paired::Event lastSourcePair;
    std::deque<PendingTraversal> traversals;
    alien_traversal::Event lastSourceTraversal,appliedTraversal,heartbeat;
    uint32_t heartbeatAt=0,nextTraversal=0;
    alien_relocation::Event lastSourceRelocation;
} x;
using Recorded=alien_recording::Recorded;
struct Local {
    AlienChannelReplaySnapshot stats;bool injecting=false,faults=false,initialAbsenceWritten=false;
    uint32_t sourceStart=0,sourceGeneration=0,generation=0,started=0,duration=0,records=0;
    size_t cursor=0;std::ofstream file;std::vector<Recorded> packets;
} local;
struct RecordAdmission {
    bool active=false,ready=false,primed=false;
    uint32_t started=0;AlienLifecycleCapture capture;
} recordAdmission;
// Updated only by the actual prepare/native snapshot boundary. Keep the final
// refusal after cancellation so status does not lose the phase that blocked it.
struct SourceAdmissionEvidence {
    bool seen=false,present=false,ready=false,cancelled=false,requireAbsent=false;
    uint32_t generation=0,body=0,id=0,startedMs=0,sampledMs=0;
    AlienSourceAdmissionSnapshot source;
    AlienReplicaOwnerSnapshot owner;
    const char* result="idle";
} sourceEvidence;
// Keep the exact terminal epoch after channel reset until transport accepts it
// or its fixed deadline expires. Never synthesize an Abort from a later load.
struct AbortDelivery {uint64_t peer=0;uint32_t expires=0,nextSend=0;std::vector<uint8_t> bytes;} abortDelivery;
uint32_t Now(){return GetTickCount();}
void RetryAbort(){
    if(!abortDelivery.peer)return;const auto now=Now();
    if(int32_t(now-abortDelivery.expires)>=0){abortDelivery={};return;}
    if(int32_t(now-abortDelivery.nextSend)<0)return;abortDelivery.nextSend=now+100;
    if(SteamTransport::Get().Send(abortDelivery.peer,abortDelivery.bytes.data(),uint32_t(abortDelivery.bytes.size()),P2PSend::Reliable))abortDelivery={};
}
bool Has(const uint64_t* ids,unsigned count,uint64_t peer){if(!ids)return false;for(unsigned i=0;i<count;++i)if(ids[i]==peer)return true;return false;}
// Now generic NPC sync owns the Alien (game/npc_kind.h: kind 1 is
// bound by pair, held passive by spec+1F, driven by the shared position/pose
// stream, created on a client by the host-driven authored spawn). This
// species-specific channel never passed acceptance and stays available only
// behind [net] alien_legacy_channel=1. Off, it keeps two duties of its
// admission slot: it begins (and ends) the host's NPC perception of the remote
// player (alien_perception.cpp), and it reports ready so the gameplay admission
// predicate and the hiding-kill dependency are unchanged. It never primes the
// legacy lifecycle, so the authored M07 Xenomorph's spawn flag is never fenced.
bool Legacy(){return Config::Get().alienLegacyChannel;}
bool Offline(){const auto& c=Config::Get();return c.mode=="off"&&!c.multiplayerAlpha&&!c.lobbyEnabled&&SteamTransport::Get().Peers().empty();}
bool TerminalIdentity(){const auto p=FullPlayerRemoteGetSnapshot();return x.terminalAt&&NativePlayerHealthTerminalDrainActive()&&
    p.bound&&p.verified&&!p.active&&p.restartRequired&&!p.nativeDestroyDispatched&&!std::strcmp(p.reason,"player_death_restart_required")&&
    p.peerId==x.peer&&p.epoch==x.peerLocalEpoch&&p.generation==x.generation&&CharacterSpawnGeneration()==x.generation;}
// Names the first admission condition that no longer holds ("" when current),
// so a session that ends here says why instead of a generic load change.
const char* CurrentFailure(){
    if(local.stats.recording||local.stats.prepared||local.stats.replaying)
        return Offline()&&CharacterSpawnGeneration()==local.generation?"":"offline_replay_scope_changed";
    const auto load=LoadChannelRead();const auto p=PlayerChannelAdmissionRead();
    if(!load.enabled)return "load_disabled";
    if(!load.gameplayReady)return "load_not_gameplay_ready";
    if(load.restartRequired)return "load_restart_required";
    if(load.host!=x.host)return "load_host_changed";
    if(load.hostNonce!=x.epoch.hostNonce||load.clientNonce!=x.epoch.clientNonce)return "load_nonce_changed";
    if(load.sequence!=x.loadSequence)return "load_sequence_changed";
    if(!p.bound)return "player_unbound";
    if(p.failed&&!TerminalIdentity())return "player_failed";
    if(p.peer!=x.peer||p.host!=x.host)return "player_peer_changed";
    if(p.localEpoch!=x.ownLocalEpoch||p.peerEpoch!=x.peerLocalEpoch)return "player_epoch_changed";
    if(p.generation!=x.generation||CharacterSpawnGeneration()!=x.generation)return "generation_changed";
    if(p.peerGeneration!=(x.self==x.host?x.epoch.clientGeneration:x.epoch.hostGeneration))return "peer_generation_changed";
    return "";
}
bool Current(){return !*CurrentFailure();}
// Upstream liveness owned by the load barrier or the player channel. Those
// owners end the session with their own reason in the same Session tick;
// failing here first masked it.
bool UpstreamLiveness(const char* why){
    return !std::strcmp(why,"player_unbound")||!std::strcmp(why,"load_not_gameplay_ready")||!std::strcmp(why,"player_failed");
}
void Revoke(){
    AlienReplicaNativeObserveSource(nullptr);
    AlienPerceptionReset();
    NpcPairedNativeRemove(authored_alien::Candidate().path);
    NpcPairedNativeClearSourceAlien();AlienTraversalNativeClearSource();AlienRelocationNativeClearSource();NpcPoseResetAlien();
    NativeHealthSyncRemove(authored_alien::Candidate().path);AlienReplicaNativeReset();AlienLifecycleNativeReset();
}
aw::Packet Envelope(aw::Kind kind){aw::Packet p;p.kind=kind;p.epoch=x.epoch;p.loadSequence=x.loadSequence;
    if(kind!=aw::Kind::Ready){p.revision=x.stats.revision;p.incarnation=x.stats.incarnation;p.present=x.stats.present;}p.sourceMs=Now();return p;}
bool Send(const aw::Packet& p,bool reliable=true){
    uint8_t bytes[aw::MaxBytes];const auto n=aw::Encode(p,bytes,sizeof(bytes));if(!n)return false;
    if(local.stats.recording){
        if(local.records>=100000||Now()-local.sourceStart>120000)return false;
        uint8_t header[12]{};np::Put(header,Now()-local.sourceStart,4);np::Put(header+4,n,4);
        np::Put(header+8,npc_snapshot::Checksum(bytes,n),4);
        local.file.write(reinterpret_cast<char*>(header),sizeof(header));local.file.write(reinterpret_cast<char*>(bytes),n);
        if(!local.file){local.stats.failed=true;return false;}
        if(!local.records&&p.kind==aw::Kind::Lifecycle&&!p.present&&p.revision==1)local.initialAbsenceWritten=true;
        ++local.records;++x.stats.sent;return true;
    }
    if(local.stats.prepared||local.stats.replaying)return local.injecting||x.self==ReplayClient;
    if(SteamTransport::Get().Send(x.peer,bytes,uint32_t(n),reliable?P2PSend::Reliable:P2PSend::UnreliableNoDelay)){++x.stats.sent;return true;}return false;
}
void Fail(const char* reason){
    if(x.stats.failed)return;
    if(x.haveLife&&x.stats.revision&&!local.stats.recording&&!local.stats.prepared&&!local.stats.replaying&&x.peer){
        uint8_t bytes[aw::MaxBytes];const auto size=aw::Encode(Envelope(aw::Kind::Abort),bytes,sizeof(bytes));
        if(size){abortDelivery={x.peer,Now()+5000,Now(),std::vector<uint8_t>(bytes,bytes+size)};RetryAbort();}
    }
    x.stats.failed=true;x.stats.ready=false;x.stats.reason=reason;
    if(local.stats.recording||local.stats.prepared||local.stats.replaying)local.stats.failed=true;
    Revoke();AIMP_ERR("Alien channel failed: %s; exact native cleanup requested",reason);
}
bool EmitState(aw::Kind kind,const np::State& state,uint32_t mode=0,bool reliable=true,uint64_t relocation=0,const alien_activity::Sample& activity={},uint32_t driveSequence=0,uint32_t driveSegment=0){
    uint8_t bytes[np::MaxBytes];const auto n=np::Encode(false,state,bytes,sizeof(bytes));if(!n)return false;
    auto p=Envelope(kind);p.payload=bytes;p.size=n;p.sourceMode=mode;p.relocationRevision=relocation;p.activity=activity;
    p.driveSequence=driveSequence;p.driveSegment=driveSegment;return Send(p,reliable);
}
bool MotionReceiptMatches(const SubmittedMotion& expected,const aw::Packet& packet){
    if(expected.mode!=packet.sourceMode||!alien_activity::Same(expected.activity,packet.activity)||
       expected.driveSequence!=packet.driveSequence||expected.driveSegment!=packet.driveSegment)return false;
    uint8_t bytes[np::MaxBytes];const auto size=np::Encode(false,expected.state,bytes,sizeof(bytes));
    return size&&size==packet.size&&!memcmp(bytes,packet.payload,size);
}
bool EmitPair(aw::Kind kind,const npc_paired::Event& event){
    npc_paired::Packet packet;packet.kind=kind==aw::Kind::Pair?npc_paired::Kind::State:npc_paired::Kind::Applied;
    packet.epoch=x.epoch;packet.event=event;uint8_t bytes[npc_paired::MaxBytes];
    const auto n=npc_paired::Encode(packet,bytes,sizeof(bytes));if(!n)return false;
    auto p=Envelope(kind);p.payload=bytes;p.size=n;return Send(p);
}
bool EmitTraversal(aw::Kind kind,const alien_traversal::Event& event){
    uint8_t payload[alien_traversal::Bytes];const auto n=alien_traversal::Encode(event,payload,sizeof(payload));if(!n)return false;
    auto packet=Envelope(kind);packet.payload=payload;packet.size=n;return Send(packet,kind!=aw::Kind::TraversalHeartbeat);
}
bool EmitRelocation(aw::Kind kind,const alien_relocation::Event& event){
    uint8_t payload[alien_relocation::Bytes];const auto n=alien_relocation::Encode(event,payload,sizeof(payload));if(!n)return false;
    auto packet=Envelope(kind);packet.payload=payload;packet.size=n;return Send(packet,true);
}
void ChangeLifetime(bool present,const NpcPositionActor& actor){
    if(x.stats.revision==UINT64_MAX||(present&&x.nextIncarnation==UINT32_MAX)){Fail("alien_lifecycle_counter_exhausted");return;}
    ++x.stats.revision;x.stats.present=present;x.haveLife=true;x.stats.peerApplied=local.stats.recording;
    if(present)x.stats.incarnation=++x.nextIncarnation;
    x.sourceId=present?actor.id:0;x.sourceBody=present?uint32_t(actor.body):0;
    x.sourceActor=present?actor:NpcPositionActor{};x.sourceHealthRevision=0;
    x.sourceRetiringAt=0;
    x.lifeStarted=Now();x.nextLife=x.nextHealth=x.nextPair=0;x.healthSequence=x.motionSequence=0;x.sourceCursor={};
    x.motionAcknowledged=x.healthAcknowledged=x.poseSubmitted=false;x.haveMotion=x.haveHealth=false;x.healthPendingAt=0;
    x.submitted.clear();x.submittedMotion=0;
    x.ResetDependencies();
    x.poseRelocation=0;x.poseSequence=0;
    x.drive={};x.activity={};x.haveDrive=false;x.driveReceived=x.submittedDrive=x.sourceDriveSequence=0;x.rawDrives.clear();
    x.motionDriveSequence=x.motionDriveSegment=0;
    AlienReplicaNativeObserveSource(present?&actor:nullptr);
    x.pairs.clear();x.lastSourcePair={};x.stats.ready=false;
    x.traversals.clear();x.lastSourceTraversal={};x.appliedTraversal={};x.heartbeat={};x.nextTraversal=0;
    x.lastSourceRelocation={};
}
np::State State(const NpcPositionActor& actor){np::State s;s.epoch=x.epoch;s.path=actor.path;s.incarnation=x.stats.incarnation;
    s.health=actor.health;s.yaw=actor.yaw;s.yawValid=actor.yawValid;s.paired=actor.paired;s.sampleTimeMs=Now();
    memcpy(s.root,actor.root,12);memcpy(s.physics,actor.physics,12);return s;}
void HostHealth(const np::State& state,uint32_t now){
    if(x.haveHealth&&state.health==x.health.health)return;
    if(!x.haveHealth||x.healthAcknowledged)x.healthPendingAt=now;
    x.health=state;x.health.sequence=++x.healthSequence;x.haveHealth=true;x.healthAcknowledged=false;x.nextHealth=0;
    if(!x.health.sequence)Fail("alien_health_sequence_exhausted");
    else if(local.stats.recording){EmitState(aw::Kind::Health,x.health);x.healthAcknowledged=true;x.nextHealth=now+1000;}
}
void CollectHostActions(const NpcPositionActor& actor,uint32_t now){
    npc_paired::Event event;
    for(unsigned n=0;n<64&&NpcPairedNativeCapture(actor,event);++n){
        event.incarnation=x.stats.incarnation;
        if(!x.lastSourcePair.actionRevision||!npc_paired::SameAction(x.lastSourcePair,event)||
           x.lastSourcePair.phase!=event.phase||x.lastSourcePair.end!=event.end){
            if(x.pairs.size()>=8){Fail("alien_pair_delivery_overflow");return;}
            x.pairs.push_back({event,now});x.lastSourcePair=event;
        }
        NpcPairedNativeCaptured(actor,event.actionRevision,event.eventSequence);
    }
    if(NpcPairedNativeSourceFailed(actor)){Fail("alien_native_pair_source_lifetime_lost");return;}
    alien_traversal::Event traversal;
    while(AlienTraversalNativeCapture(actor,traversal)){
        if(!alien_traversal::SameAction(traversal,x.lastSourceTraversal)||traversal.phase!=x.lastSourceTraversal.phase){
            if(x.traversals.size()>=8){Fail("alien_traversal_delivery_overflow");return;}
            x.traversals.push_back({traversal,now});
        }
        if(traversal.phase==alien_traversal::Phase::Running)EmitTraversal(aw::Kind::TraversalHeartbeat,traversal);
        x.lastSourceTraversal=traversal;AlienTraversalNativeCaptured(traversal.revision,traversal.sequence);
    }
    if(AlienTraversalNativeSourceFailed(actor)){Fail("alien_native_traversal_source_failed");return;}
    alien_relocation::Event relocation;
    while(AlienRelocationNativeCapture(actor,relocation)){
        if(relocation.revision<=x.lastSourceRelocation.revision||x.relocations.size()>=8){Fail("alien_native_relocation_source_order_or_overflow");return;}
        x.relocations.push_back({relocation,now});x.lastSourceRelocation=relocation;
        AlienRelocationNativeCaptured(actor,relocation.revision);
    }
    if(AlienRelocationNativeSourceFailed(actor))Fail("alien_native_relocation_source_failed");
}
void SendHostActions(uint32_t now){
    if(!x.stats.peerApplied)return;
    if(!x.pairs.empty()&&now-x.pairs.front().receivedAt>kPeerReceiptMs){Fail("alien_peer_pair_receipt_timeout");return;}
    for(auto& row:x.pairs){
        if(row.sentAt&&(&row!=&x.pairs.front()||int32_t(now-x.nextPair)<0))continue;
        if(!row.sentAt&&row.event.phase!=npc_paired::Phase::Ended&&now-row.event.sampleTimeMs>250){Fail("alien_pair_expired_before_send");return;}
        if(!EmitPair(aw::Kind::Pair,row.event))break;row.sentAt=now;x.nextPair=now+100;
    }
    if(local.stats.recording)while(!x.pairs.empty()&&x.pairs.front().sentAt)x.pairs.pop_front();
    if(!x.traversals.empty()&&now-x.traversals.front().receivedAt>kPeerReceiptMs){Fail("alien_peer_traversal_receipt_timeout");return;}
    for(auto& row:x.traversals){
        if(row.sentAt&&(&row!=&x.traversals.front()||int32_t(now-x.nextTraversal)<0))continue;
        if(!row.sentAt&&row.event.phase==alien_traversal::Phase::Running&&now-row.event.beganMs>250){Fail("alien_traversal_expired_before_send");return;}
        if(!EmitTraversal(aw::Kind::Traversal,row.event))break;row.sentAt=now;x.nextTraversal=now+100;
    }
    if(local.stats.recording)while(!x.traversals.empty()&&x.traversals.front().sentAt)x.traversals.pop_front();
    if(!x.relocations.empty()){
        auto& row=x.relocations.front();
        if(now-row.receivedAt>kPeerReceiptMs){Fail("alien_peer_relocation_receipt_timeout");return;}
        if(!row.sent&&uint32_t(now-row.event.sourceMs)>250){Fail("alien_relocation_expired_before_send");return;}
        if(x.haveMotion&&(!row.sent||uint32_t(now-row.sentAt)>=100)&&EmitRelocation(aw::Kind::Relocation,row.event)){
            row.sent=true;row.sentAt=now;
            if(local.stats.recording)x.relocations.pop_front();
        }
    }
}
bool SourceActionsEnded(){return (!x.lastSourcePair.actionRevision||x.lastSourcePair.phase==npc_paired::Phase::Ended)&&
    (!x.lastSourceTraversal.revision||x.lastSourceTraversal.phase==alien_traversal::Phase::Ended)&&
    (!x.sourceActor.body||AlienRelocationNativeSourceIdle(x.sourceActor));}
void HostTick(){
    const auto now=Now();AlienLifecycleCapture capture;
    if(x.haveLife&&x.stats.present){
        const auto receipt=NativeAlienHealthSourceRead(x.sourceActor);
        if(receipt.failed){Fail("alien_host_health_commit_identity_changed");return;}
        if(receipt.valid&&receipt.revision>x.sourceHealthRevision){
            x.sourceHealthRevision=receipt.revision;auto state=x.haveHealth?x.health:State(x.sourceActor);
            state.health=receipt.health;state.sampleTimeMs=receipt.capturedAt;HostHealth(state,now);
            if(x.stats.failed)return;
        }
        // Native terminal receipts survive their original body's disappearance.
        // Drain the old incarnation before inspecting/publishing its replacement.
        CollectHostActions(x.sourceActor,now);if(x.stats.failed)return;
        HidingKillChannelCollectSource();if(HidingKillChannelRead().failed){Fail("alien_hiding_kill_source_failed");return;}
        SendHostActions(now);if(x.stats.failed)return;
    }
    if(!AlienLifecycleNativeCapture(capture)||!capture.logical||capture.pending){
        if(!x.sourcePendingAt)x.sourcePendingAt=now;
        if((!x.haveLife&&now-x.started>kPeerReceiptMs)||now-x.sourcePendingAt>kPeerReceiptMs)Fail("alien_host_logical_binding_timeout");return;
    }
    x.sourcePendingAt=0;
    const bool changed=!x.haveLife||capture.present!=x.stats.present||
        (capture.present&&(capture.actor.id!=x.sourceId||capture.actor.body!=x.sourceBody));
    if(changed){
        if(x.haveLife&&(!SourceActionsEnded()||!x.pairs.empty()||!x.traversals.empty()||!x.relocations.empty()||!HidingKillChannelSourceRetired())){
            if(!x.sourceRetiringAt)x.sourceRetiringAt=now;
            if(now-x.sourceRetiringAt>kNativeApplicationMs)Fail("alien_lifecycle_waiting_native_action_terminal_receipts");
            return;
        }
        if(x.haveLife&&x.haveHealth&&!x.healthAcknowledged&&!local.stats.recording){
            if(now-x.healthPendingAt>kNativeApplicationMs){Fail("alien_lifecycle_changed_before_health_receipt");return;}
            if(int32_t(now-x.nextHealth)>=0){EmitState(aw::Kind::Health,x.health);x.nextHealth=now+100;}
            return;
        }
        ChangeLifetime(capture.present,capture.actor);if(x.stats.failed)return;
    }else x.sourceRetiringAt=0;
    if(int32_t(now-x.nextLife)>=0){Send(Envelope(aw::Kind::Lifecycle));x.nextLife=now+(x.stats.peerApplied?1000:100);}
    if(!x.stats.peerApplied&&now-x.lifeStarted>kPeerReceiptMs){Fail("alien_peer_lifecycle_timeout");return;}
    NpcPoseObserveAlien(capture.present?&capture.actor:nullptr,true);
    NpcPairedNativeObserveAlien(capture.present?&capture.actor:nullptr,true);
    if(!capture.present){x.stats.ready=x.stats.peerApplied&&AlienLifecycleNativeBootstrapReady();x.stats.reason=x.stats.ready?"native_absence_agreed":"waiting_peer_absence";return;}
    if(!NativeAlienHealthSourceObserve(capture.actor)){Fail("alien_host_health_capture_binding_refused");return;}
    if(int32_t(now-x.nextCapture)<0)return;x.nextCapture=now+50;
    const auto& drive=capture.drive;
    if(capture.driveAvailable&&drive.sequence!=x.sourceDriveSequence){
        uint64_t relocation=0;
        if(AlienRelocationNativeSourceBarrier(capture.actor,drive.sourceMs,relocation)){
            uint8_t payload[alien_drive::Bytes];const auto size=alien_drive::Encode(drive,payload,sizeof(payload));
            auto p=Envelope(aw::Kind::Drive);p.payload=payload;p.size=size;p.relocationRevision=relocation;
            if(size&&Send(p,false)){x.sourceDriveSequence=drive.sequence;x.driveRelocation=relocation;}
        }
    }
    if(capture.driveFailed){Fail("alien_native_drive_source_failed");return;}
    auto state=State(capture.actor);state.sampleTimeMs=capture.sampledMs;
    state.sequence=++x.motionSequence;if(!state.sequence){Fail("alien_motion_sequence_exhausted");return;}
    // Alien4E source ownership is proven by the actual native action journal;
    // its attacker need not carry the victim's paired actor flag.
    state.paired=state.paired||(x.lastSourcePair.actionRevision&&x.lastSourcePair.phase!=npc_paired::Phase::Ended);
    avatar::Frame frame;uint64_t rig=0;uint32_t sampled=0;float physical[3]{};
    const bool pose=NpcPoseCapture(capture.actor,frame,rig,sampled,physical);
    // Activity evidence is captured with this raw root. Cached pose has no
    // matching activity receipt, so retain its independent presentation clock.
    const auto selected=alien_source::Select(x.sourceCursor,state,capture.sourceMode,pose,frame,sampled,physical,Now(),false);
    state=selected.motion;
    uint64_t motionRelocation=0;
    if(selected.motionReady&&AlienRelocationNativeSourceBarrier(capture.actor,state.sampleTimeMs,motionRelocation)){
        // Raw fallback carries its own current native mode. Unsupported modes
        // still hold in the native receiver; type1 movement belongs to traversal.
        if(x.haveMotion&&(capture.activity.actionRevision<x.activity.actionRevision||
            (capture.activity.actionRevision==x.activity.actionRevision&&!alien_activity::SameAction(capture.activity,x.activity)))){
            Fail("alien_source_action_incarnation_changed");return;}
        if(aw::HeaderBytes+alien_activity::DescriptorBytes(capture.activity)+np::HeaderBytes+4*state.path.count>aw::MaxBytes){
            Fail("alien_authored_activity_packet_budget_exceeded");return;}
        x.sourceMode=selected.mode;x.motion=state;x.activity=capture.activity;x.haveMotion=true;x.motionRelocation=motionRelocation;
        x.motionDriveSequence=capture.driveAvailable?drive.sequence:0;x.motionDriveSegment=capture.driveAvailable?drive.segment:0;
        if(EmitState(aw::Kind::Motion,state,x.sourceMode,false,motionRelocation,x.activity,x.motionDriveSequence,x.motionDriveSegment)){
            if(x.submitted.size()==64)x.submitted.pop_front();x.submitted.push_back({state,x.sourceMode,x.activity,x.motionDriveSequence,x.motionDriveSegment});
        }
    }
    HostHealth(state,now);if(x.stats.failed)return;
    // Waiting on the peer's receipt: the shared peer bound (previously 5/15 s).
    if(!local.stats.recording&&!x.healthAcknowledged&&now-x.healthPendingAt>kPeerReceiptMs){
        Fail("alien_peer_health_receipt_timeout");return;
    }
    if(int32_t(now-x.nextHealth)>=0){EmitState(aw::Kind::Health,x.health);x.nextHealth=now+(x.healthAcknowledged?1000:100);}
    uint64_t poseRelocation=0;
    if(selected.poseReady&&AlienRelocationNativeSourceBarrier(capture.actor,sampled,poseRelocation)){
        x.poseRelocation=poseRelocation;
        auto f=std::make_unique<npc_snapshot::Frame>();f->binding={x.epoch.hostNonce,x.epoch.hostGeneration,
            npc_pose_wire::PathKey(capture.actor.path),1,rig,x.stats.incarnation,np::Manifest};
        f->hostTick=sampled;f->presentation=frame;f->presentation.bones.sequence=state.sequence;f->maxHealth=capture.actor.maxHealth;
        std::vector<uint8_t> encoded(npc_snapshot::MaxBytes);const auto total=npc_snapshot::Encode(*f,encoded.data(),encoded.size());
        uint8_t fragment[npc_snapshot::MaxPacket];
        for(unsigned i=0;total&&i<(total+npc_snapshot::ChunkBytes-1)/npc_snapshot::ChunkBytes;++i){
            const auto n=npc_snapshot::Chunk(*f,encoded.data(),total,i,fragment);auto p=Envelope(aw::Kind::Pose);
            p.rig=rig;p.payload=fragment;p.size=n;p.relocationRevision=poseRelocation;Send(p,false);
        }
    }
    CollectHostActions(capture.actor,now);if(x.stats.failed)return;
    SendHostActions(now);if(x.stats.failed)return;
    x.stats.ready=x.stats.peerApplied&&(local.stats.recording||(x.motionAcknowledged&&x.healthAcknowledged))&&selected.poseFresh&&AlienLifecycleNativeBootstrapReady();
    x.stats.reason=x.stats.ready?"host_native_source_ready":"waiting_peer_native_baseline";
}
bool Identity(const aw::Packet& p){return p.epoch==x.epoch&&p.loadSequence==x.loadSequence;}
bool Lifetime(const aw::Packet& p){return x.haveLife&&Identity(p)&&p.revision==x.stats.revision&&
    p.incarnation==x.stats.incarnation&&p.present==x.stats.present;}
const ReceivedDrive* MotionDrive(){
    for(auto it=x.rawDrives.rbegin();it!=x.rawDrives.rend();++it)
        if(it->sample.sequence==x.motionDriveSequence&&it->sample.segment==x.motionDriveSegment&&it->relocation==x.motionRelocation)return &*it;
    return nullptr;
}
void SupplyBirth(){
    if(!x.haveLife||!x.stats.present||!x.haveMotion||x.self==x.host||x.stats.failed||x.motionRelocation||
       !x.motionDriveSequence||!x.motionDriveSegment)return;
    alien_drive::Sample drive;auto received=x.motionReceived;const auto now=Now();
    // Preserve the original source command clock. A held/interpolated command
    // is never relabelled as a captured native factory anchor.
    if(const auto* row=MotionDrive()){
        if(row->sample.ordinary&&int32_t(x.motion.sampleTimeMs-row->sample.sourceMs)>=0&&uint32_t(x.motion.sampleTimeMs-row->sample.sourceMs)<=250){
            drive=row->sample;if(uint32_t(now-row->receivedAt)>uint32_t(now-received))received=row->receivedAt;
        }
    }
    AlienLifecycleNativeSupplyBirth(x.host,x.stats.revision,x.motion,x.activity,x.sourceMode,drive,received);
}
bool RetainRawDrive(const alien_drive::Sample& sample,uint32_t receivedAt,uint64_t relocation){
    for(const auto& row:x.rawDrives)if(row.sample.sequence==sample.sequence){
        if(!alien_drive::Same(row.sample,sample)||row.relocation!=relocation){Fail("alien_raw_drive_identity_changed");return false;}
        return true; // A duplicate never renews the original lease.
    }
    if(x.rawDrives.size()==32)x.rawDrives.pop_front();
    x.rawDrives.push_back({sample,receivedAt,relocation});return true;
}
void ClientTick(bool terminal=false){
    const auto n=AlienLifecycleNativeRead();if(n.birthFailed){Fail(n.birthReason);return;}
    if(n.failed){Fail(n.reason);return;}
    if(!x.haveLife)return;
    if(n.appliedRevision!=x.stats.revision||n.incarnation!=x.stats.incarnation||n.present!=x.stats.present)return;
    const auto now=Now();
    if(int32_t(now-x.nextLife)>=0){Send(Envelope(aw::Kind::LifecycleApplied));x.nextLife=now+100;x.stats.peerApplied=true;}
    if(!x.stats.present){x.stats.ready=true;x.stats.reason="native_absence_applied";return;}
    AlienReplicaOwnerBinding binding;if(!AlienLifecycleNativeBinding(binding)||binding.incarnation!=x.stats.incarnation)return;
    NpcPoseObserveAlien(&binding.actor,false);NpcPairedNativeObserveAlien(&binding.actor,false);
    if(x.haveHealth){
        if(!NativeAlienHealthSyncSubmit(binding,x.health.sequence,x.health.health)){Fail("alien_native_health_submission_refused");return;}
        const auto health=NativeHealthSyncRead();
        for(const auto& h:health.rows)if(h.active&&np::SamePath(h.path,binding.actor.path)){
            if(h.failed){Fail(h.reason);return;}
            if(h.appliedRevision==x.health.sequence&&h.current==x.health.health&&(!h.current?h.deathRequested:true)){
                x.healthAcknowledged=true;if(int32_t(now-x.nextHealth)>=0){EmitState(aw::Kind::HealthApplied,x.health);x.nextHealth=now+100;}
            }
        }
    }
    if(!x.relocations.empty()){
        auto& pending=x.relocations.front();const auto& event=pending.event;
        if(!pending.clockValidated&&x.clock.ready){
            const auto age=int32_t(x.clock.At(now,0)-event.sourceMs);
            if(age>250||age< -50){Fail("alien_relocation_source_clock_expired");return;}
            // The clock can tighten, never renew, the original packet lease.
            const auto originalAge=uint32_t(now-pending.receivedAt);
            if(age>0&&uint32_t(age)>originalAge)pending.receivedAt=now-uint32_t(age);
            pending.clockValidated=true;
        }
        if(!terminal&&!pending.submitted&&pending.clockValidated&&uint32_t(now-pending.receivedAt)<=250&&
           (!x.haveHealth||x.health.health)&&(!x.haveMotion||x.motion.health))
            pending.submitted=AlienReplicaNativeSubmitRelocation(binding,event,pending.receivedAt);
        const auto applied=AlienReplicaNativeRead().relocationApplied;
        if(x.NativeReceiptReady(applied)){
            if(EmitRelocation(aw::Kind::RelocationApplied,event)){
                x.CommitNativeReceipt(applied);
                x.motionAcknowledged=x.poseSubmitted=false;
            }
        }else if((!pending.submitted&&uint32_t(now-pending.receivedAt)>250)||uint32_t(now-pending.receivedAt)>5000){
            Fail("alien_relocation_native_receipt_timeout");return;
        }
    }
    // Receipt-time clock observations are independent of native application.
    // A post-reset root/drive cannot enter ordinary interpolation until its
    // exact native relocation has completed; holding never renews packet age.
    const bool relocationAdmitted=x.relocations.empty()||x.relocations.front().submitted;
    if(!terminal&&relocationAdmitted&&x.haveMotion&&x.MotionReady(now)&&x.submittedMotion!=x.motion.sequence){
        const bool activityReady=AlienReplicaNativeSubmitActivity(binding,x.activity,x.motionReceived);
        if(activityReady)if(const auto* row=MotionDrive())AlienReplicaNativeSubmitDrive(binding,row->sample,row->receivedAt);
        if(activityReady&&AlienReplicaNativeSubmit(binding,x.motion,x.motionReceived,x.sourceMode,x.motionDriveSequence,x.motionDriveSegment)){
            x.submittedMotion=x.motion.sequence;++x.stats.motionSubmitted;
            if(x.submitted.size()==64)x.submitted.pop_front();x.submitted.push_back({x.motion,x.sourceMode,x.activity,x.motionDriveSequence,x.motionDriveSegment});
        }
    }
    if(!terminal&&relocationAdmitted&&x.haveDrive&&x.DriveReady(now)&&x.submittedDrive!=x.drive.sequence&&
       AlienReplicaNativeSubmitDrive(binding,x.drive,x.driveReceived))x.submittedDrive=x.drive.sequence;
    const auto motion=AlienReplicaNativeRead();if(motion.failed){Fail(motion.state);return;}
    if(!x.traversals.empty()){
        const auto& pending=x.traversals.front();const auto& event=pending.event;
        AlienReplicaNativeSubmitTraversal(binding,event,pending.receivedAt);
        const auto applied=AlienReplicaNativeRead().traversalApplied;
        if(alien_traversal::SameAction(event,applied)&&applied.phase==event.phase&&applied.end==event.end&&
           (applied.sequence==event.sequence||np::Newer(applied.sequence,event.sequence))){
            if(EmitTraversal(aw::Kind::TraversalApplied,event)){x.appliedTraversal=event;x.traversals.pop_front();}
        }else if(now-pending.receivedAt>kNativeApplicationMs){Fail("alien_traversal_native_receipt_timeout");return;}
    }
    if(!terminal&&x.heartbeat.revision&&now-x.heartbeatAt<=250)AlienReplicaNativeSubmitTraversalHeartbeat(binding,x.heartbeat,x.heartbeatAt);
    const npc_snapshot::Binding poseBinding{x.epoch.hostNonce,x.epoch.hostGeneration,npc_pose_wire::PathKey(binding.actor.path),1,x.poseRig,x.stats.incarnation,np::Manifest};
    const bool posePrepared=x.poseSubmitted&&NpcPoseNativeReady(binding.actor,poseBinding);
    const bool gameplayPose=motion.traversalOwned||NpcPairedNativeOwned(binding.actor)||NpcPoseGameplayReady(binding.actor,poseBinding);
    if(x.haveMotion&&x.MotionReady(now)&&
       motion.baseline&&motion.row.applied&&motion.application.valid&&motion.appliedSequence&&
       motion.application.source.sequence==motion.appliedSequence&&posePrepared&&gameplayPose){
        for(const auto& applied:x.submitted)if(applied.state.sequence==motion.appliedSequence){
            x.motionAcknowledged=true;if(int32_t(now-x.nextAck)>=0){EmitState(aw::Kind::MotionApplied,applied.state,applied.mode,true,0,applied.activity,applied.driveSequence,applied.driveSegment);x.nextAck=now+100;}
            break;
        }
    }
    if(!x.pairs.empty()){
        auto& pending=x.pairs.front();auto& event=pending.event;
        NpcPairedNativeSubmit(binding.actor,x.epoch,event,pending.receivedAt);
        npc_paired::Event applied;uint32_t mash=0;
        if(NpcPairedNativeRead(binding.actor,applied,mash)&&npc_paired::SameAction(event,applied)&&applied.eventSequence==event.eventSequence&&
           applied.phase==event.phase&&applied.end==event.end){
            if(EmitPair(aw::Kind::PairApplied,applied)){x.pairApplied=applied.eventSequence;x.appliedPair=applied;x.pairs.pop_front();}
        }
        else if(now-pending.receivedAt>kNativeApplicationMs){Fail("alien_pair_native_application_timeout");return;}
    }
    if(terminal)return;
    x.stats.ready=x.stats.peerApplied&&x.motionAcknowledged&&x.healthAcknowledged&&posePrepared&&gameplayPose&&
        x.haveDrive&&x.submittedDrive&&motion.driveAvailable&&x.relocations.empty()&&
        x.MotionReady(now)&&x.DriveReady(now);
    x.stats.reason=x.stats.ready?"client_native_baseline_applied":"waiting_native_motion_pose_health";
}
}
bool AlienChannelPrime(uint64_t host,uint64_t self,uint32_t expectedGeneration){
    if(!Legacy())return true;
    return AlienLifecycleNativePrime(host,self,expectedGeneration);}
bool AlienChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count){
    if(x.stats.failed)return false;
    if(!Legacy()){
        if(x.stats.prepared)return x.host==host&&Has(admitted,count,x.peer); // upstream owners end a changed session
        const auto p=PlayerChannelAdmissionRead();const auto load=LoadChannelRead();const auto self=SteamTransport::Get().SelfSteamId();
        if(!host||!self||!p.bound||!p.physical||p.failed||!p.peer||!Has(admitted,count,p.peer)||
           !load.enabled||!load.gameplayReady||load.restartRequired||load.host!=host||p.host!=host)return false;
        np::Epoch epoch{load.hostNonce,load.clientNonce,self==host?p.generation:p.peerGeneration,self==host?p.peerGeneration:p.generation};
        if(!AlienPerceptionBegin(host,self,epoch,p.generation))return false;
        x.host=host;x.self=self;x.peer=p.peer;x.epoch=epoch;x.loadSequence=load.sequence;x.generation=p.generation;
        x.ownLocalEpoch=p.localEpoch;x.peerLocalEpoch=p.peerEpoch;x.started=Now();
        x.stats.prepared=x.stats.ready=true;x.stats.reason="generic_npc_sync_owns_alien";return true;
    }
    if(x.stats.prepared){
        const char* why=host!=x.host?"authority_changed":!Has(admitted,count,x.peer)?"peer_not_admitted":CurrentFailure();
        if(*why&&UpstreamLiveness(why))return false; // Idle; the upstream owner fails the session.
        if(*why){if(!x.stats.failed)AIMP_ERR("Alien channel: admission no longer current: %s",why);Fail("alien_admitted_load_changed");}
        return !x.stats.failed&&x.stats.ready;}
    const auto p=PlayerChannelAdmissionRead();const auto load=LoadChannelRead();const auto self=SteamTransport::Get().SelfSteamId();
    if(!host||!self||!p.bound||!p.physical||p.failed||!p.peer||!Has(admitted,count,p.peer)||
       !load.enabled||!load.gameplayReady||load.restartRequired||load.host!=host||p.host!=host)return false;
    np::Epoch epoch{load.hostNonce,load.clientNonce,self==host?p.generation:p.peerGeneration,self==host?p.peerGeneration:p.generation};
    if(!AlienLifecycleNativeBegin(host,self,epoch,p.generation))return false;
    if(!AlienPerceptionBegin(host,self,epoch,p.generation)){AlienLifecycleNativeReset();return false;}
    x.host=host;x.self=self;x.peer=p.peer;x.epoch=epoch;x.loadSequence=load.sequence;x.generation=p.generation;
    x.ownLocalEpoch=p.localEpoch;x.peerLocalEpoch=p.peerEpoch;x.started=Now();x.stats.prepared=true;x.stats.reason="waiting_lifecycle_baseline";return false;
}
bool AlienChannelGameplayOpen(){
    if(!Legacy())return x.stats.prepared&&!x.stats.failed&&x.stats.ready;
    return x.stats.prepared&&!x.stats.failed&&x.stats.ready&&Current()&&
        AlienLifecycleNativeCommitBootstrap(x.host,x.epoch,x.generation);
}
void AlienChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool){
    if(!Legacy())return;
    RetryAbort();
    if(local.stats.recording||local.stats.prepared||local.stats.replaying)return;
    AlienChannelPrepare(host,admitted,count);if(!x.stats.prepared||x.stats.failed||!Current())return;
    const auto lifecycle=AlienLifecycleNativeRead();if(lifecycle.birthFailed){Fail(lifecycle.birthReason);return;}
    if(lifecycle.failed){Fail(lifecycle.reason);return;}
    npc_paired::Event fault;if(NpcPairedNativeTakeFaultAlien(fault)){Fail("alien_native_pair_failure");return;}
    const auto perception=AlienPerceptionRead();if(perception.failed){Fail(perception.state);return;}
    if(x.self==x.host)HostTick();else ClientTick();
}
bool AlienChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||np::Get(data,4)!=aw::Magic)return false;
    if(!Legacy()){++x.stats.rejected;return true;} // a legacy peer; its packets are counted, never applied
    aw::Packet p;
    if(!x.stats.prepared||x.stats.failed||sender!=x.peer||!Current()||
       ((local.stats.prepared||local.stats.replaying)&&(!local.injecting||sender!=ReplayHost))||
       !aw::Decode(data,size,p)||!Identity(p)){++x.stats.rejected;return true;}
    ++x.stats.received;
    if(p.kind==aw::Kind::Abort){Fail("alien_peer_native_abort");return true;}
    if(x.terminalAt&&x.self!=x.host){
        // The death lease cannot admit a new lifetime, movement stream or
        // action owner. Only existing native action endings and health drain.
        if(p.kind==aw::Kind::Pair){npc_paired::Packet pair;npc_paired::Decode(p.payload,p.size,pair);
            const auto& prior=x.pairs.empty()?x.appliedPair:x.pairs.back().event;
            if(pair.event.phase!=npc_paired::Phase::Ended||!npc_paired::SameAction(prior,pair.event)){++x.stats.rejected;return true;}}
        else if(p.kind==aw::Kind::Traversal){alien_traversal::Event event;alien_traversal::Decode(p.payload,p.size,event);
            const auto& prior=x.traversals.empty()?x.appliedTraversal:x.traversals.back().event;
            if(event.phase!=alien_traversal::Phase::Ended||!alien_traversal::SameAction(prior,event)){++x.stats.rejected;return true;}}
        else if(p.kind==aw::Kind::Relocation){alien_relocation::Event event;alien_relocation::Decode(p.payload,p.size,event);
            // A lost ACK may be retried after death. Preserve the exact prior
            // receipt/admission, without admitting another relocation or
            // renewing a queued event's original dispatch lease.
            bool retained=alien_relocation::Same(event,x.appliedRelocation);
            for(const auto& pending:x.relocations)retained=retained||alien_relocation::Same(event,pending.event);
            if(!retained){++x.stats.rejected;return true;}}
        else if(p.kind!=aw::Kind::Health){++x.stats.rejected;return true;}
    }
    if(x.self==x.host){
        if(p.kind==aw::Kind::Ready){x.nextLife=0;return true;}
        if(!Lifetime(p)){++x.stats.rejected;return true;}
        if(p.kind==aw::Kind::LifecycleApplied){x.stats.peerApplied=true;return true;}
        if(p.kind==aw::Kind::HealthApplied){np::State applied;np::Decode(false,p.payload,p.size,applied);
            if(x.haveHealth&&applied.sequence==x.health.sequence&&applied.health==x.health.health)x.healthAcknowledged=true;
            else ++x.stats.rejected;return true;}
        if(p.kind==aw::Kind::MotionApplied){np::State applied;np::Decode(false,p.payload,p.size,applied);
            const bool matched=x.haveMotion&&std::any_of(x.submitted.begin(),x.submitted.end(),
                [&](const auto& sent){return sent.state.sequence==applied.sequence&&MotionReceiptMatches(sent,p);});
            if(matched)x.motionAcknowledged=true;else ++x.stats.rejected;return true;}
        if(p.kind==aw::Kind::PairApplied){npc_paired::Packet applied;npc_paired::Decode(p.payload,p.size,applied);
            if(!x.pairs.empty()&&npc_paired::SameAction(x.pairs.front().event,applied.event)&&
               x.pairs.front().event.eventSequence==applied.event.eventSequence&&x.pairs.front().event.phase==applied.event.phase&&
               x.pairs.front().event.end==applied.event.end){x.pairs.pop_front();x.nextPair=0;}else ++x.stats.rejected;return true;}
        if(p.kind==aw::Kind::TraversalApplied){alien_traversal::Event applied;alien_traversal::Decode(p.payload,p.size,applied);
            if(!x.traversals.empty()){const auto& front=x.traversals.front().event;
                if(alien_traversal::SameAction(front,applied)&&front.sequence==applied.sequence&&front.phase==applied.phase&&front.end==applied.end){
                    x.traversals.pop_front();x.nextTraversal=0;return true;}}
            ++x.stats.rejected;return true;}
        if(p.kind==aw::Kind::RelocationApplied){alien_relocation::Event applied;alien_relocation::Decode(p.payload,p.size,applied);
            if(!x.relocations.empty()&&x.relocations.front().sent&&alien_relocation::Same(x.relocations.front().event,applied))x.relocations.pop_front();
            else ++x.stats.rejected;return true;}
        ++x.stats.rejected;return true;
    }
    if(p.kind==aw::Kind::Lifecycle){
        if(p.revision<x.stats.revision||(p.revision==x.stats.revision&&x.haveLife&&
           (p.present!=x.stats.present||p.incarnation!=x.stats.incarnation))){++x.stats.rejected;return true;}
        if(p.revision!=x.stats.revision){
            if(p.incarnation<x.stats.incarnation){++x.stats.rejected;return true;}
            if(x.LifecycleBlocked(x.stats.revision,p.revision)){Fail("alien_lifecycle_changed_before_relocation_receipt");return true;}
            NpcPairedNativeRemove(authored_alien::Candidate().path);NpcPoseResetAlien();AlienReplicaNativeReset();
            NativeHealthSyncRemove(authored_alien::Candidate().path);
            x.haveMotion=x.haveHealth=x.poseSubmitted=x.motionAcknowledged=x.healthAcknowledged=false;x.submittedMotion=0;
            x.drive={};x.haveDrive=false;x.driveReceived=x.submittedDrive=0;x.rawDrives.clear();
            x.motionDriveSequence=x.motionDriveSegment=0;
            x.ResetDependencies();
            x.submitted.clear();
            x.pairs.clear();x.appliedPair={};x.pairApplied=0;x.poses.reset();x.poseRig=0;x.stats.peerApplied=x.stats.ready=false;
            x.poseRelocation=0;x.poseSequence=0;
            x.traversals.clear();x.appliedTraversal={};x.heartbeat={};
        }
        if(!AlienLifecycleNativeSubmit(x.host,x.epoch,p.incarnation,p.revision,p.present)){Fail("alien_lifecycle_submission_refused");return true;}
        x.stats.revision=p.revision;x.stats.incarnation=p.incarnation;x.stats.present=p.present;x.haveLife=true;x.nextLife=0;return true;
    }
    if(!Lifetime(p)||!p.present){++x.stats.rejected;return true;}
    if(p.kind==aw::Kind::Relocation){
        alien_relocation::Event event;alien_relocation::Decode(p.payload,p.size,event);
        if(event.revision==x.appliedRelocation.revision){
            if(alien_relocation::Same(event,x.appliedRelocation))EmitRelocation(aw::Kind::RelocationApplied,x.appliedRelocation);
            else ++x.stats.rejected;return true;
        }
        if(event.revision<x.appliedRelocation.revision){++x.stats.rejected;return true;}
        for(const auto& pending:x.relocations)if(pending.event.revision==event.revision){
            if(!alien_relocation::Same(pending.event,event)){Fail("alien_relocation_revision_changed");return true;}return true;
        }
        if(!x.relocations.empty()&&(event.revision<x.relocations.back().event.revision||
           int32_t(event.beganMs-x.relocations.back().event.sourceMs)<0)){
            Fail("alien_relocation_source_order_changed");return true;
        }
        const auto declaredAge=uint32_t(p.sourceMs-event.sourceMs);
        if(declaredAge>250||x.relocations.size()>=8){Fail("alien_relocation_expired_or_queue_overflow");return true;}
        // Reliable event may precede the first unreliable Motion/Drive sample.
        // Keep its fixed declared age until a real source clock can validate it.
        x.relocations.push_back({event,Now()-declaredAge});return true;
    }
    if(p.kind==aw::Kind::Traversal||p.kind==aw::Kind::TraversalHeartbeat){
        alien_traversal::Event event;alien_traversal::Decode(p.payload,p.size,event);
        if(p.kind==aw::Kind::TraversalHeartbeat){
            if(x.heartbeat.revision&&(event.revision<x.heartbeat.revision||!np::Newer(event.sequence,x.heartbeat.sequence))){++x.stats.rejected;return true;}
            const auto age=int32_t(x.clock.At(Now(),0)-event.sourceMs);
            if(!x.clock.ready||age>250||age< -50){++x.stats.rejected;return true;}
            x.heartbeat=event;x.heartbeatAt=Now()-uint32_t((std::max)(age,0));return true;
        }
        if(x.appliedTraversal.revision==event.revision&&x.appliedTraversal.sequence==event.sequence){
            if(alien_traversal::SameAction(event,x.appliedTraversal)&&event.phase==x.appliedTraversal.phase&&event.end==x.appliedTraversal.end)
                EmitTraversal(aw::Kind::TraversalApplied,x.appliedTraversal);
            else ++x.stats.rejected;return true;
        }
        if(x.appliedTraversal.revision&&(event.revision<x.appliedTraversal.revision||!np::Newer(event.sequence,x.appliedTraversal.sequence))){++x.stats.rejected;return true;}
        for(const auto& pending:x.traversals)if(event.sequence==pending.event.sequence){
            if(!alien_traversal::SameAction(event,pending.event)||event.phase!=pending.event.phase||event.end!=pending.event.end)++x.stats.rejected;return true;
        }
        uint32_t receivedAt=Now();
        if(event.phase==alien_traversal::Phase::Running){const auto age=int32_t(x.clock.At(receivedAt,0)-event.beganMs);
            if(!x.clock.ready||age>250||age< -50){Fail("alien_traversal_begin_expired");return true;}
            receivedAt-=uint32_t((std::max)(age,0));}
        if(x.traversals.size()>=8){Fail("alien_native_traversal_queue_overflow");return true;}
        x.traversals.push_back({event,receivedAt});return true;
    }
    if(p.kind==aw::Kind::Drive){
        alien_drive::Sample sample;if(!alien_drive::Decode(p.payload,p.size,sample)){++x.stats.rejected;return true;}
        if(x.haveDrive&&!np::Newer(sample.sequence,x.drive.sequence)){
            // An older authentic packet may be the exact dependency of a
            // newer Motion. Retain it for birth without rewinding playback.
            const auto age=int32_t(x.clock.At(Now(),0)-sample.sourceMs);
            if(x.clock.ready&&age>=-50&&age<=250&&
               RetainRawDrive(sample,Now()-uint32_t((std::max)(age,0)),p.relocationRevision))SupplyBirth();
            else ++x.stats.rejected;
            return true;
        }
        if(x.haveDrive&&(int32_t(sample.sourceMs-x.drive.sourceMs)<0||sample.segment<x.drive.segment)){
            Fail("alien_native_drive_source_clock_changed");return true;}
        if(!x.clock.Observe(x.epoch,sample.sourceMs,Now())){Fail("alien_native_drive_clock_discontinuity");return true;}
        const auto age=int32_t(x.clock.At(Now(),0)-sample.sourceMs);
        if(age< -50||age>250){++x.stats.rejected;return true;}
        x.drive=sample;x.haveDrive=true;
        x.ObserveDrive(p.relocationRevision,sample.sourceMs,Now()-uint32_t((std::max)(age,0)));
        if(RetainRawDrive(sample,x.driveReceived,p.relocationRevision))SupplyBirth();
        return true;
    }
    if(p.kind==aw::Kind::Motion||p.kind==aw::Kind::Health){np::State state;np::Decode(false,p.payload,p.size,state);
        auto& previous=p.kind==aw::Kind::Motion?x.motion:x.health;auto& have=p.kind==aw::Kind::Motion?x.haveMotion:x.haveHealth;
        if(have&&!np::Newer(state.sequence,previous.sequence)){
            if(p.kind==aw::Kind::Health&&state.sequence==previous.sequence&&state.health==previous.health)x.nextHealth=0;
            else ++x.stats.rejected;return true;
        }
        if(p.kind==aw::Kind::Motion&&have&&(p.activity.actionRevision<x.activity.actionRevision||
            (p.activity.actionRevision==x.activity.actionRevision&&!alien_activity::SameAction(p.activity,x.activity)))){
            Fail("alien_action_revision_or_inputs_changed");return true;}
        if(p.kind==aw::Kind::Motion&&!x.clock.Observe(x.epoch,state.sampleTimeMs,Now())){Fail("alien_source_clock_discontinuity");return true;}
        previous=state;have=true;
        if(p.kind==aw::Kind::Motion){const auto age=int32_t(x.clock.At(Now(),0)-state.sampleTimeMs);
            x.ObserveMotion(p.relocationRevision,state.sampleTimeMs,Now()-uint32_t((std::max)(age,0)));x.sourceMode=p.sourceMode;x.activity=p.activity;
            x.motionDriveSequence=p.driveSequence;x.motionDriveSegment=p.driveSegment;SupplyBirth();}
        else{x.healthReceived=Now();x.healthAcknowledged=false;x.nextHealth=0;}return true;
    }
    if(p.kind==aw::Kind::Pose){
        // Unreliable pose chunks have no replay lease of their own. Drop them
        // while their relocation is pending; only a later fresh native frame
        // can restore pose readiness after the actual transform receipt.
        if(p.relocationRevision!=x.appliedRelocation.revision){++x.stats.rejected;return true;}
        AlienReplicaOwnerBinding binding;if(!AlienLifecycleNativeBinding(binding)){++x.stats.rejected;return true;}
        NpcPoseObserveAlien(&binding.actor,false);
        if(!x.poses){x.poses=std::make_unique<npc_snapshot::Receiver>();x.poseRig=p.rig;
            npc_snapshot::Binding b{x.epoch.hostNonce,x.epoch.hostGeneration,npc_pose_wire::PathKey(binding.actor.path),1,p.rig,x.stats.incarnation,np::Manifest};
            if(!x.poses->Begin(sender,b)){Fail("alien_pose_binding_refused");return true;}}
        if(x.poseRig!=p.rig){Fail("alien_rig_changed_within_incarnation");return true;}
        const auto sequence=bones::Get(p.payload+36);
        if(sequence==x.poseSequence&&p.relocationRevision!=x.poseRelocation){Fail("alien_pose_relocation_dependency_changed");return true;}
        const auto result=x.poses->Accept(sender,p.payload,p.size,Now());
        if(result!=npc_snapshot::Result::Rejected){x.poseSequence=sequence;x.poseRelocation=p.relocationRevision;}
        if(result==npc_snapshot::Result::Complete){auto f=std::make_unique<npc_snapshot::Frame>();
            if(x.poses->Read(Now(),*f)&&x.SampleReady(p.relocationRevision,uint32_t(f->hostTick))&&
               NpcPoseSubmit(binding.actor,*f,Now())){x.poseSubmitted=true;++x.stats.poseSubmitted;}else ++x.stats.rejected;
        }else if(result==npc_snapshot::Result::Rejected)++x.stats.rejected;return true;
    }
    if(p.kind==aw::Kind::Pair){npc_paired::Packet pair;npc_paired::Decode(p.payload,p.size,pair);
        if(pair.event.eventSequence==x.pairApplied){
            if(npc_paired::SameAction(x.appliedPair,pair.event)&&x.appliedPair.phase==pair.event.phase&&x.appliedPair.end==pair.event.end)
                EmitPair(aw::Kind::PairApplied,x.appliedPair);
            else ++x.stats.rejected;return true;}
        if(x.pairApplied&&!np::Newer(pair.event.eventSequence,x.pairApplied)){++x.stats.rejected;return true;}
        for(const auto& pending:x.pairs)if(pending.event.eventSequence==pair.event.eventSequence){
            const auto& event=pending.event;
            if(!npc_paired::SameAction(event,pair.event)||event.phase!=pair.event.phase||event.end!=pair.event.end)++x.stats.rejected;return true;}
        uint32_t receivedAt=Now();
        if(pair.event.phase!=npc_paired::Phase::Ended){
            const auto age=int32_t(x.clock.At(receivedAt,0)-pair.event.sampleTimeMs);
            if(!x.clock.ready||age>250||age< -50){Fail("alien_pair_source_expired");return true;}
            receivedAt-=uint32_t((std::max)(age,0));
        }
        if(x.pairs.size()>=8){Fail("alien_pending_pair_overflow");return true;}
        x.pairs.push_back({pair.event,receivedAt});return true;
    }
    ++x.stats.rejected;return true;
}
void AlienChannelReset(){
    if(recordAdmission.active&&!local.stats.recording){AlienChannelRecordCancel();x=Context{};return;}
    // Generic mode owns nothing keyed by the Alien's path (pose, health and
    // paired rows belong to the generic NPC channel); only the perception lease.
    if(!Legacy()&&!local.stats.recording&&!local.stats.prepared&&!local.stats.replaying){AlienPerceptionReset();x=Context{};return;}
    Revoke();recordAdmission={};x=Context{};
}
bool AlienChannelDrainTerminal(uint64_t host){
    if(!Legacy())return false;
    if(!x.stats.prepared||x.stats.failed||x.terminalComplete||local.stats.recording||local.stats.prepared||local.stats.replaying)return false;
    if(!x.terminalAt){const auto p=FullPlayerRemoteGetSnapshot();if(!p.restartRequired||std::strcmp(p.reason,"player_death_restart_required"))return false;
        x.terminalAt=Now();}
    if(host!=x.host||!Current()||!TerminalIdentity()||Now()-x.terminalAt>=5000){Fail("alien_terminal_encounter_lease_ended");return false;}
    if(x.self==x.host){
        if(x.stats.present){CollectHostActions(x.sourceActor,Now());if(x.stats.failed)return false;
            const auto receipt=NativeAlienHealthSourceRead(x.sourceActor);if(receipt.failed){Fail("alien_terminal_health_identity_changed");return false;}
            if(receipt.valid&&receipt.revision>x.sourceHealthRevision){x.sourceHealthRevision=receipt.revision;auto state=x.haveHealth?x.health:State(x.sourceActor);
                state.health=receipt.health;state.sampleTimeMs=receipt.capturedAt;HostHealth(state,Now());}}
        SendHostActions(Now());
        if(x.haveHealth&&!x.healthAcknowledged&&int32_t(Now()-x.nextHealth)>=0){EmitState(aw::Kind::Health,x.health);x.nextHealth=Now()+100;}
        const bool waiting=!SourceActionsEnded()||!x.pairs.empty()||!x.traversals.empty()||!x.relocations.empty()||(x.haveHealth&&!x.healthAcknowledged);
        x.terminalComplete=!x.stats.failed&&!waiting;return !x.stats.failed&&waiting;
    }
    ClientTick(true);if(x.stats.failed)return false;
    const bool waiting=!x.pairs.empty()||!x.traversals.empty()||!x.relocations.empty()||(x.haveHealth&&!x.healthAcknowledged)||
        (x.appliedPair.actionRevision&&x.appliedPair.phase!=npc_paired::Phase::Ended)||
        (x.appliedTraversal.revision&&x.appliedTraversal.phase!=alien_traversal::Phase::Ended);
    x.terminalComplete=!waiting;return waiting;
}
bool AlienChannelRetireReady(){return !abortDelivery.peer&&!AlienReplicaNativeBusy()&&AlienLifecycleNativeQuiescent()&&AlienPerceptionQuiescent();}
AlienChannelSnapshot AlienChannelRead(){return x.stats;}
bool AlienChannelSourceActionsEnded(){return !x.stats.failed&&SourceActionsEnded()&&x.pairs.empty()&&x.traversals.empty()&&x.relocations.empty();}
bool AlienChannelSourceIdentity(const NpcPositionActor& actor,uint32_t& incarnation){incarnation=0;
    if(!x.stats.prepared||x.stats.failed||x.self!=x.host||!x.stats.present||!x.stats.incarnation||
       actor.body!=x.sourceActor.body||actor.id!=x.sourceActor.id||actor.generation!=x.sourceActor.generation||
       !npc_position_native::SamePath(actor.path,x.sourceActor.path))return false;
    incarnation=x.stats.incarnation;return true;
}
std::string AlienChannelJson(){
    if(!Legacy()&&!local.stats.recording&&!local.stats.prepared&&!local.stats.replaying){std::ostringstream s;
        s<<"{\"legacy\":false,\"prepared\":"<<(x.stats.prepared?"true":"false")<<",\"ready\":"<<(x.stats.ready?"true":"false")
         <<",\"failed\":"<<(x.stats.failed?"true":"false")<<",\"state\":\""<<x.stats.reason<<"\",\"rejected\":"<<x.stats.rejected
         <<",\"perception\":"<<AlienPerceptionJson()<<'}';return s.str();}
    const auto n=AlienLifecycleNativeRead();const auto m=AlienReplicaNativeRead();
    const auto animation=AlienActivityAnimationRead();const auto& r=m.row;std::ostringstream s;s.precision(9);
    s<<"{\"prepared\":"<<(x.stats.prepared?"true":"false")<<",\"ready\":"<<(x.stats.ready?"true":"false")
     <<",\"failed\":"<<(x.stats.failed?"true":"false")<<",\"state\":\""<<x.stats.reason<<"\",\"present\":"<<(x.stats.present?"true":"false")
     <<",\"incarnation\":"<<x.stats.incarnation<<",\"revision\":"<<x.stats.revision<<",\"sent\":"<<x.stats.sent
     <<",\"received\":"<<x.stats.received<<",\"rejected\":"<<x.stats.rejected
     <<",\"motionSubmitted\":"<<x.stats.motionSubmitted<<",\"poseSubmitted\":"<<x.stats.poseSubmitted<<",\"lifecycleState\":\""<<n.reason
     <<"\",\"lifecycleApplied\":"<<n.appliedRevision
     <<",\"lifecycle\":{\"kind\":1,\"path\":[";
    for(unsigned i=0;i<authored_alien::Candidate().path.count;++i){if(i)s<<',';s<<authored_alien::Candidate().path.ids[i];}
    s<<"],\"generation\":"<<n.generation<<",\"body\":"<<n.body<<",\"id\":"<<n.id
     <<",\"registered\":"<<(n.registered?"true":"false")<<",\"present\":"<<(n.present?"true":"false")
     <<",\"pending\":"<<(n.pending?"true":"false")<<",\"incarnation\":"<<n.incarnation<<",\"revision\":\""<<n.revision
     <<"\",\"appliedRevision\":\""<<n.appliedRevision<<"\",\"epoch\":{\"hostNonce\":\""<<n.epoch.hostNonce
     <<"\",\"clientNonce\":\""<<n.epoch.clientNonce<<"\",\"hostGeneration\":"<<n.epoch.hostGeneration
     <<",\"clientGeneration\":"<<n.epoch.clientGeneration<<"}}"
     <<",\"actionCapture\":{\"failed\":"<<(n.actionJournalFailed?"true":"false")<<",\"constructedRevision\":"<<n.actionConstructedRevision
     <<",\"rejected\":"<<n.actionCaptureRejected<<",\"type\":"<<n.actionCaptureType<<",\"reason\":\""<<n.actionCaptureReason<<"\"}"
     <<",\"creation\":{\"returned\":"<<(n.creationReturned?"true":"false")<<",\"body\":"<<n.creationBody
     <<",\"id\":"<<n.creationId<<",\"graph\":"<<n.creationGraph<<",\"physicalReady\":"<<(n.creationPhysicalReady?"true":"false")<<"}"
     <<",\"birth\":{\"queued\":"<<(n.birthQueued?"true":"false")<<",\"claimed\":"<<(n.birthClaimed?"true":"false")
     <<",\"returned\":"<<(n.birthReturned?"true":"false")<<",\"submitted\":"<<(n.birthSubmitted?"true":"false")
     <<",\"failed\":"<<(n.birthFailed?"true":"false")<<",\"sequence\":"<<n.birthSequence<<",\"sourceMs\":"<<n.birthSourceMs
     <<",\"receivedAt\":"<<n.birthReceivedAt<<",\"factoryAt\":"<<n.birthFactoryAt<<",\"body\":"<<n.birthBody<<",\"id\":"<<n.birthId
     <<",\"root\":["<<n.birthRoot[0]<<','<<n.birthRoot[1]<<','<<n.birthRoot[2]<<"],\"physics\":["<<n.birthPhysics[0]<<','<<n.birthPhysics[1]<<','<<n.birthPhysics[2]
     <<"],\"reason\":\""<<n.birthReason<<"\"}"
     <<",\"animationActivity\":{\"available\":"<<(animation.available?"true":"false")<<",\"active\":"<<(animation.active?"true":"false")
     <<",\"retiring\":"<<(animation.retiring?"true":"false")<<",\"failed\":"<<(animation.failed?"true":"false")
     <<",\"generation\":"<<animation.generation<<",\"id\":"<<animation.id<<",\"revision\":"<<animation.revision<<",\"applied\":"<<animation.applied
     <<",\"captures\":"<<animation.captures<<",\"starts\":"<<animation.starts<<",\"releases\":"<<animation.releases<<",\"reason\":\""<<animation.reason<<"\""
     <<",\"sourceObserved\":"<<animation.sourceObserved<<",\"sourceRejected\":"<<animation.sourceRejected
     <<",\"sourceBody\":"<<animation.sourceBody<<",\"sourceAction\":"<<animation.sourceAction<<",\"sourceReference\":"<<animation.sourceReference
     <<",\"sourceLeaf\":"<<animation.sourceLeaf<<",\"sourceParent\":"<<animation.sourceParent<<",\"sourceReason\":\""<<animation.sourceReason<<"\"}"
     <<",\"motionReadback\":{\"id\":"<<r.id<<",\"generation\":"<<r.generation<<",\"incarnation\":"<<r.incarnation
     <<",\"body\":"<<m.binding.actor.body<<",\"sequence\":"<<r.sequence<<",\"appliedSequence\":"<<m.appliedSequence
     <<",\"bound\":"<<(m.bound?"true":"false")<<",\"baseline\":"<<(m.baseline?"true":"false")<<",\"failed\":"<<(m.failed?"true":"false")
     <<",\"traversalOwned\":"<<(m.traversalOwned?"true":"false")<<",\"state\":\""<<m.state<<"\",\"errors\":"<<r.errors
     <<",\"epoch\":{\"hostNonce\":\""<<m.binding.epoch.hostNonce<<"\",\"clientNonce\":\""<<m.binding.epoch.clientNonce
     <<"\",\"hostGeneration\":"<<m.binding.epoch.hostGeneration<<",\"clientGeneration\":"<<m.binding.epoch.clientGeneration<<"}"
     <<",\"presentationTimeMs\":"<<r.presentationTimeMs<<",\"owned\":"<<(r.owned?"true":"false")<<",\"held\":"<<(r.held?"true":"false")
     <<",\"applied\":"<<(r.applied?"true":"false")<<",\"targetYawValid\":"<<(r.targetYawValid?"true":"false")
     <<",\"yawReadbackValid\":"<<(r.yawReadbackValid?"true":"false")<<",\"targetYaw\":"<<r.targetYaw<<",\"bodyYaw\":"<<r.bodyYaw
     <<",\"target\":["<<r.target[0]<<','<<r.target[1]<<','<<r.target[2]<<"],\"root\":["<<r.root[0]<<','<<r.root[1]<<','<<r.root[2]
     <<"],\"physics\":["<<r.physics[0]<<','<<r.physics[1]<<','<<r.physics[2]<<"]}"
     <<",\"perception\":"<<AlienPerceptionJson()
     <<",\"motion\":"<<AlienReplicaNativeJson()
     <<",\"relocation\":{\"queued\":"<<x.relocations.size()<<",\"lastSourceRevision\":\""<<x.lastSourceRelocation.revision
     <<"\",\"lastSourceMs\":"<<x.lastSourceRelocation.sourceMs<<",\"appliedRevision\":\""<<x.appliedRelocation.revision
     <<"\",\"motionDependency\":\""<<x.motionRelocation<<"\",\"driveDependency\":\""<<x.driveRelocation
     <<"\",\"poseDependency\":\""<<x.poseRelocation
     <<"\",\"clockValidated\":"<<(!x.relocations.empty()&&x.relocations.front().clockValidated?"true":"false")
     <<",\"submitted\":"<<(!x.relocations.empty()&&x.relocations.front().submitted?"true":"false")<<'}';
    const auto& e=sourceEvidence;const auto& a=e.source;const auto& o=e.owner;
    s<<",\"sourceAdmission\":{\"seen\":"<<(e.seen?"true":"false")<<",\"active\":"<<(recordAdmission.active?"true":"false")
     <<",\"present\":"<<(e.present?"true":"false")<<",\"ready\":"<<(e.ready?"true":"false")<<",\"cancelled\":"<<(e.cancelled?"true":"false")
     <<",\"requireAbsent\":"<<(e.requireAbsent?"true":"false")<<",\"generation\":"<<e.generation<<",\"body\":"<<e.body<<",\"id\":"<<e.id
     <<",\"startedMs\":"<<e.startedMs<<",\"sampledMs\":"<<e.sampledMs<<",\"result\":\""<<e.result<<"\""
     <<",\"held\":"<<(a.held?"true":"false")<<",\"failed\":"<<(a.failed?"true":"false")<<",\"reason\":\""<<a.reason<<"\""
     <<",\"phaseVisits\":"<<a.phaseVisits<<",\"phaseMs\":"<<a.phaseMs<<",\"phaseIdentity\":"<<(a.phaseIdentity?"true":"false")
     <<",\"phaseReason\":\""<<a.phaseReason<<"\",\"mode\":"<<a.mode<<",\"actionVtableRva\":"<<a.actionVtableRva
     <<",\"requestCount\":["<<a.requestCount[0]<<','<<a.requestCount[1]<<"],\"firstRequestType\":["<<a.firstRequestType[0]<<','<<a.firstRequestType[1]<<']'
     <<",\"ordinary\":"<<(a.ordinary?"true":"false")<<",\"traversalIdle\":"<<(a.traversalIdle?"true":"false")
     <<",\"pairedOwned\":"<<(a.pairedOwned?"true":"false")<<",\"hidingOwned\":"<<(a.hidingOwned?"true":"false")
     <<",\"ownerRegistered\":"<<(o.registered?"true":"false")<<",\"ownerValid\":"<<(o.identityValid?"true":"false")
     <<",\"ownerQuiet\":"<<(o.requestsQuiet?"true":"false")<<",\"ownerFailed\":"<<(o.failed?"true":"false")
     <<",\"ownerId\":"<<o.id<<",\"ownerGeneration\":"<<o.generation<<",\"ownerIdle\":"<<o.idle<<",\"ownerState\":\""<<o.state<<"\"}}";return s.str();
}
namespace {
constexpr uint32_t RecordMagic=0x31524C41,RecordLimit=100000;
std::string RecordPath(){return ModuleDir()+"\\aimp-agent\\alien-recording.bin";}
bool ReadRecording(std::vector<Recorded>& records,uint32_t& source,uint32_t& generation,uint32_t& duration){
    std::ifstream file(RecordPath(),std::ios::binary);
    return alien_recording::Read(file,GetCurrentProcessId(),CharacterSpawnGeneration(),records,source,generation,duration);
}

bool Inject(const Recorded& record){
    aw::Packet packet;if(!aw::Decode(record.bytes.data(),record.bytes.size(),packet))return false;
    packet.epoch=x.epoch;packet.loadSequence=x.loadSequence;
    packet.sourceMs=local.started+uint32_t(packet.sourceMs-local.sourceStart);
    auto deliver=[&](aw::Packet& p){uint8_t encoded[aw::MaxBytes];const auto n=aw::Encode(p,encoded,sizeof(encoded));
        if(!n)return false;local.injecting=true;const auto accepted=AlienChannelReceive(ReplayHost,encoded,unsigned(n));local.injecting=false;
        return accepted&&!x.stats.failed;};
    if(record.pose){
        auto frame=std::make_unique<npc_snapshot::Frame>(*record.pose);frame->binding.session=x.epoch.hostNonce;frame->binding.load=x.epoch.hostGeneration;
        frame->hostTick=local.started+uint32_t(uint32_t(frame->hostTick)-local.sourceStart);
        std::vector<uint8_t> bytes(npc_snapshot::MaxBytes);const auto total=npc_snapshot::Encode(*frame,bytes.data(),bytes.size());if(!total)return false;
        uint8_t chunk[npc_snapshot::MaxPacket];
        for(unsigned i=0;i<(total+npc_snapshot::ChunkBytes-1)/npc_snapshot::ChunkBytes;++i){
            packet.payload=chunk;packet.size=npc_snapshot::Chunk(*frame,bytes.data(),total,i,chunk);if(!deliver(packet))return false;
        }return true;
    }
    uint8_t payload[aw::MaxBytes];
    if(packet.kind==aw::Kind::Motion||packet.kind==aw::Kind::Health){
        np::State state;if(!np::Decode(false,packet.payload,packet.size,state))return false;
        state.epoch=x.epoch;state.sampleTimeMs=local.started+uint32_t(state.sampleTimeMs-local.sourceStart);
        if(packet.kind==aw::Kind::Motion)alien_activity::Rebase(packet.activity,local.sourceStart,local.started);
        packet.size=np::Encode(false,state,payload,sizeof(payload));packet.payload=payload;
    }else if(packet.kind==aw::Kind::Drive){
        alien_drive::Sample sample;if(!alien_drive::Decode(packet.payload,packet.size,sample))return false;
        sample.sourceMs=local.started+uint32_t(sample.sourceMs-local.sourceStart);
        packet.size=alien_drive::Encode(sample,payload,sizeof(payload));packet.payload=payload;
    }else if(packet.kind==aw::Kind::Relocation){
        alien_relocation::Event event;if(!alien_relocation::Decode(packet.payload,packet.size,event))return false;
        event.sourceMs=local.started+uint32_t(event.sourceMs-local.sourceStart);event.beganMs=local.started+uint32_t(event.beganMs-local.sourceStart);
        packet.size=alien_relocation::Encode(event,payload,sizeof(payload));packet.payload=payload;
    }else if(packet.kind==aw::Kind::Pair){
        npc_paired::Packet pair;if(!npc_paired::Decode(packet.payload,packet.size,pair))return false;
        pair.epoch=x.epoch;pair.event.sampleTimeMs=local.started+uint32_t(pair.event.sampleTimeMs-local.sourceStart);
        packet.size=npc_paired::Encode(pair,payload,sizeof(payload));packet.payload=payload;
    }else if(packet.kind==aw::Kind::Traversal||packet.kind==aw::Kind::TraversalHeartbeat){
        alien_traversal::Event event;if(!alien_traversal::Decode(packet.payload,packet.size,event))return false;
        event.sourceMs=local.started+uint32_t(event.sourceMs-local.sourceStart);event.beganMs=local.started+uint32_t(event.beganMs-local.sourceStart);
        packet.size=alien_traversal::Encode(event,payload,sizeof(payload));packet.payload=payload;
    }
    return deliver(packet);
}
}
const char* AlienChannelRecordPrepare(bool requireAbsent){
    if(!recordAdmission.active&&!local.stats.recording&&!x.stats.prepared){sourceEvidence={};sourceEvidence.seen=true;sourceEvidence.startedMs=Now();}
    sourceEvidence.requireAbsent=sourceEvidence.requireAbsent||requireAbsent;sourceEvidence.sampledMs=Now();
    const auto result=[](const char* value){sourceEvidence.result=value;return value;};
    if(local.stats.recording||local.stats.prepared||local.stats.replaying||x.stats.prepared)return result("alien_channel_busy");
    if(!Offline())return result("alien_record_requires_offline_source_clock");
    if(!recordAdmission.active&&!AlienChannelRetireReady())return result("alien_channel_busy");
    AlienLifecycleNativeInstall();AlienReplicaNativeInstall();AlienPerceptionInstall();
    HookActivationFlush();  // capture/prime/inject below run through these hooks in this tick (core/hooks.h)
    const auto generation=CharacterSpawnGeneration();AlienLifecycleCapture captured;
    if(!AlienLifecycleNativeCapture(captured)||!captured.logical||captured.pending)return result("alien_native_source_unavailable");
    sourceEvidence.present=captured.present;sourceEvidence.generation=captured.generation;
    sourceEvidence.body=uint32_t(captured.actor.body);sourceEvidence.id=captured.actor.id;
    if(requireAbsent&&captured.present)return result("alien_record_spawn_requires_absent_source");
    if(!recordAdmission.active){
        if(captured.present&&!AlienReplicaOwnerSourceBegin(ReplayHost,captured.actor))return result("alien_source_reservation_refused");
        recordAdmission.active=true;recordAdmission.capture=captured;recordAdmission.started=Now();
        if(!AlienLifecycleNativePrime(ReplayHost,ReplayHost,generation)){AlienChannelRecordCancel();return result("alien_source_bootstrap_prime_refused");}
        recordAdmission.primed=true;
    }
    const auto& pin=recordAdmission.capture;
    const bool same=pin.generation==generation&&pin.generation==captured.generation&&pin.entity==captured.entity&&
        pin.allocation==captured.allocation&&pin.present==captured.present&&
        (!pin.present||(pin.actor.body==captured.actor.body&&pin.actor.id==captured.actor.id&&pin.actor.entry==captured.actor.entry&&
                       pin.actor.physical==captured.actor.physical&&np::SamePath(pin.actor.path,captured.actor.path)));
    if(!same)return result("alien_source_lifetime_changed");
    sourceEvidence.owner=AlienReplicaOwnerRead();
    if(captured.present)sourceEvidence.source=AlienReplicaOwnerSourceRead(ReplayHost,pin.actor);
    if(Now()-recordAdmission.started>=15000)return result("alien_source_admission_timeout");
    const auto lifecycle=AlienLifecycleNativeRead();
    if(lifecycle.failed||!lifecycle.primed||lifecycle.authority!=ReplayHost||lifecycle.self!=ReplayHost||lifecycle.generation!=generation)
        return result("alien_source_bootstrap_lifetime_changed");
    if(captured.present){
        const auto& admission=sourceEvidence.source;
        if(admission.failed)return result(admission.reason);
        if(!admission.ready)return result("pending");
        if(!recordAdmission.ready&&!AlienReplicaOwnerSourceEnroll(ReplayHost,pin.actor))return result("alien_source_history_enrollment_refused");
    }else{
        const auto& owner=sourceEvidence.owner;
        if(owner.registered||owner.failed||!owner.bootstrap)return result("alien_source_absence_changed");
    }
    recordAdmission.ready=sourceEvidence.ready=true;return result("ready");
}
bool AlienChannelRecordAdmissionActive(){return recordAdmission.active;}
bool AlienChannelRecordAdmissionIdle(){
    if(!recordAdmission.active||local.stats.recording||local.stats.prepared||local.stats.replaying||x.stats.prepared||
       abortDelivery.peer||!Offline()||AlienReplicaNativeBusy()||!AlienPerceptionQuiescent())return false;
    const auto native=AlienLifecycleNativeRead();const auto& c=recordAdmission.capture;
    return recordAdmission.primed&&native.primed&&!native.admitted&&!native.pending&&!native.registered&&!native.cleaning&&
        native.authority==ReplayHost&&native.self==ReplayHost&&native.generation==c.generation&&
        CharacterSpawnGeneration()==c.generation;
}
void AlienChannelRecordCancel(){
    if(!recordAdmission.active)return;
    sourceEvidence.cancelled=true;
    if(local.stats.recording){local.stats.failed=true;AlienChannelRecordStop();return;}
    const auto n=AlienLifecycleNativeRead();
    // A pending wait may still observe a real native action. Do not run Revoke
    // here: it clears journals and asks pair owners to cancel. Only release our
    // provisional decision reservation and its matching lifecycle bookkeeping.
    if(recordAdmission.primed&&(!n.primed||n.authority!=ReplayHost||n.self!=ReplayHost||
       n.generation!=recordAdmission.capture.generation||!AlienLifecycleNativeCancelBootstrap(ReplayHost,recordAdmission.capture.generation))){
        x.stats.failed=true;x.stats.reason="alien_source_cancel_identity_changed";return;
    }
    AlienReplicaOwnerSourceAbort(ReplayHost);recordAdmission={};
}
const char* AlienChannelRecordStartAt(uint32_t sourceStartMs){
    if(!recordAdmission.active||!recordAdmission.ready)return "alien_record_source_not_prepared";
    if(!Offline()||Now()-sourceStartMs>250)return "alien_record_requires_offline_source_clock";
    const auto prepared=AlienChannelRecordPrepare();if(std::strcmp(prepared,"ready"))return prepared;
    const auto generation=recordAdmission.capture.generation;
    local=Local{};x=Context{};local.sourceStart=sourceStartMs;local.sourceGeneration=local.generation=generation;
    x.host=x.self=ReplayHost;x.peer=ReplayClient;x.generation=generation;x.loadSequence=1;
    x.epoch={uint64_t(GetTickCount64())|1,(uint64_t(GetCurrentProcessId())<<32)|sourceStartMs,generation,generation};
    if(!AlienLifecycleNativeBegin(x.host,x.self,x.epoch,generation))return "alien_lifecycle_source_admission_refused";
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);
    local.file.open(RecordPath()+".tmp",std::ios::binary|std::ios::trunc);uint8_t header[32]{};
    local.file.write(reinterpret_cast<char*>(header),sizeof(header));
    if(!local.file){AlienChannelRecordCancel();x=Context{};return "alien_record_open_failed";}
    local.stats.recording=true;x.stats.prepared=true;x.started=Now();HostTick();
    if(x.stats.failed){local.stats.failed=true;AlienChannelRecordStop();return "alien_record_native_source_capture_refused";}
    return "recording";
}
bool AlienChannelRecordCommit(){
    if(!recordAdmission.active||!recordAdmission.ready||!local.stats.recording||local.stats.failed||x.stats.failed||
       !Current()||Now()-local.sourceStart>250)return false;
    AlienLifecycleCapture c;const auto& pin=recordAdmission.capture;
    if(!AlienLifecycleNativeCapture(c)||c.pending||c.entity!=pin.entity||c.allocation!=pin.allocation||c.generation!=pin.generation||
       c.present!=pin.present||(c.present&&(c.actor.body!=pin.actor.body||c.actor.id!=pin.actor.id||c.actor.entry!=pin.actor.entry||
       c.actor.physical!=pin.actor.physical||!np::SamePath(c.actor.path,pin.actor.path))))return false;
    if(c.present&&!AlienReplicaOwnerSourceRead(ReplayHost,pin.actor).ready)return false;
    if(!AlienLifecycleNativeCommitBootstrap(x.host,x.epoch,x.generation))return false;
    recordAdmission={};return true;
}
bool AlienChannelRecordingSpawnReady(uint32_t process,uint32_t generation,uint32_t sourceStartMs){
    return process==GetCurrentProcessId()&&generation==CharacterSpawnGeneration()&&generation==local.generation&&
        sourceStartMs==local.sourceStart&&Now()-sourceStartMs<=250&&Current()&&
        !recordAdmission.active&&local.stats.recording&&!local.stats.failed&&!x.stats.failed&&
        local.initialAbsenceWritten&&local.records&&x.haveLife&&!x.stats.present&&x.stats.revision==1&&
        x.self==ReplayHost&&x.host==ReplayHost&&!x.stats.incarnation&&!x.sourceBody&&!x.sourceId;
}
const char* AlienChannelRecordStop(){
    if(!local.stats.recording)return "not_recording";
    // Seal only after the final native phase receipts have entered this file.
    // Stopping in the middle of an action produces an explicit failed fixture,
    // never a synthetic End or a supposedly replayable partial encounter.
    if(!Current())local.stats.failed=true;
    else if(!x.stats.failed)HostTick();
    if(!x.stats.failed&&x.haveLife&&x.stats.present){
        CollectHostActions(x.sourceActor,Now());
        if(!x.stats.failed)SendHostActions(Now());
    }
    if(x.stats.failed||HidingKillChannelRead().failed||!SourceActionsEnded()||!x.pairs.empty()||!x.traversals.empty()||!x.relocations.empty()||!HidingKillChannelSourceRetired())local.stats.failed=true;
    local.duration=Now()-local.sourceStart;
    if(!local.records||local.duration>120000||!x.haveLife)local.stats.failed=true;
    uint8_t header[32]{};np::Put(header,RecordMagic,4);header[4]=1;
    np::Put(header+8,GetCurrentProcessId(),4);np::Put(header+12,local.sourceGeneration,4);np::Put(header+16,local.sourceStart,4);
    np::Put(header+20,local.duration,4);np::Put(header+24,local.records,4);np::Put(header+28,npc_snapshot::Checksum(header,28),4);
    local.file.seekp(0);local.file.write(reinterpret_cast<char*>(header),sizeof(header));local.file.flush();
    if(!local.file)local.stats.failed=true;local.file.close();local.stats.recording=false;
    Revoke();recordAdmission={};x=Context{};
    if(!local.stats.failed&&!MoveFileExA((RecordPath()+".tmp").c_str(),RecordPath().c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))local.stats.failed=true;
    return local.stats.failed?"alien_recording_failed":"recorded";
}
bool AlienChannelRecordingSource(uint32_t& sourceStartMs){
    std::vector<Recorded> records;uint32_t generation=0,duration=0;
    return ReadRecording(records,sourceStartMs,generation,duration);
}
const char* AlienChannelReplayPrepare(bool faults){
    if(!Offline()||local.stats.recording||local.stats.prepared||local.stats.replaying||x.stats.prepared||!AlienChannelRetireReady())return "alien_replay_requires_idle_offline_native_owner";
    std::vector<Recorded> records;uint32_t source=0,generation=0,duration=0;
    if(!ReadRecording(records,source,generation,duration))return "alien_recording_invalid_or_missing_native_pose_coverage";
    AlienLifecycleNativeInstall();AlienReplicaNativeInstall();AlienPerceptionInstall();
    HookActivationFlush();  // the first lifecycle is injected below, in this tick (core/hooks.h)
    local=Local{};x=Context{};local.packets=std::move(records);local.sourceStart=source;local.sourceGeneration=generation;
    local.generation=CharacterSpawnGeneration();local.duration=duration;local.faults=faults;local.started=Now();
    x.host=x.peer=ReplayHost;x.self=ReplayClient;x.generation=local.generation;x.loadSequence=1;
    x.epoch={uint64_t(GetTickCount64())|1,(uint64_t(GetCurrentProcessId())<<32)|Now(),generation,local.generation};
    if(!AlienLifecycleNativeBegin(x.host,x.self,x.epoch,x.generation)||!AlienPerceptionBegin(x.host,x.self,x.epoch,x.generation)){
        Revoke();x=Context{};return "alien_native_replay_admission_refused";
    }
    x.stats.prepared=true;x.started=Now();local.stats.prepared=true;
    // Prepare the exact first authored lifetime while the native player builds.
    // Movement and attacks enter only when all timelines share their start.
    if(local.packets.empty()||!Inject(local.packets.front())){Fail("alien_replay_first_lifecycle_refused");return "alien_replay_prepare_failed";}
    return "prepared";
}
const char* AlienChannelReplayRunAt(uint32_t startedMs){
    if(!local.stats.prepared||local.stats.failed||Now()-startedMs>250)return "alien_replay_not_prepared";
    local.started=startedMs;local.cursor=0;local.stats.prepared=false;local.stats.replaying=true;return "replaying";
}
void AlienChannelReplayStop(){
    if(recordAdmission.active&&!local.stats.recording){AlienChannelRecordCancel();return;}
    if(local.stats.recording){AlienChannelRecordStop();return;}
    local.stats.prepared=local.stats.replaying=false;Revoke();x.stats.prepared=x.stats.ready=false;
}
void AlienChannelLocalTick(){
    RetryAbort();
    if(!local.stats.recording&&!local.stats.prepared&&!local.stats.replaying)return;
    if(!Current()){Fail("alien_local_ingress_identity_changed");return;}
    if(local.stats.failed||x.stats.failed)return;
    npc_paired::Event fault;if(NpcPairedNativeTakeFaultAlien(fault)){Fail("alien_replay_native_pair_failure");return;}
    if(local.stats.recording){HostTick();return;}
    ClientTick();if(local.stats.prepared||x.stats.failed)return;
    const auto elapsed=Now()-local.started,delay=local.faults?100u:0u;
    while(local.cursor<local.packets.size()&&elapsed>=local.packets[local.cursor].at+delay){
        const auto& record=local.packets[local.cursor];aw::Packet packet;
        if(!aw::Decode(record.bytes.data(),record.bytes.size(),packet)){Fail("alien_replay_packet_invalid");return;}
        // Recorded native lifetimes can end in the same source publication as
        // a completed relocation. Give its real receiver phase time to produce
        // the receipt before replaying the next lifetime; do not rebase clocks
        // or drop the pending event to catch the file cursor up.
        if(packet.kind==aw::Kind::Lifecycle&&x.LifecycleBlocked(x.stats.revision,packet.revision))break;
        const bool unreliable=packet.kind==aw::Kind::Motion||packet.kind==aw::Kind::Pose||packet.kind==aw::Kind::TraversalHeartbeat||packet.kind==aw::Kind::Drive;
        if(local.faults&&elapsed>=20000&&elapsed<22000){
            if(!unreliable)break;++local.cursor;continue;
        }
        if(unreliable&&((elapsed-record.at)>250||(local.faults&&(record.at/50)%7==0))){++local.cursor;continue;}
        if(!Inject(record)){Fail("alien_replay_native_ingress_failed");return;}
        ++local.cursor;
    }
    ClientTick();
    if(local.cursor==local.packets.size()&&elapsed>=local.duration){
        if(!x.pairs.empty()||!x.traversals.empty()||!x.relocations.empty()||!x.stats.peerApplied||(x.stats.present&&(!x.healthAcknowledged||!x.motionAcknowledged||!x.poseSubmitted))){
            if(elapsed>local.duration+5000)Fail("alien_replay_final_native_receipt_timeout");return;
        }
        local.stats.finished=true;local.stats.replaying=false;
        // Keep exact native owners until the combined player/Android timeline
        // also finishes, then retire Alien before the shared player participant.
    }
}
AlienChannelReplaySnapshot AlienChannelReplayRead(){auto out=local.stats;const auto n=AlienLifecycleNativeRead();
    out.reason=x.stats.reason;
    out.lifecycleReady=x.haveLife&&!x.stats.failed&&!n.failed&&!n.pending&&n.appliedRevision==x.stats.revision&&
        n.incarnation==x.stats.incarnation&&n.present==x.stats.present;return out;}
}
