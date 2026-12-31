#include "net/npc_position_channel.h"
#include "net/npc_position_wire.h"
#include "net/npc_pose_wire.h"
#include "net/npc_pose_rate.h"
#include "net/frame_window.h"
#include "net/npc_paired_wire.h"
#include "net/npc_paired_journal.h"
#include "net/npc_lifecycle_wire.h"
#include "net/npc_kill_picture.h"
#include "net/npc_motion_log.h"
#include "net/npc_takeover.h"
#include "net/transport.h"
#include "game/npc_cutscene_actor.h"
#include "game/second_alien.h"
#include "game/npc_position_native.h"
#include "game/npc_replica_native.h"
#include "game/npc_walk_ahead.h"
#include "game/npc_replica_ai.h"
#include "game/npc_pose_native.h"
#include "game/native_health_sync.h"
#include "game/npc_paired_native.h"
#include "game/npc_death_fall.h"
#include "game/npc_eyes.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_ownership.h"
#include "game/npc_unseen_gate.h"
#include "game/player_hiding_kill_native.h"
#include "net/npc_position_replay.h"
#include "net/session_timeouts.h"
#include "game/character_spawn.h"
#include "game/authored_alien_policy.h"
#include "game/full_player_copy.h"
#include "core/config.h"
#include "core/log.h"
#include "core/version.h"
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <memory>
#include <cstdlib>
#include <deque>

namespace aimp {namespace {
namespace np=npc_position;
constexpr unsigned PositionPeers=4,PositionActors=18;
struct PositionPeer {
    uint64_t id=0;np::Epoch epoch;np::Receiver receiver;
    npc_lifecycle::Receiver lifecycle;
    npc_lifecycle::Event lifecycleSent[PositionActors]{};
    uint64_t lifecycleAcknowledged[PositionActors]{};
    uint32_t lifecycleNextSend[PositionActors]{},lifecycleSince[PositionActors]{};   // since: the first try to send this end of a life
    np::Epoch retired[64];unsigned retiredCount=0;
    uint32_t handshakeAt=0;bool bound=false;
    // Client: the authority's latest NPC roster for this epoch (by script pair).
    np::Roster hostRoster;bool haveRoster=false;
    struct PoseReceiver {
        std::unique_ptr<npc_pose_wire::Receiver> receiver;npc_snapshot::Binding binding;
        PoseReceiver()=default;PoseReceiver(PoseReceiver&&)=default;PoseReceiver& operator=(PoseReceiver&&)=default;
        PoseReceiver(const PoseReceiver& other):binding(other.binding){if(other.receiver)receiver=std::make_unique<npc_pose_wire::Receiver>(*other.receiver);}
        PoseReceiver& operator=(const PoseReceiver& other){if(this!=&other){binding=other.binding;receiver=other.receiver?std::make_unique<npc_pose_wire::Receiver>(*other.receiver):nullptr;}return *this;}
    };
    PoseReceiver poses[PositionActors];
    uint32_t lastHealth[PositionActors]{};bool healthSent[PositionActors]{};
    struct PairProgress {
        npc_paired::Event sent;uint32_t acknowledged=0,nextSend=0,appliedAck=0,nextMashSend=0;
        uint64_t appliedAction=0;
        npc_paired::Packet pendingMash;bool mashPending=false;
        npc_paired_journal::Delivery journal; // this action's open state sent / End-only sent (reset with it)
    } pairs[PositionActors];
};
struct PositionPose {avatar::Frame frame;uint64_t rig=0;uint32_t sampledMs=0,lastMotionMs=0,lastPoseMs=0;float physics[3]{};bool valid=false,motionFromPose=false;
    // Host cadence (net/npc_pose_rate.h): send is this poll's decision for a
    // valid capture; sent* describe the last pose any peer accepted, which is
    // the reference for idle detection and the promise for the next one.
    bool send=false,sentNow=false,sentOnce=false;uint32_t periodMs=0,sentAt=0,promisedMs=0;unsigned sentCount=0;
    bones::Trs sent[bones::MaxBones];};
struct PositionStorage {
    NpcPositionChannelSnapshot stats;
    PositionPeer peers[PositionPeers];NpcPositionActor actors[PositionActors];unsigned count=0;
    bool absent[PositionActors]{},unavailable[PositionActors]{};
    // Client: the slot's actor was enrolled as a replica of the host's stream.
    // A slot that never was is native-local and may come and go freely.
    bool remote[PositionActors]{};
    // Host: the roster it announces (present slots), revision bumps on change.
    np::Roster roster;uint32_t nextRoster=0;
    // Client: since when each host roster pair has had no local actor. After a
    // grace (the local mission script may spawn it itself: dedupe by pair) the
    // client asks its own authored entity of that pair to spawn.
    struct Awaiting {uint32_t leaf=0,parent=0,since=0,asked=0;} awaiting[np::RosterMaxEntries];
    // Client: the host's actor (its incarnation) this slot's body was last bound to, and why it is not any more.
    uint32_t bodyLife[PositionActors]{};const char* givenUp[PositionActors]{};
    // Client: every NPC the host names, bound here or not, for the log (PositionWatch).
    struct Watch {
        np::RosterEntry actor;uint32_t health=0,heardAt=0,apartSince=0;float root[3]{};
        bool told=false,near_=false,bound=false,offTold=false;unsigned samples=0;uint16_t cm[120]{};uint32_t offSince=0;
        npc_takeover::Ladder take;
    };
    std::vector<Watch> watch=std::vector<Watch>(np::RosterMaxEntries);uint32_t nextWatch=0,nextWatchLine=0;
    npc_kill_picture::Prey prey[PositionActors];      // host
    // Either machine: how fast each NPC of the host moves, and how well this machine's follows (npc_motion_log.h).
    npc_motion::Speed speed[PositionActors];uint32_t speedId[PositionActors]{};npc_motion::Follow follow[PositionActors];unsigned jumpsTold=0;
    // Client: why a slot's body was not taken over last, and what the takeover ladder has done (npc_takeover.h).
    const char* refusal[PositionActors]{};uint32_t nextTakeover=0,takeoverPhases=0,takeoverForces=0,takeoverRebuilds=0,takeoverBound=0;
    // Host: whether the friend's game shows this slot's actor (npc_unseen_gate.h).
    npc_unseen_gate::Sight sight[PositionActors];uint32_t sightSince[PositionActors]{},nextSight=0;bool sightTold[PositionActors]{};
    np::State retiredMotion[PositionActors]{};
    NpcLifecycleSourceReceipt lifecycleSource[PositionActors];
    NpcLifecycleNativeSnapshot lifecycleNative[PositionActors];
    uint64_t nonce=0,challenge=0;
    uint32_t sequence=0,nextCapture=0,nextHello=0,nextReport=0;
    uint32_t seen[PositionActors]{},capturedAt=0;   // host: health and grab of each actor at the last capture (PositionNews)
    bool scopeChecked=false,scopeVerified=false;
    // Large pose frames live on the heap, not on the game's small worker stack
    // during channel reset or endpoint snapshot/move operations.
    std::vector<PositionPose> poses=std::vector<PositionPose>(PositionActors);
    // Authored rigs by key (both ends: the pose codec's encoder and decoder
    // input). A key fully names its content, so entries never go stale.
    std::vector<pose_codec::Rig> poseRigs;std::vector<uint32_t> poseRigUse;uint32_t poseRigClock=0;
    npc_paired::Event pairs[PositionActors];bool havePair[PositionActors]{};
    // Host: the journaled open state of pairs[i]'s action when pairs[i] is its End (npc_paired_journal.h).
    npc_paired::Event pairOpen[PositionActors];
    struct AbortDelivery {uint64_t peer=0;npc_paired::Packet packet;uint32_t expires=0,nextSend=0;};
    // Encounters fail independently (one grab, not the channel), so several
    // terminal Aborts can wait for reliable transport at once.
    AbortDelivery aborts[PositionPeers*4];
};
PositionStorage positionStorage;
constexpr uint64_t ReplayHost=0xffffffffffffffffULL;
struct LocalReplay {
    bool recording=false,prepared=false,replaying=false,faults=false;
    uint32_t faultDropped=0,faultDuplicates=0,faultOldPackets=0,outageFrames=0;
    np::State previous[PositionActors]{};bool havePrevious[PositionActors]{};
    uint32_t started=0,generation=0,sourceStartMs=0,framesCaptured=0,framesDecoded=0,framesAccepted=0,durationMs=0;
    uint32_t framesCoalesced=0,framesRetired=0,framesExpired=0,framesRefused=0,lifecycleFrames=0;
    uint64_t authorityNonce=0;
    size_t cursor=0;
    struct PairDelivery {npc_paired::Packet packet;uint32_t at=0,nextSend=0,acceptedAt=0;bool submitted=false;};
    std::deque<PairDelivery> pairQueue;
    npc_paired::Event lastPair[PositionActors]{};bool haveLastPair[PositionActors]{},pairStarted[PositionActors]{};
    uint32_t pairQueued=0,pairApplied=0,pairFaultDelays=0;
    struct LifecycleDelivery {npc_lifecycle::Packet packet;uint32_t at=0,acceptedAt=0;bool submitted=false,applied=false;};
    LifecycleDelivery lifecycle[PositionActors]{};
    uint32_t lifecycleQueued=0,lifecycleApplied=0;
    std::ofstream file;
    std::vector<npc_replay::Record> records;
    std::string error;
    struct BindingFailure {
        bool retained=false,observed=false;
        uint32_t atMs=0;unsigned previousCount=0,currentCount=0,index=0;
        NpcPositionActor expected,actual;
        NpcLifecycleSourceReceipt source;
        NpcLifecycleNativeSnapshot receiver;
        const char* kind="none";
    } bindingFailure;
} localReplay;
struct LocalReplayBootstrap {
    NpcReplicaBootstrapKey key;
    uint32_t process=0,sourceStartMs=0;
    bool active=false,committed=false;
} replayBootstrap;
uint32_t PositionNow(){return GetTickCount();}
uint64_t PositionNonce(){LARGE_INTEGER n;QueryPerformanceCounter(&n);static uint64_t serial=0;return (uint64_t(n.QuadPart)^(uint64_t(GetCurrentProcessId())<<32)^(++serial<<16))|1;}
bool PositionContains(const uint64_t* ids,unsigned n,uint64_t id){if(!ids)return false;for(unsigned i=0;i<n;++i)if(ids[i]==id)return true;return false;}
int PositionFind(const entity_path::Path& path){for(unsigned i=0;i<positionStorage.count;++i)if(np::SamePath(path,positionStorage.actors[i].path))return int(i);return -1;}
bool PositionSameBinding(const NpcPositionActor& a,const NpcPositionActor& b){
    return np::SamePath(a.path,b.path)&&a.body==b.body&&a.id==b.id&&a.generation==b.generation&&a.entry==b.entry&&a.physical==b.physical;
}
np::State PositionCapturedState(unsigned,const np::Epoch&);
PositionPeer* PositionFindPeer(uint64_t);
bool PositionLifecycleApplied(const NpcLifecycleNativeSnapshot&,uint64_t,const npc_lifecycle::Packet&);
// Every per-slot record in storage and in each peer, for a slot that starts a
// new native lifetime (a new script pair, or the same pair respawned after its
// terminal tombstone). Never touches native memory.
void PositionResetSlot(unsigned i){
    auto& x=positionStorage;const auto now=PositionNow();
    x.absent[i]=x.unavailable[i]=x.remote[i]=false;x.retiredMotion[i]={};x.lifecycleSource[i]={};x.lifecycleNative[i]={};
    x.poses[i]={};x.pairs[i]={};x.havePair[i]=false;x.bodyLife[i]=0;x.givenUp[i]=nullptr;x.refusal[i]=nullptr;x.sight[i]={};x.sightSince[i]=0;x.sightTold[i]=false;x.follow[i]={};x.speed[i]={};x.speedId[i]=0;
    for(auto& p:x.peers){p.poses[i]={};p.lastHealth[i]=0;p.healthSent[i]=false;p.pairs[i]={};
        p.lifecycleSent[i]={};p.lifecycleAcknowledged[i]=0;p.lifecycleNextSend[i]=now;p.lifecycleSince[i]=now;}
}
// A friend that never confirms the end of one life must not keep the script pair's next one from it: the news went out on the reliable
// lane, before anything of the new life. (the client could not remove two dead Joes and said nothing; the host never
// streamed the two that took their place, and one of them strangled the friend unseen.)
constexpr uint32_t kDespawnAckMs=3000;
// A tombstone may be reused once its terminal outcome is settled everywhere:
// a client tombstone at once (local-only, or after its native absence receipt);
// a host tombstone once every bound peer acknowledged the despawn or has had it for kDespawnAckMs.
bool PositionSlotRecyclable(unsigned i,bool source){
    auto& x=positionStorage;if(!x.absent[i]||x.unavailable[i])return false;
    if(!source)return true;
    const auto now=PositionNow();
    for(const auto& p:x.peers)if(p.id&&p.bound&&p.lifecycleSent[i].revision&&p.lifecycleAcknowledged[i]!=p.lifecycleSent[i].revision&&
        uint32_t(now-p.lifecycleSince[i])<kDespawnAckMs)return false;
    return true;
}
// strict: a recording or an offline replay is evidence; there any unproven lifetime refuses the whole roster (false).
bool PositionReconcileRoster(const NpcPositionActor* captured,unsigned count,bool source,unsigned* untracked=nullptr,bool strict=true){
    auto& x=positionStorage;if(untracked)*untracked=0;
    // Keep transport and native ownership slots keyed to their original full
    // path. A compact capture array may lose one authored actor without moving
    // every following actor into another actor's protocol/progress slot. New
    // script pairs (mission spawns, any species) take a new slot; there is no
    // fixed roster. An actor whose lifetime changed in a way nobody recorded is
    // that actor's affair alone: the host declares it gone (its slot becomes a
    // tombstone the peers hear about), a client gives its replica up.
    int found[PositionActors];std::fill(std::begin(found),std::end(found),-1);
    bool rebind[PositionActors]{};unsigned extra[PositionActors];unsigned extraCount=0;
    for(unsigned j=0;j<count;++j){const auto index=PositionFind(captured[j].path);
        if(index<0){if(extraCount<PositionActors)extra[extraCount++]=j;else if(untracked)++*untracked;continue;}
        if(found[index]>=0){if(strict)return false;if(untracked)++*untracked;continue;}
        if(x.absent[index]){
            // The same pair has a new native lifetime after its tombstone.
            // Not before every peer has heard of the end of the old one.
            if(!PositionSlotRecyclable(unsigned(index),source)){if(strict)return false;if(untracked)++*untracked;continue;}
            rebind[index]=true;found[index]=int(j);continue;
        }
        if(!PositionSameBinding(x.actors[index],captured[j])){
            if(strict&&(source||x.remote[index]||x.unavailable[index]))return false;
            if(source){NpcLifecycleNativeSettleSource(x.actors[index]);if(untracked)++*untracked;continue;}   // next capture: after its tombstone
            if((x.remote[index]||x.unavailable[index])&&!NpcLifecycleNativeForgetReplica(x.actors[index].path)){if(untracked)++*untracked;continue;}
            rebind[index]=true;found[index]=int(j);continue;
        }
        found[index]=int(j);
    }
    NpcLifecycleSourceReceipt sources[PositionActors];NpcLifecycleNativeSnapshot receivers[PositionActors];
    bool disappeared[PositionActors]{},pending[PositionActors]{},back[PositionActors]{};
    for(unsigned i=0;i<x.count;++i){
        if((found[i]>=0&&!x.unavailable[i])||x.absent[i])continue;
        if(!source&&!x.remote[i]){disappeared[i]=true;continue;} // native-local: no replicated lifetime
        if(source){auto& receipt=sources[i];
            const auto known=[&]{return NpcLifecycleNativeSourceRead(x.actors[i],receipt)&&PositionSameBinding(x.actors[i],receipt.actor)&&
                receipt.observed&&!receipt.failed&&receipt.revision;};
            if(strict&&(!known()||!receipt.despawnReturned))return false;
            if(!known()||(!receipt.pending&&!receipt.completed)){
                if(strict)return false;
                if(found[i]>=0){back[i]=true;continue;}                     // captured again: nothing was being removed
                // Alive in the registry yet not captured this time: kept out of the stream until it is, or is gone.
                if(!NpcLifecycleNativeSettleSource(x.actors[i])||!known()){pending[i]=true;continue;}
            }
            // Same bound as the native despawn itself (kNativeApplicationMs);
            // the previous 5 s shadowed it during a stall or grab cleanup.
            if(receipt.pending&&!receipt.completed&&uint32_t(PositionNow()-receipt.beganMs)<=session_timeouts::kNativeApplicationMs){pending[i]=true;continue;}
            if(receipt.pending||!receipt.completed||!receipt.releaseReturned||!receipt.bodyReturned){
                if(strict)return false;
                if(!NpcLifecycleNativeSettleSource(x.actors[i])||!known()){pending[i]=true;continue;}}
        }else{
            NpcLifecycleNativeSnapshot native;auto* peer=PositionFindPeer(x.stats.host);
            npc_lifecycle::Event event;
            const auto giveUp=[&]{if(NpcLifecycleNativeForgetReplica(x.actors[i].path))disappeared[i]=true;else pending[i]=true;};
            if(!peer||!peer->bound||!NpcLifecycleNativeRead(x.actors[i].path,native)||
               !PositionSameBinding(x.actors[i],native.actor)||
               !peer->lifecycle.Read({x.actors[i].path,native.incarnation},event)){
                if(strict)return false;
                if(found[i]>=0)back[i]=true;else giveUp();continue;}
            npc_lifecycle::Packet packet;packet.epoch=peer->epoch;packet.event=event;
            if(!PositionLifecycleApplied(native,peer->id,packet)){
                // An admitted native removal can leave capture before all
                // destructor/registry receipts finish. Retain its exact slot
                // and original deadline without generating Applied or motion.
                if(!native.enrolled||native.failed||!native.pending||native.absent||!native.nativeQueued||native.queueCalls!=1||
                   !native.despawnReturned||native.authority!=peer->id||native.self!=x.stats.self||native.epoch!=peer->epoch||
                   native.incarnation!=event.incarnation||native.requestedRevision!=event.revision||native.sourceMs!=event.sourceMs||
                   uint32_t(PositionNow()-native.startedAt)>session_timeouts::kNativeApplicationMs){
                    if(strict)return false;
                    giveUp();continue;}
                pending[i]=true;
            }
            receivers[i]=native;
        }
        disappeared[i]=!pending[i];
    }
    for(unsigned i=0;i<x.count;++i){
        if(rebind[i]){PositionResetSlot(i);x.actors[i]=captured[found[i]];continue;}
        if(back[i]){x.unavailable[i]=false;x.actors[i]=captured[found[i]];continue;}
        if(pending[i]){
            if(!x.unavailable[i])x.retiredMotion[i]=PositionCapturedState(i,np::Epoch{1,2,1,x.stats.generation});
            x.unavailable[i]=true;x.lifecycleSource[i]=sources[i];x.lifecycleNative[i]=receivers[i];
            x.poses[i]={};x.havePair[i]=false;x.pairs[i]={};
        }
        else if(disappeared[i]){
            if(!x.unavailable[i])x.retiredMotion[i]=PositionCapturedState(i,np::Epoch{1,2,1,x.stats.generation});
            x.absent[i]=true;x.unavailable[i]=false;x.lifecycleSource[i]=sources[i];x.poses[i]={};x.havePair[i]=false;x.pairs[i]={};
            x.lifecycleNative[i]=receivers[i];
        }
        else if(found[i]>=0)x.actors[i]=captured[found[i]];
    }
    // New script pairs: append, else reuse a settled tombstone, else native-local.
    for(unsigned k=0;k<extraCount;++k){const auto& actor=captured[extra[k]];int slot=-1;
        if(x.count<PositionActors)slot=int(x.count++);
        else for(unsigned i=0;i<x.count;++i)if(!rebind[i]&&found[i]<0&&PositionSlotRecyclable(i,source)){slot=int(i);break;}
        if(slot<0){if(untracked)++*untracked;continue;}
        PositionResetSlot(unsigned(slot));x.actors[slot]=actor;found[slot]=int(extra[k]);
    }
    return true;
}
bool PositionSourceRosterCanReload(){
    NpcPositionActor captured[PositionActors];const auto capturedCount=NpcPositionCapture(captured,PositionActors);
    if(capturedCount>PositionActors||!PositionReconcileRoster(captured,capturedCount,true))return false;
    for(unsigned i=0;i<positionStorage.count;++i){
        if(positionStorage.unavailable[i])return false;
        if(positionStorage.absent[i]){NpcLifecycleSourceReceipt receipt;
            if(!NpcLifecycleNativeSourceRead(positionStorage.actors[i],receipt)||!PositionSameBinding(receipt.actor,positionStorage.actors[i])||
               receipt.failed||receipt.pending||!receipt.completed||!receipt.despawnReturned||!receipt.releaseReturned||!receipt.bodyReturned)return false;}
    }
    return true;
}
void PositionRetainBindingFailure(const NpcPositionActor* next,unsigned count,unsigned previousCount,uint32_t now){
    auto& f=localReplay.bindingFailure;if(f.retained)return;
    const auto& x=positionStorage;f.retained=true;f.atMs=now;f.previousCount=previousCount;f.currentCount=count;
    // Retain the original arrays before PositionRevoke replaces the roster.
    // A missing capture does not prove destruction, death, or a specific failed
    // native read predicate. Never inspect the old body's memory here.
    for(unsigned i=0;i<previousCount;++i){
        if(i<count&&PositionSameBinding(x.actors[i],next[i]))continue;
        f.index=i;f.expected=x.actors[i];f.kind="missing_from_complete_capture";
        NpcLifecycleNativeSourceRead(f.expected,f.source);NpcLifecycleNativeRead(f.expected.path,f.receiver);
        for(unsigned j=0;j<count;++j)if(np::SamePath(x.actors[i].path,next[j].path)){
            f.observed=true;f.actual=next[j];f.kind=PositionSameBinding(f.expected,f.actual)?"capture_order_changed":"native_binding_changed";break;
        }
        return;
    }
    f.index=previousCount;f.kind="additional_complete_capture";
    if(previousCount<count){f.observed=true;f.actual=next[previousCount];}
}
PositionPeer* PositionFindPeer(uint64_t id){for(auto& p:positionStorage.peers)if(p.id==id)return &p;return nullptr;}
void PositionRevoke(){
    NpcReplicaGateExpect(nullptr,0);
    NpcLifecycleNativeResetReplica();
    NpcPairedNativeClearAndroid();NpcPoseReset();NativeHealthSyncResetAndroid();NpcReplicaNativeReset();
    for(auto& p:positionStorage.peers)p={};positionStorage.challenge=0;
    // Deadlines use wrapping signed differences. Zero is not "immediately"
    // during the upper half of DWORD uptime; arm against the actual clock.
    positionStorage.nextHello=PositionNow();
}
void PositionSendHandshake(uint64_t peer,bool ack,const np::Handshake& h){
    if((localReplay.replaying||localReplay.prepared)&&peer==ReplayHost){
        if(!ack){auto response=h;response.epoch.hostNonce=localReplay.authorityNonce;response.epoch.hostGeneration=1;
            uint8_t responseBytes[np::HandshakeBytes];const auto n=np::EncodeHandshake(true,response,responseBytes,sizeof(responseBytes));
            if(n)NpcPositionChannelReceive(ReplayHost,responseBytes,unsigned(n));
        }return;
    }
    uint8_t bytes[np::HandshakeBytes];const auto n=np::EncodeHandshake(ack,h,bytes,sizeof(bytes));
    if(n&&SteamTransport::Get().Send(peer,bytes,uint32_t(n),P2PSend::Reliable))++positionStorage.stats.sent;
}
np::State PositionState(const NpcPositionActor& a,const np::Epoch& epoch){
    np::State s;s.epoch=epoch;s.sequence=positionStorage.sequence;s.incarnation=a.id;s.path=a.path;
    std::copy(a.root,a.root+3,s.root);std::copy(a.physics,a.physics+3,s.physics);s.yaw=a.yaw;s.yawValid=a.yawValid;s.sampleTimeMs=PositionNow();s.health=a.health;s.paired=a.paired;s.hidden=a.hidden;return s;
}
// Host: what an NPC is doing with another NPC. Preys: its attack holds somebody who is no player. Held: it is itself held by the Alien (EAE690), or in a player's finishing blow (EADE68), and has not
// been dropped yet (the ragdoll flag of its animator).
bool PositionMemory(uintptr_t,void*,size_t);
bool PositionPreys(uintptr_t body){
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uint32_t action=0,type=0,victim=0,vt=0,spec=0;uint8_t player=1;
    return body&&PositionMemory(body+0x36C,&action,4)&&action&&PositionMemory(action,&type,4)&&type==base+0xEAE5D0&&PositionMemory(action+0x44,&victim,4)&&victim&&
        PositionMemory(victim,&vt,4)&&vt==base+0xEF5D80&&PositionMemory(victim+0x64,&spec,4)&&spec&&PositionMemory(spec+0x1C,&player,1)&&!player;
}
bool PositionHeldByAlien(uintptr_t body){
    if(NpcDeathHeldForTest(body))return true;
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));uint32_t action=0,type=0,dolls=0;uint8_t falls=0;
    if(!body||!PositionMemory(body+0x36C,&action,4)||!action||!PositionMemory(action,&type,4)||(type!=base+0xEAE690&&type!=base+0xEADE68))return false;
    return !(PositionMemory(body+0x3F0+0x324,&dolls,4)&&dolls&&PositionMemory(dolls+0x138,&falls,1)&&falls);
}
np::State PositionCapturedState(unsigned index,const np::Epoch& epoch){
    if(positionStorage.absent[index]){auto state=positionStorage.retiredMotion[index];state.epoch=epoch;state.sequence=positionStorage.sequence;return state;}
    auto s=PositionState(positionStorage.actors[index],epoch);const auto& pose=positionStorage.poses[index];
    s.sampleTimeMs=pose.lastMotionMs;
    if(pose.motionFromPose){std::copy(pose.frame.root,pose.frame.root+3,s.root);std::copy(pose.physics,pose.physics+3,s.physics);
        s.yaw=std::remainder(pose.frame.yaw,6.283185307f);s.yawValid=true;s.sampleTimeMs=pose.sampledMs;}
    if(positionStorage.havePair[index]&&positionStorage.pairs[index].phase!=npc_paired::Phase::Ended)s.paired=true;
    else if(Config::Get().npcKillPicture&&positionStorage.stats.self&&positionStorage.stats.self==positionStorage.stats.host&&!localReplay.recording){
        const auto& a=positionStorage.actors[index];
        if(s.paired&&(PositionPreys(a.body)||PositionHeldByAlien(a.body)))s.paired=false;
        if(a.kind!=npc_kind::Alien){auto& prey=positionStorage.prey[index];const auto was=prey.since;s.health=prey.Tell(a.id,s.health,PositionHeldByAlien(a.body),PositionNow());
            if(prey.since&&!was)AIMP_INFO("npc kill: actor %u (%s, %08X) dies in a hold (the Alien's, or a finishing blow); the friend sees that until it is dropped",a.id,npc_kind::Name(a.kind),a.parent);}
    }
    return s;
}
bool PositionLifecycleSend(uint64_t peer,const npc_lifecycle::Packet& packet){
    uint8_t bytes[npc_lifecycle::MaxBytes];const auto n=npc_lifecycle::Encode(packet,bytes,sizeof(bytes));if(!n)return false;
    if(peer==ReplayHost)return localReplay.prepared||localReplay.replaying;
    if(!SteamTransport::Get().Send(peer,bytes,unsigned(n),P2PSend::Reliable))return false;
    ++positionStorage.stats.sent;return true;
}
bool PositionLifecycleApplied(const NpcLifecycleNativeSnapshot& native,uint64_t authority,const npc_lifecycle::Packet& packet){
    const auto index=PositionFind(packet.event.path);const auto* peer=PositionFindPeer(authority);npc_lifecycle::Event accepted;
    if(index<0||!peer||!peer->bound||!PositionSameBinding(native.actor,positionStorage.actors[index])||
       native.self!=positionStorage.stats.self||!peer->lifecycle.Read({packet.event.path,packet.event.incarnation},accepted)||
       !npc_lifecycle::SameEvent(accepted,packet.event))return false;
    return native.enrolled&&!native.failed&&!native.pending&&native.absent&&native.authority==authority&&native.epoch==packet.epoch&&
        np::SamePath(native.actor.path,packet.event.path)&&native.incarnation==packet.event.incarnation&&
        native.requestedRevision==packet.event.revision&&native.appliedRevision==packet.event.revision&&native.sourceMs==packet.event.sourceMs&&
        native.nativeQueued&&native.pinCalled&&native.pinReturned&&native.referencesReleased&&
        native.despawnReturned&&native.releaseReturned&&native.bodyReturned&&native.queueCalls==1;
}
void PositionLifecycleReplies(){
    auto& x=positionStorage;const bool host=x.stats.self&&x.stats.self==x.stats.host;
    for(auto& peer:x.peers)if(peer.id&&peer.bound&&!host&&peer.id==x.stats.host)for(unsigned i=0;i<x.count;++i){
        NpcLifecycleNativeSnapshot native;if(!NpcLifecycleNativeRead(x.actors[i].path,native)||!native.requestedRevision)continue;
        npc_lifecycle::Packet packet;packet.kind=npc_lifecycle::Kind::Applied;packet.epoch=peer.epoch;
        packet.event={native.actor.path,native.incarnation,native.appliedRevision,native.sourceMs};
        if(PositionLifecycleApplied(native,peer.id,packet)&&int32_t(PositionNow()-peer.lifecycleNextSend[i])>=0&&PositionLifecycleSend(peer.id,packet))
            peer.lifecycleNextSend[i]=PositionNow()+100;
    }
}
// Client: the host ended a life that no replica here holds (its removal failed and it was given up, or it never had a body here). There
// is nothing to wait for: what is left of the body goes on its own (RemoveLeftover), and the host hears that this life is over, so
// that it streams the pair's next one. A late row of the ended life stays refused (the receiver's terminal entry).
bool PositionLifeOver(PositionPeer& p,int index,const npc_lifecycle::Packet& packet){
    auto& x=positionStorage;const auto& event=packet.event;
    if(NpcLifecycleNativeHolds(event.path,event.incarnation))return false;
    npc_lifecycle::Event known;const bool heard=p.lifecycle.Read({event.path,event.incarnation},known);
    if(heard?!npc_lifecycle::SameEvent(known,event):p.lifecycle.Enroll({event.path,event.incarnation})&&
       p.lifecycle.Accept(p.id,packet)==npc_lifecycle::Result::Rejected)return false;
    if(index>=0&&!x.absent[index]&&!x.unavailable[index]&&x.bodyLife[index]==event.incarnation)NpcLifecycleNativeRemoveLeftover(x.actors[index]);
    auto reply=packet;reply.kind=npc_lifecycle::Kind::Applied;PositionLifecycleSend(p.id,reply);return true;
}
bool PositionSendPair(uint64_t peer,const npc_paired::Packet& packet){
    uint8_t bytes[npc_paired::MaxBytes];const auto n=npc_paired::Encode(packet,bytes,sizeof(bytes));if(!n)return false;
    if(peer==ReplayHost)return localReplay.prepared||localReplay.replaying;
    if(!SteamTransport::Get().Send(peer,bytes,uint32_t(n),P2PSend::Reliable))return false;
    ++positionStorage.stats.sent;return true;
}
void PositionAbort(const char* reason){
    auto& r=localReplay;
    if(r.recording){r.error=reason;NpcPositionRecordStop();}
    if(r.replaying||r.prepared){r.error=reason;NpcPositionReplayStop();}
    else PositionRevoke();
    auto& s=positionStorage.stats;s.failed=true;s.enabled=false;s.state=reason;
    AIMP_ERR("NPC synchronization terminated: %s; native cleanup requested, restart required",reason);
}
void PositionQueueAbort(uint64_t peer,const npc_paired::Packet& packet){
    // Keep each terminal outcome until reliable transport accepts it, for the
    // same fixed 5 s as before. Never synthesize an Applied for it.
    if(PositionSendPair(peer,packet))return;
    for(auto& pending:positionStorage.aborts)if(!pending.peer){pending={peer,packet,PositionNow()+5000,PositionNow()+100};return;}
    AIMP_ERR("NPC paired Abort queue full; peer retires the encounter by its own native deadline");
}
void PositionNativeFaults(){
    npc_paired::Event fault;auto& x=positionStorage;
    while(NpcPairedNativeTakeFault(fault)){
        if(x.stats.failed)continue;
        for(const auto& peer:x.peers)if(peer.id&&peer.bound&&peer.id!=ReplayHost){
            npc_paired::Packet packet;packet.kind=npc_paired::Kind::Abort;packet.epoch=peer.epoch;packet.event=fault;
            PositionQueueAbort(peer.id,packet);
        }
        // One failed encounter retires that pairing, not the NPC channel. Its
        // own Break/cleanup still runs in the native phase and Reclaim releases
        // any player hold. Identity/lifetime faults below remain fatal.
        AIMP_WARN("NPC paired encounter retired: incarnation=%u action=%llu sequence=%u",
            fault.incarnation,static_cast<unsigned long long>(fault.actionRevision),fault.eventSequence);
        ++x.stats.pairedRetired;NpcPairedNativeRemove(fault.path,fault.actionRevision);
    }
    if(!x.stats.failed){
        for(unsigned i=0;i<x.count;++i){NpcLifecycleNativeSnapshot lifecycle;
            if(!x.absent[i]&&NpcLifecycleNativeRead(x.actors[i].path,lifecycle)&&lifecycle.failed&&lifecycle.enrolled&&
               NpcLifecycleNativeForgetReplica(x.actors[i].path)){x.remote[i]=false;x.givenUp[i]=lifecycle.reason;++x.stats.lifecycleGivenUp;}}
    }
    if(!x.stats.failed&&(localReplay.recording||(x.stats.host&&x.stats.host==x.stats.self))){
        for(unsigned i=0;i<x.count;++i){NpcLifecycleSourceReceipt source;
            if(NpcLifecycleNativeSourceRead(x.actors[i],source)&&source.failed){
                if(localReplay.recording){PositionAbort(source.reason);break;}
                NpcLifecycleNativeSettleSource(x.actors[i]);++x.stats.lifecycleGivenUp;}}
    }
    if(!x.stats.failed){
        const auto health=NativeHealthSyncRead();
        for(const auto& row:health.rows)if(row.active&&row.failed){
            AIMP_ERR("NPC native health failed: id=%u generation=%u revision=%u desired=%u current=%u reason=%s",
                row.id,row.generation,row.revision,row.desired,row.current,row.reason);
            // This actor's health is taken up again with its next state from the host.
            NativeHealthSyncRemove(row.path);++x.stats.healthGivenUp;break;
        }
    }
}
void PositionRetryAborts(uint32_t now){
    for(auto& pending:positionStorage.aborts)if(pending.peer){
        if(int32_t(now-pending.expires)>0){AIMP_ERR("NPC terminal outcome could not enter reliable transport before timeout");pending={};continue;}
        if(int32_t(now-pending.nextSend)<0)continue;
        if(PositionSendPair(pending.peer,pending.packet))pending={};
        else pending.nextSend=now+100;
    }
}
void PositionPairReplies(uint32_t now){
    auto& x=positionStorage;const bool host=x.stats.self&&x.stats.self==x.stats.host;
    for(auto& peer:x.peers)if(peer.id&&peer.bound)for(unsigned i=0;i<x.count;++i){
        if(x.absent[i]||x.unavailable[i])continue;
        auto& progress=peer.pairs[i];const auto& actor=x.actors[i];npc_paired::Event applied;uint32_t mashApplied=0;
        const bool read=NpcPairedNativeRead(actor,applied,mashApplied);
        if(host){
            if(progress.mashPending&&read&&applied.actionRevision==progress.pendingMash.event.actionRevision&&mashApplied>=progress.pendingMash.mashRevision){
                auto reply=progress.pendingMash;reply.kind=npc_paired::Kind::MashApplied;
                if(PositionSendPair(peer.id,reply))progress.mashPending=false;
            }
        }else if(peer.id==x.stats.host){
            if(read&&(applied.eventSequence!=progress.appliedAck||applied.actionRevision!=progress.appliedAction)){npc_paired::Packet reply;reply.kind=npc_paired::Kind::Applied;reply.epoch=peer.epoch;reply.event=applied;
                if(PositionSendPair(peer.id,reply)){progress.appliedAck=applied.eventSequence;progress.appliedAction=applied.actionRevision;}
            }
            npc_paired::Event event;uint32_t mash=0;
            if(int32_t(now-progress.nextMashSend)>=0&&NpcPairedNativeReadMash(actor,event,mash)){
                npc_paired::Packet packet;packet.kind=npc_paired::Kind::Mash;packet.epoch=peer.epoch;packet.event=event;packet.mashRevision=mash;
                if(PositionSendPair(peer.id,packet))progress.nextMashSend=now+50;
            }
        }
    }
}
bool PositionPoseFrame(unsigned index,const np::State& state,npc_snapshot::Frame& frame){
    if(positionStorage.absent[index]||positionStorage.unavailable[index])return false;
    const auto& p=positionStorage.poses[index];if(!p.valid)return false;
    frame={};frame.binding=npc_pose_wire::Binding(state,p.rig,npc_kind::PoseTemplate(positionStorage.actors[index].kind));frame.hostTick=p.sampledMs;
    frame.presentation=p.frame;frame.presentation.bones.sequence=state.sequence;frame.presentation.health=state.health;
    frame.maxHealth=positionStorage.actors[index].maxHealth;
    return npc_snapshot::Valid(frame);
}
// This actor's own authored rig under `key` (host: encoder input; client: the
// decoder's). The native adapter re-keys what it reads, so a cached entry is
// exactly the content its key names. At most 8 rigs; the least recent goes.
const pose_codec::Rig* PositionPoseRig(const NpcPositionActor& actor,uint64_t key){
    auto& x=positionStorage;if(!key)return nullptr;
    for(size_t i=0;i<x.poseRigs.size();++i)if(x.poseRigs[i].key==key){x.poseRigUse[i]=++x.poseRigClock;return &x.poseRigs[i];}
    size_t slot=x.poseRigs.size();
    if(slot==8){slot=0;for(size_t i=1;i<x.poseRigs.size();++i)if(x.poseRigUse[i]<x.poseRigUse[slot])slot=i;}
    else{x.poseRigs.reserve(8);x.poseRigUse.reserve(8);x.poseRigs.emplace_back();x.poseRigUse.push_back(0);}
    auto& rig=x.poseRigs[slot];
    if(!NpcPoseRig(actor,rig)||rig.key!=key){rig.key=0;rig.count=0;x.poseRigUse[slot]=0;return nullptr;}
    x.poseRigUse[slot]=++x.poseRigClock;return &rig;
}
// The encoder's closed-loop scratch: Present thread only, never the worker stack.
bones::Trs poseEncodeScratch[bones::MaxBones];
// One datagram per pose (npc_pose_wire::Encode). periodMs is this actor's
// promised cadence; 0 is the historical 20 Hz stream (local replay).
template<class Send> bool PositionEmitPose(const np::Epoch& epoch,const npc_snapshot::Frame& frame,const NpcPositionActor& actor,
        uint32_t periodMs,Send send){
    auto& s=positionStorage.stats;
    const auto* rig=PositionPoseRig(actor,frame.binding.rigKey);if(!rig){++s.poseNoRig;return false;}
    uint8_t packet[npc_pose_wire::MaxPacket];
    const auto n=npc_pose_wire::Encode(epoch,frame,*rig,periodMs,poseEncodeScratch,packet,sizeof(packet));
    if(!n){++s.poseUnencodable;return false;}
    if(!send(packet,unsigned(n)))return false;
    s.poseBytes+=n;s.poseLastBytes=uint32_t(n);s.poseDegraded+=(packet[5]&npc_pose_wire::LevelMask)!=0;return true;
}
// Host: which fresh captures go out this poll and the period each promises
// (net/npc_pose_rate.h). Distance is to the client player's copy, the only
// viewpoint a replica is seen from; without one every actor uses the near rate.
void PositionPoseSchedule(uint32_t now){
    auto& x=positionStorage;auto& s=x.stats;
    const auto remote=FullPlayerRemoteGetSnapshot();const bool known=remote.active&&remote.rootValid;
    const bool scaled=Config::Get().npcPoseRate;const auto frameMs=frame_window::LocalFrameMs();
    for(unsigned i=0;i<x.count;++i){auto& pose=x.poses[i];pose.send=pose.sentNow=false;
        if(!pose.valid||x.absent[i]||x.unavailable[i])continue;
        const auto& a=x.actors[i];npc_pose_rate::Input in;in.frameMs=frameMs;in.hidden=a.hidden;
        in.urgent=!scaled||!pose.sentOnce||a.paired||(x.havePair[i]&&x.pairs[i].phase!=npc_paired::Phase::Ended);
        if(known){in.distanceKnown=true;in.distanceM=np::Distance(a.root,remote.root);}
        if(pose.sentOnce&&pose.sentCount==pose.frame.bones.count)
            npc_pose_rate::Change(pose.frame.bones.model,pose.sent,pose.sentCount,in.changeRadians,in.changeM);
        else in.urgent=true;
        pose.periodMs=npc_pose_rate::PeriodMs(in);
        pose.send=npc_pose_rate::Due(pose.sentOnce,now,pose.sentAt,pose.promisedMs,pose.periodMs);
        if(!pose.send)++s.poseSkipped;
    }
}
// A capture any peer accepted becomes the idle reference and its period the
// promise the next one is due by.
void PositionPoseCommit(uint32_t now){
    auto& x=positionStorage;
    for(unsigned i=0;i<x.count;++i){auto& pose=x.poses[i];
        if(pose.sentNow){pose.sentOnce=true;pose.sentAt=now;pose.promisedMs=pose.periodMs;pose.sentCount=pose.frame.bones.count;
            memcpy(pose.sent,pose.frame.bones.model,pose.sentCount*sizeof(bones::Trs));}
        pose.send=pose.sentNow=false;
    }
}
// Host: the generic roster is every present slot, by script pair. Its revision
// bumps whenever that set (or an incarnation) changes.
void PositionBuildRoster(){
    auto& x=positionStorage;np::Roster next;
    for(unsigned i=0;i<x.count&&next.count<np::RosterMaxEntries;++i){
        if(x.absent[i]||x.unavailable[i])continue;const auto& a=x.actors[i];
        if(!a.leaf||!a.parent||!a.id||!npc_kind::Generic(a.kind))continue;
        next.entries[next.count++]={a.leaf,a.parent,a.id,a.kind};
    }
    if(!x.roster.revision||!next.SameEntries(x.roster)){next.revision=x.roster.revision+1;if(!next.revision)next.revision=1;
        x.roster=next;x.nextRoster=PositionNow();}
    x.stats.rosterRevision=x.roster.revision;x.stats.rosterCount=x.roster.count;
}
// Grace before a client creates a host NPC itself: the local mission script
// gets the first chance to spawn the same pair (both sides run the script).
constexpr uint32_t kSpawnGraceMs=3000;
// A pair whose last life ended here by the host's word: the host has made it again and its script is through. (The spawn flag is
// idempotent, so a script here that does the same a moment later changes nothing.)
constexpr uint32_t kRespawnGraceMs=500,kSpawnAskAgainMs=5000;
void PositionSendRoster(PositionPeer& p){
    auto& x=positionStorage;if(!p.bound||p.id==ReplayHost||!x.roster.revision)return;
    auto roster=x.roster;roster.epoch=p.epoch;uint8_t bytes[np::RosterMaxBytes];
    const auto n=np::EncodeRoster(roster,bytes,sizeof(bytes));
    if(n&&SteamTransport::Get().Send(p.id,bytes,uint32_t(n),P2PSend::Reliable))++x.stats.sent;
}
// Client: compare the authority's roster with the local actors. A local actor
// the host does not stream leaves the load lease (native-local, still passive
// while this is a replica client); a host actor without a local one waits for
// its native lifetime here (mission scripts on both sides spawn by pair).
void PositionApplyHostRoster(){
    auto& x=positionStorage;auto& s=x.stats;s.hostRosterCount=s.awaitingLocal=s.localOnly=s.replicas=0;
    const auto* peer=PositionFindPeer(s.host);
    if(!peer||!peer->bound||!peer->haveRoster||s.self==s.host){NpcReplicaGateExpect(nullptr,0);return;}
    const auto& roster=peer->hostRoster;s.hostRosterCount=roster.count;
    // From their first moment the bodies of these pairs do nothing of their own.
    uint32_t pairs[np::RosterMaxEntries][2]{};unsigned expected=0;
    for(unsigned k=0;k<roster.count;++k)if(roster.entries[k].parent!=Config::Get().debugNpcNeverBind){
        pairs[expected][0]=roster.entries[k].leaf;pairs[expected++][1]=roster.entries[k].parent;}
    NpcReplicaGateExpect(pairs,expected);
    for(unsigned i=0;i<x.count;++i){
        if(x.absent[i]||x.unavailable[i])continue;const auto& a=x.actors[i];
        s.replicas+=x.remote[i];
        if(roster.Find(a.leaf,a.parent)<0){++s.localOnly;NpcReplicaBootstrapRelease(a.path);}
    }
    const auto now=PositionNow();
    for(unsigned k=0;k<roster.count;++k){bool local=false;const auto& e=roster.entries[k];
        for(unsigned i=0;i<x.count&&!local;++i)local=!x.absent[i]&&!x.unavailable[i]&&x.actors[i].leaf==e.leaf&&x.actors[i].parent==e.parent;
        s.awaitingLocal+=!local;
        PositionStorage::Awaiting* row=nullptr;
        for(auto& a:x.awaiting)if(a.since&&a.leaf==e.leaf&&a.parent==e.parent){row=&a;break;}
        if(local){if(row)*row={};continue;}
        if(!row){for(auto& a:x.awaiting)if(!a.since){a={e.leaf,e.parent,now?now:1,0};row=&a;break;}if(!row)continue;}
        bool lived=false;for(unsigned i=0;i<x.count&&!lived;++i)lived=x.absent[i]&&x.bodyLife[i]&&x.actors[i].leaf==e.leaf&&x.actors[i].parent==e.parent;
        for(const auto& w:x.watch)lived=lived||(w.actor==e&&w.take.rebuilds);   // removed here to be made anew
        if(uint32_t(now-row->since)>=(lived?kRespawnGraceMs:kSpawnGraceMs)&&(!row->asked||uint32_t(now-row->asked)>=kSpawnAskAgainMs)&&
           NpcLifecycleNativeRequestSpawn(s.host,e.leaf,e.parent))row->asked=now?now:1;
    }
    // A pair the authority no longer names stops waiting.
    for(auto& a:x.awaiting)if(a.since&&roster.Find(a.leaf,a.parent)<0)a={};
}
bool PositionMemory(uintptr_t,void*,size_t);
bool PositionOwnRoot(float root[3]){
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto local=npc_position_native::NativePlayer(base,[](uintptr_t at,uint32_t* v){return at&&PositionMemory(at,v,4);});
    return local&&PositionMemory(local+0x70,root,12)&&std::isfinite(root[0])&&std::isfinite(root[1])&&std::isfinite(root[2]);
}
constexpr float kNearPlayerM=25.0f;
// Host: tells the target and attack hooks which NPCs the friend's game shows where they are (npc_unseen_gate.h). A body there that
// stands elsewhere (made by its own script, bound to nothing) counts as none. While the friend's machine is silent as a whole
// nothing changes: that is the link, not this NPC.
void PositionSightTick(uint32_t now){
    auto& x=positionStorage;const auto& s=x.stats;const PositionPeer* peer=nullptr;
    if(Config::Get().npcUnseenHarmless&&s.enabled&&!s.failed&&s.scopeReady&&s.host&&s.host==s.self&&!localReplay.recording&&!localReplay.replaying&&
       !localReplay.prepared)for(const auto& p:x.peers)if(p.id){peer=&p;break;}
    if(!peer){npc_unseen_gate::Stop();x.nextSight=now;return;}
    if(int32_t(now-x.nextSight)<0)return;x.nextSight=now+50;
    const auto friend_=FullPlayerRemoteGetSnapshot();const bool known=friend_.active&&friend_.rootValid;
    const bool silent=peer->bound&&uint32_t(now-peer->handshakeAt)>=2500;
    for(unsigned i=0;i<PositionActors;++i){auto& gate=npc_unseen_gate::seen[i];
        if(i>=x.count||x.absent[i]||x.unavailable[i]){gate.store(0,std::memory_order_relaxed);continue;}
        const auto& a=x.actors[i];auto& sight=x.sight[i];
        if((x.havePair[i]&&x.pairs[i].phase!=npc_paired::Phase::Ended&&x.pairs[i].victim==npc_paired::Victim::ClientPlayer)||
           PlayerHidingKillNativeOwns(a))sight.Busy(a.id);
        else if(!silent||sight.id!=a.id){
            np::State there;const bool near_=peer->bound&&peer->receiver.Read(a.path,now,there)&&there.health&&
                np::Distance(there.root,a.root)<=npc_unseen_gate::NearM;
            sight.Step(a.id,near_,now);
        }
        gate.store(sight.shown?a.body:0,std::memory_order_relaxed);
        const bool matters=known&&a.health&&!NpcCutsceneActor(a.body)&&np::Distance(a.root,friend_.root)<=kNearPlayerM;
        if(sight.shown||!matters){
            if(sight.shown&&x.sightTold[i]){x.sightTold[i]=false;AIMP_INFO("npc sync: the friend's game shows actor %u (%08X) again",a.id,a.parent);}
            x.sightSince[i]=0;continue;}
        if(!x.sightSince[i])x.sightSince[i]=now?now:1;
        else if(!x.sightTold[i]&&uint32_t(now-x.sightSince[i])>=3000){x.sightTold[i]=true;
            AIMP_WARN("npc sync: the friend's game has no body near actor %u (%s, %08X), %.1f m from the friend, for 3 s; it leaves the friend alone until it has",
                a.id,npc_kind::Name(a.kind),a.parent,np::Distance(a.root,friend_.root));}
    }
    npc_unseen_gate::watching.store(true,std::memory_order_relaxed);
}
// Client: takes over what the ordinary way did not (npc_takeover.h). The ordinary way is the next state of the host, 16 times a second.
void PositionTakeover(uint32_t now){
    auto& x=positionStorage;const auto& s=x.stats;
    if(int32_t(now-x.nextTakeover)<0)return;x.nextTakeover=now+100;
    auto* peer=s.host&&s.self!=s.host?PositionFindPeer(s.host):nullptr;
    if(!peer||!peer->bound||!peer->haveRoster||!s.enabled||s.failed||localReplay.replaying||localReplay.prepared)return;
    const auto phases=NpcOwnershipAiPhases();const bool runs=phases!=x.takeoverPhases;x.takeoverPhases=phases;
    const auto lease=NpcReplicaBootstrapRead();const bool admitting=lease.active&&!lease.committed&&!lease.failed;
    for(auto& w:x.watch){
        const auto& e=w.actor;if(!e.incarnation||e.parent==Config::Get().debugNpcNeverBind)continue;
        int i=-1;for(unsigned k=0;k<x.count;++k)if(!x.absent[k]&&x.actors[k].leaf==e.leaf&&x.actors[k].parent==e.parent)i=int(k);
        const bool here=i>=0&&!x.unavailable[i];const NpcPositionActor none{};const auto& a=here?x.actors[i]:none;
        const bool bound=here&&x.remote[i]&&x.bodyLife[i]==e.incarnation;
        const bool fresh=w.heardAt&&uint32_t(now-w.heardAt)<=1000&&w.health;
        const bool scene=here&&NpcCutsceneActor(a.body);
        auto seen=bound?npc_takeover::Seen::Bound:!runs||admitting||!fresh||scene?npc_takeover::Seen::Paused:here?npc_takeover::Seen::Unbound:npc_takeover::Seen::Absent;
        char state[112]{};bool activity=false;float off=0;
        if(seen==npc_takeover::Seen::Unbound){activity=NpcReplicaGateDescribe(a.body,state,sizeof(state));off=np::Distance(a.root,w.root);}
        const bool same=activity&&off<=npc_takeover::SameSceneM;
        const auto before=w.take;const auto step=w.take.Tick(seen,a.id,!a.health,same,now);
        if(seen==npc_takeover::Seen::Bound&&before.forces+before.rebuilds){++x.takeoverBound;
            AIMP_INFO("npc sync: the host's actor %u (%08X) is taken over now, after %u ms (forced %u, made anew %u)",e.incarnation,e.parent,before.Waited(now),before.forces,before.rebuilds);}
        if(step==npc_takeover::Step::None)continue;
        const char* why=!a.health?"a dead body in its place":x.givenUp[i]?x.givenUp[i]:x.refusal[i]?x.refusal[i]:"no reason known";
        // What the slot remembers of an earlier binding goes with the records it speaks of.
        const bool dropped=NpcLifecycleNativeDropStale(a);if(dropped)x.remote[i]=false;
        if(step==npc_takeover::Step::Force){
            ++x.takeoverForces;NpcReplicaGateTakeOver(a,!same);
            peer->lifecycle.Expire([&](const entity_path::Path& path){for(unsigned k=0;k<x.count;++k)
                if(!x.absent[k]&&np::SamePath(x.actors[k].path,path)&&peer->hostRoster.Find(x.actors[k].leaf,x.actors[k].parent)>=0)return true;return false;});
            AIMP_WARN("npc sync: the host's actor %u (%s, %08X) has body %u here, %.1f m off, not taken over for %u ms: %s (%s); taken by force, try %u%s",
                e.incarnation,npc_kind::Name(e.kind),e.parent,a.id,off,w.take.Waited(now),why,state,w.take.forced,dropped?"":", the engine is still inside its old record");
        }else{
            ++x.takeoverRebuilds;const bool queued=NpcLifecycleNativeRemoveLeftover(a);
            AIMP_WARN("npc sync: the host's actor %u (%s, %08X) has body %u here, %.1f m off, not taken over for %u ms: %s (%s); the body is removed and made anew, try %u%s",
                e.incarnation,npc_kind::Name(e.kind),e.parent,a.id,off,w.take.Waited(now),why,state,w.take.rebuilds,queued?"":" (not possible now)");
        }
    }
}
// Client, for the log of a live session: is every living NPC of the host near a player bound to a body here, and how far off is that
// body? One line a minute (a second one only if it does not fit), and one at once for an NPC that has had no body for 3 s.
void PositionWatch(uint32_t now){
    auto& x=positionStorage;const auto& s=x.stats;
    if(int32_t(now-x.nextWatch)<0)return;x.nextWatch=now+500;
    const auto* peer=s.host&&s.self!=s.host?PositionFindPeer(s.host):nullptr;
    if(!peer||!peer->bound||!peer->haveRoster){for(auto& w:x.watch)w={};x.nextWatchLine=now+60000;return;}
    const auto& roster=peer->hostRoster;
    for(auto& w:x.watch)if(w.actor.incarnation){bool named=false;for(unsigned k=0;k<roster.count;++k)named=named||roster.entries[k]==w.actor;if(!named)w={};}
    for(unsigned k=0;k<roster.count;++k){PositionStorage::Watch* free=nullptr;bool have=false;
        for(auto& w:x.watch){have=have||w.actor==roster.entries[k];if(!w.actor.incarnation&&!free)free=&w;}
        if(!have&&free)free->actor=roster.entries[k];}
    float own[3]{};const bool haveOwn=PositionOwnRoot(own);
    const auto partner=FullPlayerRemoteGetSnapshot();const bool havePartner=partner.active&&partner.rootValid;
    const auto slotOf=[&](const np::RosterEntry& e){for(unsigned i=0;i<x.count;++i)if(!x.absent[i]&&x.actors[i].leaf==e.leaf&&x.actors[i].parent==e.parent)return int(i);return -1;};
    const auto why=[&](int i,const np::RosterEntry& e)->const char*{
        if(i<0)return NpcLifecycleNativeSpawnState(e.leaf,e.parent);
        if(x.unavailable[i])return "its old body is being removed";
        if(x.givenUp[i])return x.givenUp[i];
        return !x.actors[i].health?"a dead body in its place":x.remote[i]?"no fresh state taken":NpcCutsceneActor(x.actors[i].body)?"made for a scene, its own script moves it":
            x.refusal[i]?x.refusal[i]:"the body here is not taken over";};
    for(auto& w:x.watch){if(!w.actor.incarnation||!w.heardAt||uint32_t(now-w.heardAt)>2000||!w.health){w.apartSince=0;continue;}
        const float toOwn=haveOwn?np::Distance(w.root,own):1e6f,toPartner=havePartner?np::Distance(w.root,partner.root):1e6f;
        if((std::min)(toOwn,toPartner)>kNearPlayerM){w.apartSince=0;continue;}
        const int i=slotOf(w.actor);w.near_=true;
        w.bound=i>=0&&!x.unavailable[i]&&x.remote[i]&&x.bodyLife[i]==w.actor.incarnation;
        // Bound, and still somewhere else for 3 s: what its drive says about it.
        const float off=i>=0&&!x.unavailable[i]?np::Distance(x.actors[i].root,w.root):0;
        if(!w.bound||off<=2.0f){
            if(w.offTold)AIMP_INFO("npc sync: actor %u (%08X) is at the host's place again, after %u s",w.actor.incarnation,w.actor.parent,uint32_t(now-w.offSince)/1000u);
            w.offTold=false;w.offSince=0;}
        else if(!w.offSince)w.offSince=now?now:1;
        else if(!w.offTold&&uint32_t(now-w.offSince)>=3000){w.offTold=true;const char* state="no drive";
            const auto native=NpcReplicaNativeRead();for(const auto& row:native.rows)if(row.active&&np::SamePath(row.path,x.actors[i].path))state=row.state;
            AIMP_WARN("npc sync: actor %u (%s, %08X) is %.1f m from the host's place for 3 s: %s",w.actor.incarnation,npc_kind::Name(w.actor.kind),w.actor.parent,off,state);}
        if(i>=0&&!x.unavailable[i]&&w.samples<std::size(w.cm))w.cm[w.samples++]=uint16_t((std::min)(np::Distance(x.actors[i].root,w.root)*100.0f,65000.0f));
        if(w.bound||(i>=0&&NpcCutsceneActor(x.actors[i].body)&&x.actors[i].health)){
            if(w.told)AIMP_INFO("npc sync: the host's actor %u (%08X) has its body here now, after %u s",w.actor.incarnation,w.actor.parent,uint32_t(now-w.apartSince)/1000u);
            w.told=false;w.apartSince=0;continue;}
        if(!w.apartSince)w.apartSince=now?now:1;
        else if(!w.told&&uint32_t(now-w.apartSince)>=3000){w.told=true;
            AIMP_WARN("npc sync: the host's actor %u (%s, %08X:%08X) at %.2f %.2f %.2f, %.1f m from the own player, has no body here for 3 s: %s",
                w.actor.incarnation,npc_kind::Name(w.actor.kind),w.actor.leaf,w.actor.parent,w.root[0],w.root[1],w.root[2],toOwn,why(i,w.actor));}
    }
    if(!x.nextWatchLine)x.nextWatchLine=now+60000;
    if(int32_t(now-x.nextWatchLine)<0)return;x.nextWatchLine=now+60000;
    std::string line;unsigned listed=0,apart=0;
    const auto flush=[&]{if(!line.empty())AIMP_INFO("npc sync, last minute, off the host's place (median/most):%s",line.c_str());line.clear();};
    for(auto& w:x.watch){if(!w.actor.incarnation||!w.near_)continue;
        char row[220];float median=-1,most=-1;
        if(w.samples){std::sort(w.cm,w.cm+w.samples);median=w.cm[w.samples/2]/100.0f;most=w.cm[w.samples-1]/100.0f;}
        if(w.bound)_snprintf_s(row,sizeof(row),_TRUNCATE," %u %08X %.2f/%.2f m;",w.actor.incarnation,w.actor.parent,median,most);
        else{++apart;_snprintf_s(row,sizeof(row),_TRUNCATE," %u %08X NOT BOUND (%s) %.2f/%.2f m;",w.actor.incarnation,w.actor.parent,why(slotOf(w.actor),w.actor),median,most);}
        if(line.size()+std::strlen(row)>850)flush();
        line+=row;++listed;w.near_=false;w.samples=0;
    }
    if(listed){char tail[160];_snprintf_s(tail,sizeof(tail),_TRUNCATE," %u listed, %u without a body; given up %u, refused lifecycle %u health %u replica %u",
        listed,apart,s.lifecycleGivenUp,s.refusedLifecycle,s.refusedHealth,s.refusedReplica);line+=tail;flush();}
}
// Both machines, once a frame: what the NPCs' legs do and how the dead lie. A jump is a line of its own (npc_motion_log.h).
void PositionMotionTick(uint32_t now,const NpcReplicaNativeSnapshot& native){
    auto& x=positionStorage;const auto& s=x.stats;if(!s.enabled||!s.scopeReady)return;
    npc_kind::runSpeed.store(Config::Get().npcRunSpeed,std::memory_order_relaxed);npc_walk_ahead::walkOn.store(Config::Get().alienWalkOn,std::memory_order_relaxed);
    const auto* peer=s.host&&s.self!=s.host?PositionFindPeer(s.host):nullptr;
    for(unsigned i=0;i<x.count;++i){
        if(x.absent[i]||x.unavailable[i])continue;const auto& a=x.actors[i];
        const float* hostRoot=nullptr;np::State there;
        if(peer){if(peer->bound&&peer->receiver.Read(a.path,now,there)){hostRoot=there.root;
                if(x.speedId[i]!=there.incarnation){x.speedId[i]=there.incarnation;x.speed[i]={};}
                x.speed[i].Put(there.sampleTimeMs,there.root[0],there.root[2]);}}
        else{float root[3]{};if(x.speedId[i]!=a.id){x.speedId[i]=a.id;x.speed[i]={};}
            if(uint32_t(now-(x.speed[i].count?x.speed[i].ring[(x.speed[i].count-1)%8].tick:0))>=40&&PositionMemory(a.body+0x70,root,12))x.speed[i].Put(now,root[0],root[2]);
            x.follow[i].fastest=(std::max)(x.follow[i].fastest,x.speed[i].now);}
        NpcDeathWatch(a.body,a.id,a.generation,a.kind,a.leaf,a.parent,hostRoot);
        if(!peer||!x.remote[i])continue;
        for(const auto& r:native.rows){if(!r.active||r.id!=a.id||!np::SamePath(r.path,a.path))continue;
            const bool follows=!r.held&&a.health&&!r.hidden;
            const auto j=x.follow[i].Step(a.id,r.corrected,r.error,follows,x.speed[i].now,now);
            if(j.is&&j.metres>=.5f&&a.kind!=npc_kind::Alien&&x.jumpsTold<400){++x.jumpsTold;
                AIMP_INFO("npc jump: %u (%s, %08X) is set down %.2f m on (height %.2f m); the host's went %.1f m/s, at most %.1f in the last second; it had stood for %u ms; its action %u",
                    a.id,npc_kind::Name(a.kind),a.parent,j.metres,r.target[1]-r.root[1],x.speed[i].now,x.speed[i].recent,j.stoodMs,r.headingProbe.actionType);}
            break;}
    }
}
// [spawn] alien (host only, off by default): the authored M07 Xenomorph joins
// alien_delay_s after the first bound client of this load, through the same
// host-driven spawn (5389C0 spawn flag in the gated trigger phase) as the twin
// `alien-spawn` command. Once per load; the client's replica follows by pair.
//
// Spawn gate: the client always has a bound replica before the Alien
// can touch, grab or kill anyone (at its entry it kills a player within 2 s, while
// a replica takes 3-4 s to bind).
// - Clear entry: the spawn waits until every player, the host's own and the client's
//   copy, is [spawn] alien_clear_m from the entry point (ReceptionEntry, or the
//   world origin for alien_entry = origin).
// - Hold: before the request the host arms NpcOwnershipSetHostHold for the pair, so
//   the new body is held passive from its first AI phase (spec+1F = 0: no behaviour
//   tree, no attack, refused damage; it still moves, animates and streams). It is
//   released once every bound client has reported its replica of the pair within
//   ReplicaNearM of the host's body for ReplicaConfirmMs. A replica that never reports
//   leaves it held (after session_timeouts::kAlienReplicaBindMs the state says so):
//   an inert Alien, never a despawn and never a release without a replica.
// The twin `alien-spawn` command is not gated (scenarios provoke on purpose).
constexpr float ReplicaNearM=2.0f;constexpr uint32_t ReplicaConfirmMs=1000;
struct HostAlienSpawn {
    uint32_t generation=0,boundAt=0,requestedAt=0,heldAt=0,confirmedSince=0,releasedAt=0;
    bool requested=false,held=false,released=false,timedOut=false;
    float clear[2]{-1,-1},replicaError=-1;
    const char* state="off";
};
HostAlienSpawn hostAlienSpawn;
bool PositionMemory(uintptr_t at,void* out,size_t n){
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
float PositionDistance(const float a[3],const float b[3]){
    const float dx=a[0]-b[0],dy=a[1]-b[1],dz=a[2]-b[2];return std::sqrt(dx*dx+dy*dy+dz*dz);
}
// Distances of the host's own player and the client's copy (host side) to the
// spawn's entry point; -1 where a root is unreadable.
void PositionAlienEntryClearance(float out[2]){
    out[0]=out[1]=-1.0f;
    const float origin[3]{0,0,0};
    const float* entry=Config::Get().spawnAlienEntry=="reception"?authored_alien::Entry():origin;
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto read=[](uintptr_t at,uint32_t* v){return at&&PositionMemory(at,v,4);};
    const auto local=npc_position_native::NativePlayer(base,read);float root[3]{};
    if(local&&PositionMemory(local+0x70,root,sizeof(root))&&std::isfinite(root[0])&&std::isfinite(root[1])&&std::isfinite(root[2]))
        out[0]=PositionDistance(root,entry);
    const auto copy=FullPlayerRemoteGetSnapshot();
    if(copy.active&&copy.rootValid)out[1]=PositionDistance(copy.root,entry);
}
void PositionHostAlienSpawn(){
    auto& x=positionStorage;auto& s=x.stats;const auto& c=Config::Get();auto& h=hostAlienSpawn;
    if(!c.spawnAlien){if(h.requested&&!h.released)NpcOwnershipSetHostHold(0,0);h={};return;}
    // The active level's manifest names no front-stage Xenomorph (game/authored_alien_policy.h).
    if(!authored_alien::HasCandidate()){if(h.requested&&!h.released)NpcOwnershipSetHostHold(0,0);h={};h.state="level_has_no_alien_candidate";return;}
    const auto generation=CharacterSpawnGeneration();const auto& alien=authored_alien::Candidate();
    // A new load starts over: no hold may outlive its pair's lifetime.
    if(h.generation!=generation){if(h.requested)NpcOwnershipSetHostHold(0,0);h={};h.generation=generation;h.state="waiting_for_client";}
    const auto now=PositionNow();
    // A save has taken it out of the world (game/second_alien.h): it comes again, without the delay.
    if(h.requested&&SecondAlienMayReturn()){NpcOwnershipSetHostHold(0,0);h={};h.generation=generation;
        h.boundAt=now-uint32_t(c.spawnAlienDelayS)*1000u;if(!h.boundAt)h.boundAt=1;h.state="comes_again_after_a_save";}
    if(h.requested){
        if(h.released)return;
        // The host's body of the pair, captured this load.
        int slot=-1;
        for(unsigned i=0;i<x.count&&slot<0;++i)if(!x.absent[i]&&!x.unavailable[i]&&x.actors[i].leaf==alien.leaf&&x.actors[i].parent==alien.parent)slot=int(i);
        if(slot<0){h.state=h.heldAt?"held_body_absent":"spawn_requested";return;}
        const auto& actor=x.actors[slot];
        h.held=NpcOwnershipHeld(actor.body);if(h.held&&!h.heldAt)h.heldAt=now?now:1;
        // Every bound client's replica of that pair reports (feedback rows of the
        // path), close to the host's body.
        bool all=s.boundPeers!=0;float worst=-1;
        for(const auto& p:x.peers){if(!p.id||!p.bound)continue;np::State replica;
            if(!p.receiver.Read(actor.path,now,replica)){all=false;continue;}
            const float error=PositionDistance(replica.root,actor.root);worst=std::max(worst,error);if(error>ReplicaNearM)all=false;}
        h.replicaError=worst;
        if(!all||!s.boundPeers)h.confirmedSince=0;else if(!h.confirmedSince)h.confirmedSince=now?now:1;
        if(h.confirmedSince&&uint32_t(now-h.confirmedSince)>=ReplicaConfirmMs){
            NpcOwnershipSetHostHold(0,0);h.released=true;h.releasedAt=now?now:1;h.state="released";
            AIMP_INFO("npc channel: [spawn] alien=1: released %ums after the request; the client's replica reported for %ums (error %.2f m)%s",
                      uint32_t(now-h.requestedAt),uint32_t(now-h.confirmedSince),h.replicaError,h.held?"":", the hold never engaged");
            return;
        }
        if(!h.timedOut&&uint32_t(now-h.requestedAt)>=session_timeouts::kAlienReplicaBindMs){
            h.timedOut=true;AIMP_WARN("npc channel: [spawn] alien=1: no replica of the Alien reported by the client after %u s; it stays held (inert), never released without one",
                                     session_timeouts::kAlienReplicaBindMs/1000u);}
        h.state=h.timedOut?"held_no_replica":h.held?"held_waiting_client_replica":"waiting_hold";
        return;
    }
    if(!generation||!s.enabled||s.failed||!s.scopeReady||!s.self||s.host!=s.self||!s.boundPeers||
       localReplay.recording||localReplay.replaying||localReplay.prepared){h.boundAt=0;h.state="waiting_for_client";return;}
    if(!h.boundAt)h.boundAt=now?now:1;
    if(uint32_t(now-h.boundAt)<uint32_t(c.spawnAlienDelayS)*1000u){h.state="waiting_delay";return;}
    PositionAlienEntryClearance(h.clear);
    if(c.spawnAlienClearM>0&&(h.clear[0]<c.spawnAlienClearM||h.clear[1]<c.spawnAlienClearM)){h.state="waiting_players_clear_of_entry";return;}
    // Armed before the request: the body's very first AI phase finds it held.
    NpcOwnershipSetHostHold(alien.leaf,alien.parent);
    if(NpcLifecycleNativeRequestSpawn(s.host,alien.leaf,alien.parent)){
        h.requested=true;h.requestedAt=now?now:1;h.state="spawn_requested";
        AIMP_INFO("npc channel: [spawn] alien=1: authored Xenomorph spawn requested %us after the client bound (entry %s, players %.1f m and %.1f m away); held until the client's replica reports",
                  uint32_t(now-h.boundAt)/1000u,c.spawnAlienEntry.c_str(),h.clear[0],h.clear[1]);
    }else{NpcOwnershipSetHostHold(0,0);h.state="spawn_refused_retrying";}
}
void PositionSendRows(PositionPeer& p,bool feedback){
    if(!p.bound)return;
    if((localReplay.replaying||localReplay.prepared)&&p.id==ReplayHost)return; // Never send synthetic identity to Steam.
    for(unsigned i=0;i<positionStorage.count;++i){
        if(positionStorage.unavailable[i])continue;
        if(positionStorage.absent[i]){
            if(!feedback){const auto& receipt=positionStorage.lifecycleSource[i];auto& sent=p.lifecycleSent[i];
                if(receipt.completed&&!receipt.failed){npc_lifecycle::Packet packet;packet.epoch=p.epoch;
                    packet.event={receipt.actor.path,receipt.actor.id,receipt.revision,receipt.sourceMs};
                    if(!npc_lifecycle::SameEvent(sent,packet.event)){sent=packet.event;p.lifecycleAcknowledged[i]=0;p.lifecycleNextSend[i]=p.lifecycleSince[i]=PositionNow();}
                    if(p.lifecycleAcknowledged[i]!=sent.revision&&int32_t(PositionNow()-p.lifecycleNextSend[i])>=0&&PositionLifecycleSend(p.id,packet))
                        p.lifecycleNextSend[i]=PositionNow()+100;
                }
            }
            continue;
        }
        // The host takes a feedback row as proof that the friend sees this NPC (npc_unseen_gate.h). A body of the pair that
        // is not taken over stands wherever this game's own script put it, and the host's NPC may walk right past it.
        if(feedback&&!positionStorage.remote[i])continue;
        const auto s=PositionCapturedState(i,p.epoch);uint8_t bytes[np::MaxBytes];
        const auto n=np::Encode(feedback,s,bytes,sizeof(bytes));
        // Health transitions (including terminal death) use Steam's reliable
        // stream; ordinary movement remains replaceable. The same sequenced
        // absolute outcome is still repeated in subsequent current snapshots.
        const bool outcome=!feedback&&(!p.healthSent[i]||p.lastHealth[i]!=s.health);
        if(n&&SteamTransport::Get().Send(p.id,bytes,uint32_t(n),outcome?P2PSend::Reliable:P2PSend::UnreliableNoDelay)){
            ++positionStorage.stats.sent;if(outcome){p.healthSent[i]=true;p.lastHealth[i]=s.health;}}
        auto& pose=positionStorage.poses[i];
        if(!feedback&&pose.send){npc_snapshot::Frame frame;
            if(PositionPoseFrame(i,s,frame)&&PositionEmitPose(p.epoch,frame,positionStorage.actors[i],pose.periodMs,[&](const uint8_t* packet,unsigned size){
                if(!SteamTransport::Get().Send(p.id,packet,size,P2PSend::UnreliableNoDelay))return false;
                ++positionStorage.stats.sent;++positionStorage.stats.poseSent;return true;}))pose.sentNow=true;
        }
        if(!feedback&&positionStorage.havePair[i]){const auto& event=positionStorage.pairs[i];auto& progress=p.pairs[i];
            if(!npc_paired::SameAction(progress.sent,event)){progress.sent=event;progress.acknowledged=0;progress.nextSend=0;progress.journal={};}
            else progress.sent=event;
            const auto now=PositionNow();
            if(progress.acknowledged!=event.eventSequence&&int32_t(now-progress.nextSend)>=0){
                // Begin journal (npc_paired_journal.h): an End this peer was never sent open goes out
                // after its journaled open state on the same reliable lane, or once if there is none.
                const auto& open=positionStorage.pairOpen[i];
                const auto plan=npc_paired_journal::Decide(progress.journal,event,open.actionRevision?&open:nullptr,Config::Get().npcPairedBeginJournal);
                npc_paired::Packet packet;packet.epoch=p.epoch;bool ready=true;
                if(plan.sendOpen){packet.event=open;ready=PositionSendPair(p.id,packet);
                    if(ready){npc_paired_journal::Sent(progress.journal,open);++positionStorage.stats.pairedJournalSent;}}
                if(ready&&plan.sendLatest){packet.event=event;
                    if(PositionSendPair(p.id,packet)){
                        if(event.phase==npc_paired::Phase::Ended&&!progress.journal.openSent)++positionStorage.stats.pairedEndOnlySent;
                        npc_paired_journal::Sent(progress.journal,event);progress.nextSend=now+100;
                        if(event.window&&event.phase==npc_paired::Phase::Active&&Config::Get().npcGrabWindow){packet.kind=npc_paired::Kind::Window;PositionSendPair(p.id,packet);}}}
                if(plan.suppressed){++positionStorage.stats.pairedEndOnlySuppressed;progress.nextSend=now+100;}
            }
        }
    }
}
void PositionRecordRows(uint32_t now){
    auto& r=localReplay;auto& x=positionStorage;if(!r.recording)return;
    if(r.generation!=x.stats.generation||!x.stats.scopeReady){r.error="recording_scope_changed";NpcPositionRecordStop();return;}
    r.durationMs=uint32_t(now-r.started);
    if(r.durationMs>npc_replay::LimitMs){NpcPositionRecordStop();return;}
    for(unsigned i=0;i<x.count;++i){
        if(x.unavailable[i])continue;
        auto state=PositionCapturedState(i,np::Epoch{1,2,1,r.generation});state.sequence=r.framesCaptured+1;
        uint8_t data[np::MaxBytes];const auto n=np::Encode(false,state,data,sizeof(data));
        npc_snapshot::Frame pose;const bool havePose=PositionPoseFrame(i,state,pose);
        npc_paired::Packet pair;pair.epoch=state.epoch;pair.event=x.pairs[i];
        npc_lifecycle::Packet lifecycle;lifecycle.epoch=state.epoch;const auto& receipt=x.lifecycleSource[i];
        if(x.absent[i])lifecycle.event={receipt.actor.path,receipt.actor.id,receipt.revision,receipt.sourceMs};
        if(!n||r.framesCaptured==npc_replay::MaxRecords||!npc_replay::Write(r.file,r.durationMs,data,unsigned(n),havePose?&pose:nullptr,
            !x.absent[i]&&!x.unavailable[i]&&x.havePair[i]?&pair:nullptr,x.absent[i]?&lifecycle:nullptr)){r.error="recording_write_failed";NpcPositionRecordStop();return;}
        ++r.framesCaptured;
    }
}
bool PositionReplayQueuePair(const npc_replay::Record& record,unsigned index){
    auto& r=localReplay;if(record.pair.empty())return true;
    npc_paired::Packet packet;
    if(!npc_paired::Decode(record.pair.data(),record.pair.size(),packet)){r.error="replay_pair_decode_failed";return false;}
    const auto& event=packet.event;const auto& previous=r.lastPair[index];
    if(r.haveLastPair[index]){
        if(npc_paired::SameAction(previous,event)){
            if(event.eventSequence==previous.eventSequence){
                if(event.phase!=previous.phase||event.end!=previous.end){r.error="replay_pair_equivocation";return false;}
                return true; // Repeated source state is not a second lifecycle event.
            }
            if(!np::Newer(event.eventSequence,previous.eventSequence)||uint8_t(event.phase)<uint8_t(previous.phase)){
                r.error="replay_pair_event_order";return false;
            }
            if(event.phase==previous.phase&&event.end==previous.end){
                // Capture sequences also advance for unchanged phase state.
                // Keep one lifecycle event, using a newer genuine source
                // sample only until submission. Never change the revision
                // whose native application/readback is still outstanding.
                for(auto& pending:r.pairQueue)if(!pending.submitted&&npc_paired::SameAction(pending.packet.event,event)&&
                    pending.packet.event.phase==event.phase&&pending.packet.event.end==event.end){pending.packet=packet;break;}
                r.lastPair[index]=event;return true;
            }
        }else if(previous.phase!=npc_paired::Phase::Ended){r.error="replay_pair_missing_end";return false;}
    }
    if(!r.sourceStartMs){r.error="replay_pair_source_clock_missing";return false;}
    // An ended action already present when recording started is a tombstone,
    // not a release to send to a newly constructed native lifetime.
    if(!r.haveLastPair[index]&&event.phase==npc_paired::Phase::Ended){
        if(int32_t(event.sampleTimeMs-r.sourceStartMs)>0){r.error="replay_pair_missing_begin";return false;}
        r.lastPair[index]=event;r.haveLastPair[index]=true;return true;
    }
    if(event.phase==npc_paired::Phase::Ended&&!r.pairStarted[index]){r.error="replay_pair_missing_begin";return false;}
    if(r.pairQueue.size()==64){r.error="replay_pair_queue_overflow";return false;}
    r.pairQueue.push_back({packet,record.at,0,0,false});++r.pairQueued;
    r.lastPair[index]=event;r.haveLastPair[index]=true;
    r.pairStarted[index]=event.phase!=npc_paired::Phase::Ended;
    return true;
}
bool PositionReplayPairs(PositionPeer& peer,uint32_t now,uint32_t elapsed){
    auto& r=localReplay;
    while(!r.pairQueue.empty()){
        auto& pending=r.pairQueue.front();const auto& event=pending.packet.event;
        const auto index=PositionFind(event.path);if(index<0){r.error="replay_pair_actor_changed";return false;}
        npc_paired::Event applied;uint32_t ignored=0;
        if(NpcPairedNativeRead(positionStorage.actors[index],applied,ignored)&&npc_paired::SameAction(applied,event)&&
           applied.eventSequence==event.eventSequence&&applied.phase==event.phase&&applied.end==event.end){
            ++r.pairApplied;r.pairQueue.pop_front();continue;
        }
        if(pending.submitted){
            // The adapter separately enforces a250ms native-dispatch lease.
            // Reciprocal victim attachment may finish after dispatch, so wait
            // up to3s for that readback without sending a fresh receipt time.
            const auto limit=event.phase==npc_paired::Phase::Ended?5000u:3000u;
            if(uint32_t(now-pending.acceptedAt)>limit){r.error="replay_pair_native_application_timeout";return false;}
            return true;
        }
        const auto sourceAge=int32_t(r.sourceStartMs+elapsed-event.sampleTimeMs);
        if(event.phase!=npc_paired::Phase::Ended&&(sourceAge>250||sourceAge< -50)){
            r.error="replay_pair_begin_stale_or_unapplied";return false;
        }
        if(uint32_t(elapsed-pending.at)>5000){r.error="replay_pair_native_application_timeout";return false;}
        // The reliable lifecycle lane is never randomly dropped/duplicated or
        // reordered with the motion lane. A simulated outage delays delivery;
        // a start that cannot still be performed faithfully fails explicitly.
        if(r.faults&&elapsed>=20000&&elapsed<22000){++r.pairFaultDelays;return true;}
        if(pending.nextSend&&int32_t(now-pending.nextSend)<0)return true;
        pending.packet.epoch=peer.epoch;uint8_t bytes[npc_paired::MaxBytes];
        const auto size=npc_paired::Encode(pending.packet,bytes,sizeof(bytes));
        if(!size){r.error="replay_pair_encode_failed";return false;}
        const auto received=positionStorage.stats.received;
        NpcPositionChannelReceive(ReplayHost,bytes,unsigned(size));pending.nextSend=now+100;
        if(positionStorage.stats.received>received){pending.submitted=true;pending.acceptedAt=now;}
        // Do not overwrite an accepted-but-not-yet-consumed native event with
        // its successor in this same Present pass. Readback advances the queue.
        return true;
    }
    return true;
}
bool PositionReplayQueueLifecycle(const npc_replay::Record& record,unsigned index){
    auto& r=localReplay;auto& pending=r.lifecycle[index];
    if(record.lifecycle.empty()){
        if(pending.packet.event.revision){r.error="replay_motion_after_despawn";return false;}
        return true;
    }
    npc_lifecycle::Packet packet;
    if(!npc_lifecycle::Decode(record.lifecycle.data(),record.lifecycle.size(),packet)||packet.kind!=npc_lifecycle::Kind::Despawn||
       !r.sourceStartMs||int32_t(packet.event.sourceMs-r.sourceStartMs)<0||uint32_t(packet.event.sourceMs-r.sourceStartMs)>record.at){
        r.error="replay_lifecycle_source_invalid";return false;
    }
    if(pending.packet.event.revision){
        if(!npc_lifecycle::SameEvent(pending.packet.event,packet.event)){r.error="replay_lifecycle_equivocation";return false;}
        return true;
    }
    if(r.pairStarted[index]){r.error="replay_lifecycle_before_pair_end";return false;}
    pending.packet=packet;pending.at=record.at;++r.lifecycleQueued;return true;
}
bool PositionReplayLifecycles(PositionPeer& peer,uint32_t now,uint32_t elapsed){
    auto& r=localReplay;
    for(unsigned i=0;i<PositionActors;++i){auto& pending=r.lifecycle[i];if(!pending.packet.event.revision||pending.applied)continue;
        pending.packet.epoch=peer.epoch;
        NpcLifecycleNativeSnapshot native;
        if(NpcLifecycleNativeRead(pending.packet.event.path,native)&&PositionLifecycleApplied(native,ReplayHost,pending.packet)){
            pending.applied=true;++r.lifecycleApplied;continue;
        }
        if(native.failed){r.error="replay_lifecycle_native_failed";return false;}
        if(uint32_t(elapsed-pending.at)>5000){r.error="replay_lifecycle_native_application_timeout";return false;}
        if(pending.submitted)continue; // Never refresh the native application lease.
        bool pairPending=false;for(const auto& pair:r.pairQueue)pairPending|=np::SamePath(pair.packet.event.path,pending.packet.event.path);
        if(pairPending)continue;
        if(r.faults&&elapsed>=20000&&elapsed<22000)continue;
        uint8_t bytes[npc_lifecycle::MaxBytes];const auto size=npc_lifecycle::Encode(pending.packet,bytes,sizeof(bytes));
        if(!size){r.error="replay_lifecycle_encode_failed";return false;}
        const auto received=positionStorage.stats.received;
        NpcPositionChannelReceive(ReplayHost,bytes,unsigned(size));
        if(positionStorage.stats.received>received){pending.submitted=true;pending.acceptedAt=now;}
    }
    return true;
}
void PositionReplayRows(uint32_t now){
    auto& r=localReplay;if(!r.replaying)return;
    const auto elapsed=uint32_t(now-r.started);auto* peer=PositionFindPeer(ReplayHost);
    if(peer&&peer->bound){
        // After a hitch apply only the latest due packet for each authored actor,
        // not a burst of old motion promoted to fresh input at delivery time.
        np::State latest[PositionActors];const npc_replay::Record* poseRecords[PositionActors]{};uint32_t sampleAt[PositionActors]{};bool have[PositionActors]{};
        while(r.cursor<r.records.size()&&r.records[r.cursor].at<=elapsed){
            np::State s;const auto& record=r.records[r.cursor++];++r.framesDecoded;
            if(!np::Decode(false,record.bytes.data(),record.bytes.size(),s)){r.error="replay_decode_failed";NpcPositionReplayStop();return;}
            const int index=PositionFind(s.path);
            if(index<0){r.error="replay_actor_changed";NpcPositionReplayStop();return;}
            if(!PositionReplayQueuePair(record,unsigned(index))){NpcPositionReplayStop();return;}
            if(!PositionReplayQueueLifecycle(record,unsigned(index))){NpcPositionReplayStop();return;}
            if(!record.lifecycle.empty()){
                ++r.lifecycleFrames;
                // A real ordered removal supersedes earlier movement in this
                // delivery batch; count it separately and still require the
                // native despawn/absence receipt before terminal acceptance.
                r.framesRetired+=have[index];have[index]=false;poseRecords[index]=nullptr;continue;
            }
            r.framesCoalesced+=have[index];
            latest[index]=s;sampleAt[index]=record.at;have[index]=true;
            // A newer movement row need not contain another evaluated pose.
            // Preserve the newest actual pose independently within this batch.
            if(!record.pose.empty())poseRecords[index]=&record;
        }
        for(unsigned i=0;i<PositionActors;++i)if(have[i]){
            if(elapsed-sampleAt[i]>250){++r.framesExpired;continue;}
            if(r.lifecycle[i].packet.event.revision){++r.framesRetired;continue;}
            const auto sourceAge=int64_t(int32_t(r.sourceStartMs+elapsed-latest[i].sampleTimeMs));
            if(sourceAge< -50||sourceAge>250){++r.framesExpired;continue;}
            latest[i].epoch=peer->epoch;uint8_t bytes[np::MaxBytes];const auto n=np::Encode(false,latest[i],bytes,sizeof(bytes));
            const bool outage=r.faults&&elapsed>=20000&&elapsed<22000;
            // Explicit local-only fault ingress; every delivered byte still uses
            // the authenticated production decoder/sequence/epoch consumer.
            if(outage||(r.faults&&(sampleAt[i]/50)%10==0)){
                ++r.faultDropped;r.outageFrames+=outage;continue;
            }
            const auto received=positionStorage.stats.received;
            if(n)NpcPositionChannelReceive(ReplayHost,bytes,unsigned(n));
            r.framesAccepted+=positionStorage.stats.received>received;
            r.framesRefused+=positionStorage.stats.received==received;
            if(poseRecords[i]&&elapsed-poseRecords[i]->at<=250){
                npc_snapshot::Frame frame;const auto& recorded=poseRecords[i]->pose;
                if(!npc_snapshot::Decode(recorded.data(),recorded.size(),frame)){r.error="replay_pose_decode_failed";NpcPositionReplayStop();return;}
                // Never relabel an old incarnation or refresh its source time
                // merely because newer movement was delivered after a hitch.
                const auto sourceAge=int64_t(int32_t(r.sourceStartMs+elapsed-uint32_t(frame.hostTick)));
                if(frame.binding.incarnation==latest[i].incarnation&&frame.hostTick<=UINT32_MAX&&
                   sourceAge>=-50&&sourceAge<=250&&
                   std::llabs(int64_t(int32_t(uint32_t(frame.hostTick)-latest[i].sampleTimeMs)))<=250){
                    frame.binding=npc_pose_wire::Binding(latest[i],frame.binding.rigKey,frame.binding.templateKey);
                    PositionEmitPose(peer->epoch,frame,positionStorage.actors[i],0,[&](const uint8_t* packet,unsigned size){
                        NpcPositionChannelReceive(ReplayHost,packet,size);return true;});
                }
            }
            if(r.faults&&n&&(sampleAt[i]/50)%7==0){NpcPositionChannelReceive(ReplayHost,bytes,unsigned(n));++r.faultDuplicates;}
            if(r.faults&&r.havePrevious[i]&&(sampleAt[i]/50)%13==0){
                auto old=r.previous[i];old.epoch=peer->epoch;uint8_t oldBytes[np::MaxBytes];
                const auto oldSize=np::Encode(false,old,oldBytes,sizeof(oldBytes));
                if(oldSize){NpcPositionChannelReceive(ReplayHost,oldBytes,unsigned(oldSize));++r.faultOldPackets;}
            }
            r.previous[i]=latest[i];r.havePrevious[i]=true;
        }
        if(!PositionReplayPairs(*peer,now,elapsed)){NpcPositionReplayStop();return;}
        if(!PositionReplayLifecycles(*peer,now,elapsed)){NpcPositionReplayStop();return;}
    }
    if(elapsed>r.durationMs+500){
        if(r.lifecycleApplied!=r.lifecycleQueued&&elapsed<=r.durationMs+5000)return;
        if(r.lifecycleApplied!=r.lifecycleQueued)r.error="replay_lifecycle_native_application_timeout";
        if(!r.pairQueue.empty()&&elapsed<=r.durationMs+5000)return;
        if(!r.pairQueue.empty())r.error="replay_pair_native_application_timeout";
        for(bool started:r.pairStarted)if(started)r.error="replay_pair_lifecycle_unfinished";
        NpcPositionReplayStop();
    }
}
void PositionMetrics(uint32_t now){
    auto& x=positionStorage;auto& s=x.stats;s.peers=s.boundPeers=s.matched=s.drifting=s.stale=0;s.maxDistance=s.rmsDistance=s.maxRootPhysicsError=0;
    double squared=0;
    for(const auto& p:x.peers)if(p.id){++s.peers;if(p.bound)++s.boundPeers;
        for(unsigned i=0;i<x.count;++i){const auto& a=x.actors[i];np::State remote;np::Drift d;
            if(x.absent[i]||x.unavailable[i])continue;
            if(!p.bound||!p.receiver.Read(a.path,now,remote)){++s.stale;continue;}
            if(!np::Measure(remote,a.root,a.physics,d))continue;
            ++s.matched;s.drifting+=d.distance>0.5f;s.maxDistance=(std::max)(s.maxDistance,d.distance);
            s.maxRootPhysicsError=(std::max)(s.maxRootPhysicsError,d.rootPhysicsError);squared+=double(d.distance)*d.distance;
        }
    }
    if(s.matched)s.rmsDistance=float(std::sqrt(squared/s.matched));
    if(s.failed){ /* Preserve the component's first concrete failure. */ }
    else if(!s.enabled)s.state="disabled";
    else if(!s.generation)s.state="waiting_for_level";
    else if(x.scopeChecked&&!x.scopeVerified)s.state="unsupported_binary_or_archive";
    else if(!s.scopeReady)s.state="waiting_for_verified_npcs";
    else if(!s.host)s.state="waiting_for_lobby_host";
    else if(!s.peers)s.state="waiting_for_peer";
    else if(!s.boundPeers)s.state="waiting_for_handshake";
    else if(!s.matched)s.state="waiting_for_fresh_positions";
    else s.state=s.drifting?"drift_detected":"positions_within_threshold";
}
void PositionBindingFailureJson(std::ostream& o){
    const auto& f=localReplay.bindingFailure;
    const auto actor=[&](const NpcPositionActor& a){
        o<<"{\"id\":"<<a.id<<",\"generation\":"<<a.generation<<",\"body\":"<<a.body
         <<",\"entry\":"<<a.entry<<",\"physical\":"<<a.physical<<",\"health\":"<<a.health<<",\"path\":[";
        for(unsigned i=0;i<a.path.count;++i){if(i)o<<',';o<<a.path.ids[i];}o<<"]}";
    };
    o<<"{\"retained\":"<<(f.retained?"true":"false")<<",\"atMs\":"<<f.atMs
     <<",\"previousCount\":"<<f.previousCount<<",\"currentCount\":"<<f.currentCount<<",\"index\":"<<f.index
     <<",\"kind\":\""<<f.kind<<"\",\"observed\":"<<(f.observed?"true":"false")<<",\"expected\":";
    actor(f.expected);o<<",\"actual\":";actor(f.actual);
    o<<",\"sourceLifecycle\":{\"observed\":"<<(f.source.observed?"true":"false")<<",\"pending\":"<<(f.source.pending?"true":"false")
     <<",\"completed\":"<<(f.source.completed?"true":"false")<<",\"failed\":"<<(f.source.failed?"true":"false")
     <<",\"reason\":\""<<f.source.reason<<"\",\"revision\":"<<f.source.revision<<",\"beganMs\":"<<f.source.beganMs
     <<",\"sourceMs\":"<<f.source.sourceMs<<",\"despawnReturned\":"<<(f.source.despawnReturned?"true":"false")
     <<",\"releaseReturned\":"<<(f.source.releaseReturned?"true":"false")<<",\"bodyReturned\":"<<(f.source.bodyReturned?"true":"false")
     <<",\"exerciseRequested\":"<<(f.source.exerciseRequested?"true":"false")<<",\"exerciseQueued\":"<<(f.source.exerciseQueued?"true":"false")
     <<",\"pinCalled\":"<<(f.source.pinCalled?"true":"false")<<",\"pinReturned\":"<<(f.source.pinReturned?"true":"false")<<",\"referencesReleased\":"<<(f.source.referencesReleased?"true":"false")
     <<"},\"receiverLifecycle\":{\"pending\":"<<(f.receiver.pending?"true":"false")<<",\"failed\":"<<(f.receiver.failed?"true":"false")
     <<",\"reason\":\""<<f.receiver.reason<<"\",\"revision\":"<<f.receiver.requestedRevision<<",\"appliedRevision\":"<<f.receiver.appliedRevision
     <<",\"nativeQueued\":"<<(f.receiver.nativeQueued?"true":"false")<<",\"despawnReturned\":"<<(f.receiver.despawnReturned?"true":"false")
     <<",\"pinCalled\":"<<(f.receiver.pinCalled?"true":"false")<<",\"pinReturned\":"<<(f.receiver.pinReturned?"true":"false")<<",\"referencesReleased\":"<<(f.receiver.referencesReleased?"true":"false")
     <<",\"releaseReturned\":"<<(f.receiver.releaseReturned?"true":"false")<<",\"bodyReturned\":"<<(f.receiver.bodyReturned?"true":"false")<<"}}";
}
void PositionRefreshLifecycleSnapshots(){
    auto& x=positionStorage;
    for(unsigned i=0;i<x.count;++i){
        NpcLifecycleSourceReceipt source;
        if(NpcLifecycleNativeSourceRead(x.actors[i],source)&&PositionSameBinding(source.actor,x.actors[i])&&
           (!source.completed||source.failed||x.absent[i]))x.lifecycleSource[i]=source;
        NpcLifecycleNativeSnapshot native;
        if(NpcLifecycleNativeRead(x.actors[i].path,native)&&PositionSameBinding(native.actor,x.actors[i])&&
           (!native.absent||native.failed||x.absent[i]))x.lifecycleNative[i]=native;
    }
}
void PositionLifecycleJson(std::ostream& o,unsigned index){
    const auto& x=positionStorage;const auto& actor=x.actors[index];
    // Serialize an already observed channel snapshot. Polling native completion
    // here could advance absence after the roster and publication clock were set.
    const auto& source=x.lifecycleSource[index];const auto& native=x.lifecycleNative[index];
    auto identity=[&](const NpcPositionActor& a){o<<",\"id\":"<<a.id<<",\"generation\":"<<a.generation<<",\"body\":"<<a.body
        <<",\"entry\":"<<a.entry<<",\"physical\":"<<a.physical;};
    o<<"{\"source\":{\"observed\":"<<(source.observed?"true":"false")<<",\"pending\":"<<(source.pending?"true":"false")
     <<",\"completed\":"<<(source.completed?"true":"false")<<",\"failed\":"<<(source.failed?"true":"false")
     <<",\"revision\":"<<source.revision<<",\"sourceMs\":"<<source.sourceMs<<",\"beganMs\":"<<source.beganMs
     <<",\"exerciseRequested\":"<<(source.exerciseRequested?"true":"false")<<",\"exerciseQueued\":"<<(source.exerciseQueued?"true":"false")
     <<",\"exerciseAt\":"<<source.exerciseAt<<",\"exerciseQueuedAt\":"<<source.exerciseQueuedAt
     <<",\"pinCalled\":"<<(source.pinCalled?"true":"false")<<",\"pinReturned\":"<<(source.pinReturned?"true":"false")<<",\"referencesReleased\":"<<(source.referencesReleased?"true":"false")
     <<",\"despawnReturned\":"<<(source.despawnReturned?"true":"false")<<",\"releaseReturned\":"<<(source.releaseReturned?"true":"false")
     <<",\"bodyReturned\":"<<(source.bodyReturned?"true":"false");identity(source.actor);
    o<<",\"reason\":\""<<source.reason<<"\"},\"receiver\":{\"enrolled\":"<<(native.enrolled?"true":"false")
     <<",\"pending\":"<<(native.pending?"true":"false")<<",\"failed\":"<<(native.failed?"true":"false")<<",\"absent\":"<<(native.absent?"true":"false")
     <<",\"authority\":"<<native.authority<<",\"self\":"<<native.self<<",\"epoch\":["<<native.epoch.hostNonce<<','<<native.epoch.clientNonce<<','
     <<native.epoch.hostGeneration<<','<<native.epoch.clientGeneration<<"],\"incarnation\":"<<native.incarnation
     <<",\"requestedRevision\":"<<native.requestedRevision<<",\"appliedRevision\":"<<native.appliedRevision<<",\"sourceMs\":"<<native.sourceMs
     <<",\"nativeQueued\":"<<(native.nativeQueued?"true":"false")<<",\"despawnReturned\":"<<(native.despawnReturned?"true":"false")
     <<",\"pinCalled\":"<<(native.pinCalled?"true":"false")<<",\"pinReturned\":"<<(native.pinReturned?"true":"false")<<",\"referencesReleased\":"<<(native.referencesReleased?"true":"false")
     <<",\"releaseReturned\":"<<(native.releaseReturned?"true":"false")<<",\"bodyReturned\":"<<(native.bodyReturned?"true":"false")
     <<",\"queueCalls\":"<<native.queueCalls<<",\"startedAt\":"<<native.startedAt<<",\"queuedAt\":"<<native.queuedAt<<",\"returnedAt\":"<<native.returnedAt;
    identity(native.actor);o<<",\"reason\":\""<<native.reason<<"\"}}";
}
void PositionPublish(uint32_t now){
    auto& x=positionStorage;if(int32_t(now-x.nextReport)<0)return;x.nextReport=now+1000;
    // aimp-agent\npc-sync.json is for the twin harness and developers only
    // (Config::agentFiles). It ran every second in every process, offline
    // included: 35-80 KB through ostringstream while holding the pose lock and
    // the engine's CATHODE section (spawn rows), then a write-through rename.
    if(!Config::Get().agentFiles)return;
    const auto& s=x.stats;std::ostringstream o;o<<std::setprecision(8);
    o<<"{\"schema\":1,\"pid\":"<<GetCurrentProcessId()<<",\"version\":\""<<AIMP_VERSION_STRING<<"\",\"nonce\":\""<<x.nonce<<"\",\"headingVerified\":false,\"latencyCompensated\":false,\"tickMs\":"<<now<<",\"generation\":"<<s.generation<<",\"self\":\""<<s.self<<"\",\"host\":\""<<s.host
     <<"\",\"state\":\""<<s.state<<"\",\"enabled\":"<<(s.enabled?"true":"false")<<",\"scopeReady\":"<<(s.scopeReady?"true":"false")
     <<",\"correctionAvailable\":"<<(NpcReplicaNativeRead().correctionAvailable?"true":"false")<<",\"corrected\":"<<NpcReplicaNativeRead().corrected<<",\"nativeQueued\":"<<s.nativeQueued<<",\"nativeRefused\":"<<s.nativeRefused<<",\"nativeRefusals\":{\"lifecycle\":"<<s.refusedLifecycle<<",\"health\":"<<s.refusedHealth<<",\"replica\":"<<s.refusedReplica<<'}'<<",\"native\":"<<NpcReplicaNativeJson()
     <<",\"pose\":"<<NpcPoseJson()<<",\"poseSources\":"<<s.poseSources<<",\"poseSent\":"<<s.poseSent<<",\"poseReceived\":"<<s.poseReceived
     <<",\"poseQueued\":"<<s.poseQueued<<",\"poseRejected\":"<<s.poseRejected
     <<",\"poseWire\":{\"format\":\"ANP2\",\"rateScaled\":"<<(Config::Get().npcPoseRate?"true":"false")<<",\"bytesSent\":"<<s.poseBytes
     <<",\"bytesReceived\":"<<s.poseBytesReceived<<",\"lastBytes\":"<<s.poseLastBytes<<",\"skipped\":"<<s.poseSkipped
     <<",\"unencodable\":"<<s.poseUnencodable<<",\"degraded\":"<<s.poseDegraded<<",\"noRig\":"<<s.poseNoRig<<",\"periodsMs\":[";
    for(unsigned i=0;i<x.count;++i)o<<(i?",":"")<<x.poses[i].promisedMs;
    o<<"]}"
     <<",\"paired\":"<<NpcPairedNativeJson()
     <<",\"replay\":{\"mode\":\""<<(localReplay.recording?"recording":localReplay.replaying?"replaying":localReplay.prepared?"prepared":"idle")
     <<"\",\"framesCaptured\":"<<localReplay.framesCaptured<<",\"framesDecoded\":"<<localReplay.framesDecoded<<",\"framesAccepted\":"<<localReplay.framesAccepted
     <<",\"framesCoalesced\":"<<localReplay.framesCoalesced<<",\"framesRetired\":"<<localReplay.framesRetired
     <<",\"framesExpired\":"<<localReplay.framesExpired<<",\"framesRefused\":"<<localReplay.framesRefused<<",\"lifecycleFrames\":"<<localReplay.lifecycleFrames
     <<",\"elapsedMs\":"<<((localReplay.recording||localReplay.replaying)?uint32_t(now-localReplay.started):localReplay.durationMs)
     <<",\"faultProfile\":\""<<(localReplay.faults?"loss_duplicate_order_outage":"none")<<"\",\"faultDropped\":"<<localReplay.faultDropped
     <<",\"faultDuplicates\":"<<localReplay.faultDuplicates<<",\"faultOldPackets\":"<<localReplay.faultOldPackets<<",\"outageFrames\":"<<localReplay.outageFrames
     <<",\"pairEventsQueued\":"<<localReplay.pairQueued<<",\"pairEventsApplied\":"<<localReplay.pairApplied<<",\"pairPending\":"<<localReplay.pairQueue.size()<<",\"pairFaultDelays\":"<<localReplay.pairFaultDelays
     <<",\"lifecycleQueued\":"<<localReplay.lifecycleQueued<<",\"lifecycleApplied\":"<<localReplay.lifecycleApplied
     <<",\"lifecyclePending\":"<<(localReplay.lifecycleQueued-localReplay.lifecycleApplied)
     <<",\"durationMs\":"<<localReplay.durationMs<<",\"error\":\""<<localReplay.error<<"\",\"bindingFailure\":";
    PositionBindingFailureJson(o);
    o<<"},\"thresholdMetres\":0.5,\"freshnessMs\":500,\"sampleRateHz\":20"
     <<",\"localActors\":"<<s.localActors<<",\"trackedActors\":"<<x.count<<",\"lifecycleQuiescent\":"<<(NpcLifecycleNativeQuiescent()?"true":"false")
     <<",\"peers\":"<<s.peers<<",\"boundPeers\":"<<s.boundPeers<<",\"sent\":"<<s.sent<<",\"received\":"<<s.received
     <<",\"rejected\":"<<s.rejected<<",\"unknownActors\":"<<s.unknownActors<<",\"untrackedActors\":"<<s.untrackedActors
     <<",\"lifecycleGivenUp\":"<<s.lifecycleGivenUp<<",\"healthGivenUp\":"<<s.healthGivenUp<<",\"pairedRetired\":"<<s.pairedRetired<<",\"pairedJournalSent\":"<<s.pairedJournalSent<<",\"pairedEndOnlySent\":"<<s.pairedEndOnlySent<<",\"pairedEndOnlySuppressed\":"<<s.pairedEndOnlySuppressed<<",\"rosterRevision\":"<<s.rosterRevision<<",\"rosterCount\":"<<s.rosterCount
     <<",\"hostRosterCount\":"<<s.hostRosterCount<<",\"awaitingLocal\":"<<s.awaitingLocal<<",\"localOnly\":"<<s.localOnly<<",\"replicas\":"<<s.replicas
     <<",\"hostAlienSpawn\":{\"enabled\":"<<(Config::Get().spawnAlien?"true":"false")<<",\"delayS\":"<<Config::Get().spawnAlienDelayS
     <<",\"requested\":"<<(hostAlienSpawn.requested?"true":"false")<<",\"state\":\""<<hostAlienSpawn.state<<"\""
     <<",\"entry\":\""<<Config::Get().spawnAlienEntry<<"\",\"clearM\":"<<Config::Get().spawnAlienClearM
     <<",\"clear\":["<<hostAlienSpawn.clear[0]<<','<<hostAlienSpawn.clear[1]<<"],\"held\":"<<(hostAlienSpawn.held?"true":"false")
     <<",\"released\":"<<(hostAlienSpawn.released?"true":"false")<<",\"timedOut\":"<<(hostAlienSpawn.timedOut?"true":"false")
     <<",\"heldAfterMs\":"<<(hostAlienSpawn.heldAt&&hostAlienSpawn.requestedAt?int64_t(uint32_t(hostAlienSpawn.heldAt-hostAlienSpawn.requestedAt)):-1)
     <<",\"releasedAfterMs\":"<<(hostAlienSpawn.releasedAt&&hostAlienSpawn.requestedAt?int64_t(uint32_t(hostAlienSpawn.releasedAt-hostAlienSpawn.requestedAt)):-1)
     <<",\"replicaError\":"<<hostAlienSpawn.replicaError<<"}"
     <<",\"passiveReplicas\":"<<(NpcOwnershipPassiveEnabled()?"true":"false")<<",\"spawn\":"<<NpcLifecycleNativeSpawnJson()<<",\"hostRoster\":[";
    if(const auto* hostPeer=PositionFindPeer(s.host);hostPeer&&hostPeer->haveRoster&&s.self!=s.host)
        for(unsigned k=0;k<hostPeer->hostRoster.count;++k){const auto& e=hostPeer->hostRoster.entries[k];if(k)o<<',';
            o<<"{\"pair\":\""<<std::hex<<std::uppercase<<std::setw(8)<<std::setfill('0')<<e.leaf<<':'<<std::setw(8)<<e.parent<<std::dec
             <<"\",\"incarnation\":"<<e.incarnation<<",\"kind\":"<<e.kind<<'}';}
    o<<"],\"takeover\":{\"forces\":"<<x.takeoverForces<<",\"rebuilds\":"<<x.takeoverRebuilds<<",\"bound\":"<<x.takeoverBound<<'}';
    {const auto gate=NpcReplicaGateRead();o<<",\"gate\":{\"early\":"<<gate.early<<",\"ended\":"<<gate.ended<<",\"denied\":"<<gate.denied<<'}';}
    o<<",\"unseen\":{\"watching\":"<<(npc_unseen_gate::watching.load()?"true":"false")<<",\"refused\":"<<npc_unseen_gate::refused.load()<<"}";
    o<<",\"deaths\":"<<NpcDeathFallJson()<<",\"runSpeed\":"<<npc_kind::DriveOf(3).maxSpeed;
    o<<",\"matched\":"<<s.matched<<",\"drifting\":"<<s.drifting<<",\"stale\":"<<s.stale
     <<",\"maxDistance\":"<<s.maxDistance<<",\"rmsDistance\":"<<s.rmsDistance<<",\"maxRootPhysicsError\":"<<s.maxRootPhysicsError<<",\"actors\":[";
    const auto health=NativeHealthSyncRead();
    for(unsigned i=0;i<x.count;++i){const auto& a=x.actors[i];if(i)o<<',';
        o<<"{\"path\":\"";for(unsigned j=0;j<a.path.count;++j){if(j)o<<'/';o<<std::hex<<std::uppercase<<std::setw(8)<<std::setfill('0')<<a.path.ids[j];}o<<std::dec;
        const auto held=NpcOwnershipBodyRead(!x.absent[i]&&!x.unavailable[i]?a.body:0);
        o<<"\",\"kind\":"<<a.kind<<",\"species\":\""<<npc_kind::Name(a.kind)<<"\",\"pair\":\""<<std::hex<<std::uppercase<<std::setw(8)<<std::setfill('0')<<a.leaf
         <<':'<<std::setw(8)<<a.parent<<std::dec<<"\",\"remote\":"<<(x.remote[i]?"true":"false")
         <<",\"passive\":{\"held\":"<<(held.held?"true":"false")<<",\"flag\":"<<held.flag<<",\"executorRuns\":"<<held.heldExecutorRuns<<",\"heldMs\":"<<held.heldMs<<'}';
        o<<",\"shown\":"<<(x.sight[i].shown?"true":"false")<<",\"hostLife\":"<<x.bodyLife[i]<<",\"present\":"<<(!x.absent[i]&&!x.unavailable[i]?"true":"false")
         <<",\"removalPending\":"<<(x.unavailable[i]?"true":"false")<<",\"lifecycle\":";PositionLifecycleJson(o,i);
        o<<",\"localId\":"<<a.id<<",\"health\":"<<a.health<<",\"paired\":"<<(a.paired?"true":"false")<<",\"root\":["<<a.root[0]<<','<<a.root[1]<<','<<a.root[2]
         <<"],\"physics\":["<<a.physics[0]<<','<<a.physics[1]<<','<<a.physics[2]<<"],\"healthSync\":{";
        bool foundHealth=false;for(const auto& h:health.rows)if(h.active&&np::SamePath(h.path,a.path)){
            foundHealth=true;o<<"\"active\":true,\"revision\":"<<h.revision<<",\"appliedRevision\":"<<h.appliedRevision<<",\"desired\":"<<h.desired<<",\"current\":"<<h.current
                <<",\"maximum\":"<<h.maximum<<",\"applications\":"<<h.applications<<",\"excluded\":"<<h.excluded<<",\"pending\":"<<(h.pending?"true":"false")
                <<",\"failed\":"<<(h.failed?"true":"false")<<",\"deathRequested\":"<<(h.deathRequested?"true":"false")<<",\"reason\":\""<<h.reason<<'"';break;
        }if(!foundHealth)o<<"\"active\":false";
        o<<"},\"peers\":[";
        bool first=true;for(const auto& p:x.peers)if(p.id){if(!first)o<<',';first=false;np::State remote;uint32_t received=0;np::Drift d;
            const bool fresh=!x.absent[i]&&!x.unavailable[i]&&p.bound&&p.receiver.Read(a.path,now,remote,&received)&&np::Measure(remote,a.root,a.physics,d);
            o<<"{\"peer\":\""<<p.id<<"\",\"fresh\":"<<(fresh?"true":"false");
            if(fresh)o<<",\"receiptAgeMs\":"<<uint32_t(now-received)<<",\"remoteIncarnation\":"<<remote.incarnation<<",\"remoteHealth\":"<<remote.health
                <<",\"remotePaired\":"<<(remote.paired?"true":"false")<<",\"distance\":"<<d.distance<<",\"horizontal\":"<<d.horizontal<<",\"vertical\":"<<d.vertical
                <<",\"rootPhysicsError\":"<<d.rootPhysicsError<<",\"remoteRoot\":["<<remote.root[0]<<','<<remote.root[1]<<','<<remote.root[2]<<']';
            o<<'}';
        }const auto& f=x.follow[i];
        o<<"],\"motion\":{\"speed\":"<<x.speed[i].now<<",\"recent\":"<<x.speed[i].recent<<",\"fastest\":"<<f.fastest<<",\"jumps\":"<<f.jumps<<",\"jumped\":"<<f.jumped<<",\"longest\":"<<f.longest
         <<",\"ticks\":"<<f.ticks<<",\"runTicks\":"<<f.runTicks<<",\"runFar\":"<<f.runFar<<",\"walkTicks\":"<<f.walkTicks<<",\"walkFar\":"<<f.walkFar<<"}}";
    }o<<"]}\n";
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);const auto dest=dir+"\\npc-sync.json",temp=dest+".tmp";
    {std::ofstream file(temp,std::ios::binary|std::ios::trunc);if(!file)return;file<<o.str();if(!file)return;}
    MoveFileExA(temp.c_str(),dest.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH);
}
}
void NpcPositionChannelReset(){
    if(localReplay.recording){localReplay.error="recording_channel_reset";NpcPositionRecordStop();}
    if(localReplay.replaying||localReplay.prepared){localReplay.error="replay_channel_reset";NpcPositionReplayStop();}
    NpcLifecycleNativeResetReplica();NpcLifecycleNativeResetSource();NpcLifecycleNativeResetSpawns();
    NpcPairedNativeClearAndroid();NpcPoseReset();NativeHealthSyncResetAndroid();NpcReplicaNativeReset();positionStorage={};npc_unseen_gate::Stop();
}
void NpcPositionChannelRemove(uint64_t id){if(auto* p=PositionFindPeer(id)){if(id==positionStorage.stats.host){NpcLifecycleNativeResetReplica();NpcPairedNativeClearAndroid();NpcPoseReset();NativeHealthSyncResetAndroid();NpcReplicaNativeReset();}*p={};}}
const char* NpcPositionChannelEnable(bool enabled){NpcPositionChannelReset();positionStorage.stats.enabled=enabled;return enabled?"armed":"stopped";}
NpcPositionChannelSnapshot NpcPositionChannelRead(){return positionStorage.stats;}
unsigned NpcPositionChannelBodies(NpcTraceBody* out,unsigned capacity){
    const auto& x=positionStorage;unsigned n=0;
    for(unsigned i=0;i<x.count&&n<capacity;++i)if(!x.absent[i]&&!x.unavailable[i]&&x.actors[i].health&&x.actors[i].body)out[n++]={x.actors[i].leaf,x.actors[i].parent,x.actors[i].body};
    return n;
}
void NpcPositionChannelFail(const char* reason){if(positionStorage.stats.enabled&&!positionStorage.stats.failed)PositionAbort(reason);}
bool NpcPositionChannelAbortsPending(){for(const auto& pending:positionStorage.aborts)if(pending.peer)return true;return false;}
bool NpcPositionChannelSourceIncarnation(const NpcPositionActor& actor,uint32_t& incarnation){
    incarnation=0;const auto& x=positionStorage;const auto& s=x.stats;
    if(!s.enabled||s.failed||!s.self||s.host!=s.self)return false;
    const int index=PositionFind(actor.path);
    if(index<0||x.absent[index]||x.unavailable[index]||!PositionSameBinding(x.actors[index],actor))return false;
    incarnation=actor.id;return incarnation!=0;   // PositionState: State.incarnation = the host actor's id
}
bool NpcPositionChannelReplica(const entity_path::Path& path,NpcPositionActor& actor,uint32_t& incarnation){
    actor={};incarnation=0;auto& x=positionStorage;const auto& s=x.stats;
    if(!s.enabled||s.failed||!s.host||!s.self||s.host==s.self)return false;
    const int index=PositionFind(path);
    if(index<0||!x.remote[index]||x.absent[index]||x.unavailable[index])return false;
    auto* p=PositionFindPeer(s.host);np::State state;
    if(!p||!p->bound||!p->receiver.Read(path,PositionNow(),state)||!state.incarnation)return false;
    actor=x.actors[index];incarnation=state.incarnation;return true;
}
// How long an admission waits for actors that will not become ready. Each way that happens is its own bug to fix, but none
// of them is worth the whole session: after this the friend comes in, the straggler stays held and passive, and its own
// channel keeps trying. (HAB_AIRPORT's crowbar_corpse, a cinematic prop without executor or steering that no replica can
// be pinned to, 94 m away, kept the client out of the mission 2 save.)
constexpr uint32_t StragglerWaitMs=8000;
struct StragglerWatch {
    uint64_t host=0;uint32_t generation=0,since=0,last=0;bool told=false;
    // True once the same admission has been waiting on actors alone for StragglerWaitMs.
    bool Spent(uint64_t h,uint32_t g,uint32_t now){
        if(h!=host||g!=generation||!since||uint32_t(now-last)>2000){*this={h,g,now?now:1,now,false};return false;}
        last=now;return uint32_t(now-since)>=StragglerWaitMs;
    }
};
StragglerWatch stragglers;
bool NpcPositionChannelBootstrapReady(uint64_t host,uint32_t generation){
    const auto& x=positionStorage;const auto& s=x.stats;
    // Any number of NPCs of any generic species, 0 included. Host: a fresh
    // native pose capture for every present actor it streams. Client: the
    // host's roster, and every host NPC it also has locally fully bound (a
    // host NPC without a local actor is a lifecycle matter, not admission).
    if(!s.enabled||s.failed||!s.scopeReady||s.host!=host||s.generation!=generation||!s.boundPeers)return false;
    const auto native=NpcReplicaNativeRead();
    if(!native.headingAvailable||!native.movingHeadingAvailable)return false;
    if(s.self==host){unsigned live=0;for(unsigned i=0;i<x.count;++i)live+=!x.absent[i]&&!x.unavailable[i];
        if(!x.roster.revision)return false;
        if(s.poseSources==live)return true;
        const bool spent=stragglers.Spent(host,generation,PositionNow());
        if(spent&&!stragglers.told){stragglers.told=true;
            AIMP_WARN("npc position: %u of %u actors have no pose after %u ms; admission goes on without them",live-s.poseSources,live,StragglerWaitMs);}
        return spent;}
    const auto* peer=PositionFindPeer(host);if(!peer||!peer->bound||peer->epoch.clientGeneration!=generation||!peer->haveRoster)return false;
    const auto health=NativeHealthSyncRead();
    unsigned waiting=0,ready=0;const NpcPositionActor* straggler=nullptr;
    for(unsigned k=0;k<peer->hostRoster.count;++k){const auto& entry=peer->hostRoster.entries[k];int slot=-1;
        for(unsigned i=0;i<x.count&&slot<0;++i)if(!x.absent[i]&&!x.unavailable[i]&&x.actors[i].leaf==entry.leaf&&x.actors[i].parent==entry.parent)slot=int(i);
        if(slot<0)continue;
        // A body: nothing drives it any more, so no replica ever owns it. The first session between two PCs waited for three of
        // them in a TECH_HUB save (people killed before it was made) until it gave up.
        if(!x.actors[slot].health)continue;
        if(NpcCutsceneActor(x.actors[slot].body))continue;   // its own script drives it here (npc_cutscene_actor.h)
        // near: the actor stands as near its host's point as this world lets it (something in the way, or no floor there yet,
        // tried three times): its drive and health are the host's, only its pose may still wait. One such actor must not
        // keep a friend out (npc_replica_native.cpp).
        const unsigned i=unsigned(slot);const auto& actor=x.actors[i];bool owner=false,outcome=false,near_=false;
        // Another kind under the same path can never become its replica: one such actor waits like any late one and is left behind.
        if(actor.kind!=entry.kind){++waiting;if(!straggler)straggler=&actor;continue;}
        for(const auto& row:native.rows)if(np::SamePath(row.path,actor.path)&&row.id==actor.id&&row.generation==generation)
            {near_=row.active&&row.owned&&(row.landedOffTarget!=0||row.landingRetries>=3);
             owner=near_||(row.active&&row.owned&&row.appliedSamples!=0);}
        for(const auto& row:health.rows)if(np::SamePath(row.path,actor.path)&&row.id==actor.id&&row.generation==generation)
            outcome=row.active&&!row.failed&&row.authority==host&&row.epoch==peer->epoch&&row.appliedRevision!=0;
        const auto& pose=peer->poses[i];
        if(!owner||!outcome||!pose.receiver||!pose.binding.Valid()||
           pose.binding.session!=peer->epoch.hostNonce||pose.binding.load!=peer->epoch.hostGeneration||
           pose.binding.object!=npc_pose_wire::PathKey(actor.path)||pose.binding.templateKey!=npc_kind::PoseTemplate(actor.kind)||
           pose.binding.manifest!=np::Manifest||
           (!near_&&!NpcPoseGameplayReady(actor,pose.binding))){++waiting;if(!straggler)straggler=&actor;}
        else ++ready;
    }
    if(!waiting)return true;
    // Nobody ready at all may be a channel that is still starting: that gets twice as long, but never for ever.
    if(!stragglers.Spent(host,generation,PositionNow()))return false;
    if(!ready&&waiting>1&&uint32_t(PositionNow()-stragglers.since)<2*StragglerWaitMs)return false;
    if(!stragglers.told){stragglers.told=true;
        AIMP_WARN("npc position: %u actor(s) not ready after %u ms (first: id %u kind %u pair %08X); the friend is admitted without them",
            waiting,uint32_t(PositionNow()-stragglers.since),straggler->id,straggler->kind,straggler->path.count>1?straggler->path.ids[straggler->path.count-2]:0);}
    return true;
}
bool NpcPositionChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4)return false;uint32_t magic=0;memcpy(&magic,data,4);
    if(magic!=np::ReadyMagic&&magic!=np::AckMagic&&magic!=np::StateMagic&&magic!=np::FeedbackMagic&&magic!=npc_pose_wire::Magic&&magic!=npc_paired::Magic&&magic!=npc_lifecycle::Magic&&magic!=np::RosterMagic)return false;
    auto& x=positionStorage;auto& s=x.stats;const auto now=PositionNow();auto* p=PositionFindPeer(sender);
    if(!s.enabled||!s.scopeReady||s.generation!=CharacterSpawnGeneration()||!s.host||!p){++s.rejected;return true;}
    const bool host=s.self==s.host;
    if(magic==np::RosterMagic){
        np::Roster roster;
        if(host||sender!=s.host||!p->bound||!np::DecodeRoster(data,size,roster)||!(roster.epoch==p->epoch)||
           (p->haveRoster&&!np::Newer(roster.revision,p->hostRoster.revision)&&roster.revision!=p->hostRoster.revision)){++s.rejected;return true;}
        p->hostRoster=roster;p->haveRoster=true;++s.received;return true;
    }
    if(magic==npc_lifecycle::Magic){
        npc_lifecycle::Packet packet;auto reject=[&](){++s.rejected;return true;};
        if(!p->bound||!npc_lifecycle::Decode(data,size,packet)||packet.epoch!=p->epoch)return reject();
        const int index=PositionFind(packet.event.path);
        if(packet.kind==npc_lifecycle::Kind::Applied){
            if(index<0||!host||!x.absent[index]||!npc_lifecycle::SameEvent(p->lifecycleSent[index],packet.event))return reject();
            p->lifecycleAcknowledged[index]=packet.event.revision;
        }else{
            if(host||sender!=s.host)return reject();
            // Stage protocol acceptance until the already-enrolled native
            // lifetime admits it. A duplicate can acknowledge the same work
            // but cannot renew its native dispatch or retirement deadline.
            auto receiver=p->lifecycle;
            if(index<0||receiver.Accept(sender,packet)==npc_lifecycle::Result::Rejected||
               !NpcLifecycleNativeSubmit(sender,p->epoch,packet.event.path,packet.event.incarnation,packet.event.revision,packet.event.sourceMs)){
                if(!PositionLifeOver(*p,index,packet))return reject();
            }else p->lifecycle=receiver;
        }
        ++s.received;return true;
    }
    if(magic==npc_paired::Magic){
        npc_paired::Packet packet;
        auto reject=[&](){++s.rejected;return true;};
        if(!p->bound||!npc_paired::Decode(data,size,packet)||!(packet.epoch==p->epoch))return reject();
        const auto& event=packet.event;const int index=PositionFind(event.path);if(index<0)return reject();
        if(x.absent[index]||x.unavailable[index])return reject();
        npc_lifecycle::Event terminal;if(p->lifecycle.Read({event.path,event.incarnation},terminal))return reject();
        auto& progress=p->pairs[index];const auto& actor=x.actors[index];
        if(packet.kind==npc_paired::Kind::Abort){
            // Either admitted endpoint can terminate an encounter it cannot
            // safely consume. It cannot acknowledge a mash it did not apply.
            if(host){if(event.incarnation!=actor.id)return reject();}
            else if(sender!=s.host)return reject();
            // Retire this encounter only; the NPC channel stays authoritative.
            ++s.received;++s.pairedRetired;NpcPairedNativeRemove(event.path,event.actionRevision);return true;
        }else if(packet.kind==npc_paired::Kind::Window){
            if(host||sender!=s.host)return reject();
            NpcPairedNativeWindow(actor,p->epoch,event.actionRevision);
        }else if(packet.kind==npc_paired::Kind::State){
            np::State movement;if(host||sender!=s.host||!p->receiver.Read(actor.path,now,movement)||movement.incarnation!=event.incarnation)return reject();
            npc_paired::Event current;uint32_t ignored=0;
            const bool same=NpcPairedNativeRead(actor,current,ignored)&&npc_paired::SameAction(current,event);
            // The host repeats the state of a grab until it is answered, stamped anew each time. More room for a Joe's than for the others, as its grab may be
            // joined late (npc_paired_native.cpp HeardMs); one that is over is kept out by its number and sequence.
            const int64_t oldest=actor.kind==npc_kind::Android||actor.kind==npc_kind::HeavyAndroid?20000:1000;
            if(!same&&event.phase!=npc_paired::Phase::Ended&&std::llabs(int64_t(int32_t(event.sampleTimeMs-movement.sampleTimeMs)))>oldest)return reject();
            if(!NpcPairedNativeSubmit(actor,p->epoch,event,now))return reject();
        }else if(packet.kind==npc_paired::Kind::Applied){
            if(!host||!npc_paired::SameAction(progress.sent,event)||npc_position::Newer(event.eventSequence,progress.sent.eventSequence))return reject();
            if(!progress.acknowledged||np::Newer(event.eventSequence,progress.acknowledged))progress.acknowledged=event.eventSequence;
            if(event.phase!=npc_paired::Phase::Ended)NpcPairedNativeShown(event.path,event.actionRevision);
        }else if(packet.kind==npc_paired::Kind::Mash){
            // A reply still owed to an earlier encounter can never be answered:
            // its native pair (and press queue) ended with it. The current
            // encounter numbers its own presses from 1.
            if(host&&progress.mashPending&&x.havePair[index]&&npc_paired::SameAction(x.pairs[index],event)&&
               progress.pendingMash.event.actionRevision!=event.actionRevision)progress.mashPending=false;
            if(!host||!x.havePair[index]||!npc_paired::SameAction(x.pairs[index],event)||x.pairs[index].phase==npc_paired::Phase::Ended||
               (progress.mashPending&&progress.pendingMash.mashRevision!=packet.mashRevision)||
               !NpcPairedNativeSubmitMash(actor,p->epoch,event.actionRevision,packet.mashRevision,now))return reject();
            progress.pendingMash=packet;progress.mashPending=true;
        }else{
            if(host||sender!=s.host)return reject();
            NpcPairedNativeAckMash(actor,event.actionRevision,packet.mashRevision);
            progress.nextMashSend=now;   // the next press goes out in this frame
        }
        ++s.received;return true;
    }
    if(magic==npc_pose_wire::Magic){
        auto reject=[&](){++s.rejected;++s.poseRejected;return true;};
        npc_pose_wire::Header h;
        if(host||sender!=s.host||!p->bound||!npc_pose_wire::Peek(data,size,h)||h.epochTag!=npc_pose_wire::EpochTag(p->epoch))return reject();
        int index=-1;for(unsigned i=0;i<x.count;++i)if(npc_pose_wire::PathKey(x.actors[i].path)==h.object){if(index>=0)return reject();index=int(i);}
        if(index<0)return reject();
        if(x.absent[index]||x.unavailable[index])return reject();
        np::State movement;
        if(!p->receiver.Read(x.actors[index].path,now,movement)||movement.incarnation!=h.incarnation)return reject();
        npc_lifecycle::Event terminal;if(p->lifecycle.Read({movement.path,movement.incarnation},terminal))return reject();
        auto binding=npc_pose_wire::Binding(movement,h.rig,npc_kind::PoseTemplate(x.actors[index].kind));auto& pose=p->poses[index];
        if(h.templateKey!=binding.templateKey||(pose.receiver&&!(pose.binding==binding)))return reject();
        // Decoded against this client's own actor rig under the host's key: a
        // different local rig is refused here, before any bone is read.
        const auto* rig=PositionPoseRig(x.actors[index],h.rig);if(!rig){++s.poseNoRig;return reject();}
        auto frame=std::make_unique<npc_snapshot::Frame>();
        if(!npc_pose_wire::Decode(p->epoch,*rig,data,size,*frame,h))return reject();
        if(!pose.receiver){pose.receiver=std::make_unique<npc_pose_wire::Receiver>();pose.binding=binding;
            if(!pose.receiver->Begin(sender,binding)){pose={};return reject();}}
        if(pose.receiver->Accept(sender,*frame,h.periodMs,now)==npc_pose_wire::Result::Rejected)return reject();
        ++s.poseReceived;s.poseBytesReceived+=size;
        if(std::llabs(int64_t(int32_t(uint32_t(frame->hostTick)-movement.sampleTimeMs)))>250||
           !NpcPoseSubmit(x.actors[index],*frame,now,h.periodMs))return reject();
        ++s.poseQueued;return true;
    }
    if(magic==np::ReadyMagic||magic==np::AckMagic){
        np::Handshake h;const bool ack=magic==np::AckMagic;
        if(!np::DecodeHandshake(ack,data,size,h)){++s.rejected;return true;}
        if(!ack&&host){
            np::Epoch epoch{x.nonce,h.epoch.clientNonce,s.generation,h.epoch.clientGeneration};
            for(unsigned i=0;i<p->retiredCount;++i)if(p->retired[i]==epoch){++s.rejected;return true;}
            if(!(p->epoch==epoch)){
                if(p->epoch.Valid()){
                    // Keep tombstones for the admitted peer lifetime; refuse
                    // churn beyond the bound rather than accepting old epochs.
                    if(p->retiredCount==64){++s.rejected;return true;}
                    p->retired[p->retiredCount++]=p->epoch;
                }
                p->epoch=epoch;p->receiver.Begin(sender,epoch);p->lifecycle.Bind(sender,epoch,nullptr,0);
                for(auto& pose:p->poses)pose={};for(auto& sent:p->healthSent)sent=false;for(auto& pair:p->pairs)pair={};
                // A newly admitted client gets every actor's next capture at once,
                // whatever cadence the host's stream had reached.
                for(auto& source:x.poses)source.sentOnce=false;
                for(auto& sent:p->lifecycleSent)sent={};for(auto& acknowledged:p->lifecycleAcknowledged)acknowledged=0;for(auto& next:p->lifecycleNextSend)next=now;
            }
            p->bound=true;x.nextRoster=now;
            p->handshakeAt=now;h.epoch=epoch;PositionSendHandshake(sender,true,h);++s.received;return true;
        }
        if(ack&&!host&&sender==s.host&&x.challenge&&h.challenge==x.challenge&&h.epoch.clientNonce==x.nonce&&h.epoch.clientGeneration==s.generation){
            if(!(p->epoch==h.epoch)){p->epoch=h.epoch;p->receiver.Begin(sender,h.epoch);p->lifecycle.Bind(sender,h.epoch,nullptr,0);
                p->hostRoster={};p->haveRoster=false;for(auto& remote:x.remote)remote=false;
                for(auto& next:p->lifecycleNextSend)next=now;for(auto& pose:p->poses)pose={};for(auto& pair:p->pairs)pair={};
                NpcLifecycleNativeResetReplica();
                NpcPairedNativeClearAndroid();NpcPoseReset();NativeHealthSyncResetAndroid();NpcReplicaNativeReset();
                // Re-pin the already verified roster after the new authority
                // revoked every old presentation lifetime.
                NpcPoseObserveRoster(x.actors,x.count,false);
                NpcPairedNativeObserveRoster(x.actors,x.count,false);
            }
            p->bound=true;
            p->handshakeAt=now;x.challenge=0;++s.received;return true;
        }
        ++s.rejected;return true;
    }
    if(!p->bound||(host?magic!=np::FeedbackMagic:(sender!=s.host||magic!=np::StateMagic))){++s.rejected;return true;}
    np::State remote;
    if(!np::Decode(host,data,size,remote)){++s.rejected;return true;}
    if(remote.epoch!=p->epoch){++s.rejected;return true;}
    if(!host)for(auto& w:x.watch)if(w.actor.incarnation==remote.incarnation){
        std::copy(remote.root,remote.root+3,w.root);w.health=remote.health;w.heardAt=now?now:1;break;}
    const int index=PositionFind(remote.path);
    if(index<0){++s.unknownActors;++s.rejected;return true;}
    if(x.absent[index]||x.unavailable[index]){++s.rejected;return true;}
    if(!host){
        npc_lifecycle::Event terminal;
        if(const auto first=Config::Get().debugNpcRefuseFirst;first&&x.actors[index].parent==first){
            static uint32_t body=0;if(!body)body=x.actors[index].id;   // that very body, also while its removal is under way
            if(x.actors[index].id==body){x.refusal[index]="refused by the test";++s.rejected;++s.nativeRefused;++s.refusedLifecycle;return true;}}
        // The body here is what is left of an earlier life of this script pair: no replica can be made of a corpse.
        if(remote.health&&!x.actors[index].health&&x.bodyLife[index]&&x.bodyLife[index]<remote.incarnation)
            NpcLifecycleNativeRemoveLeftover(x.actors[index]);
        if((Config::Get().debugNpcNeverBind&&x.actors[index].parent==Config::Get().debugNpcNeverBind)||
           p->lifecycle.Read({remote.path,remote.incarnation},terminal)||!p->lifecycle.Admits({remote.path,remote.incarnation})||
           !NpcLifecycleNativeEnroll(sender,s.self,remote.epoch,x.actors[index],remote.incarnation)||
           !p->lifecycle.Enroll({remote.path,remote.incarnation})){++s.rejected;++s.nativeRefused;++s.refusedLifecycle;
            x.refusal[index]=p->lifecycle.Read({remote.path,remote.incarnation},terminal)?"the host has ended this life":
                !p->lifecycle.Admits({remote.path,remote.incarnation})?"an older life, or no free entry":NpcLifecycleNativeEnrollRefusal();
            return true;}
        x.refusal[index]=nullptr;
        x.remote[index]=true;x.bodyLife[index]=remote.incarnation;x.givenUp[index]=nullptr;
    }
    if(!p->receiver.Accept(sender,remote,now)){++s.rejected;return true;}
    // Only authoritative host state can command native replicas. Feedback stays
    // diagnostic. The native adapter queues work for its owning engine phase.
    if(!host){if(index>=0){
        if(!NativeHealthSyncSubmit(x.actors[index],sender,remote.epoch,remote.sequence,remote.health)){++s.nativeRefused;++s.refusedHealth;}
        else if(NpcCutsceneActor(x.actors[index].body)){}
        else if(!NpcReplicaNativeSubmit(x.actors[index],remote,now)){++s.nativeRefused;++s.refusedReplica;}
        else ++s.nativeQueued;
    }}
    ++s.received;return true;
}
// Host: an NPC's health and whether it grabs somebody, in one word (0: unreadable). A blow, a death, the start and the end of a grab
// change it; they waited for the next capture, up to 62 ms (a grab was 45 ms late, its end 111).
static uint32_t PositionOutcome(const NpcPositionActor& a){
    uint32_t health=0,action=0,type=0;if(!a.body||!PositionMemory(a.body+0x33C,&health,4)||!PositionMemory(a.body+0x36C,&action,4))return 0;
    if(action&&!PositionMemory(action,&type,4))type=0;
    const auto base=uint32_t(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    return 0x80000000u|(health&0xFFFFu)|(type==base+0xEAE1B8||type==base+0xEAE5D0?0x10000u:0u);
}
constexpr uint32_t kNewsApartMs=25;     // a flamethrower changes a health every frame
static bool PositionNews(uint32_t now){
    const auto& x=positionStorage;if(!Config::Get().npcNewsAtOnce||!x.stats.boundPeers||uint32_t(now-x.capturedAt)<kNewsApartMs)return false;
    for(unsigned i=0;i<x.count;++i)if(!x.absent[i]&&!x.unavailable[i]&&x.seen[i]){const auto o=PositionOutcome(x.actors[i]);if(o&&o!=x.seen[i])return true;}
    return false;
}
void NpcPositionChannelTick(uint64_t host,const uint64_t* admitted,unsigned count){
    auto& x=positionStorage;auto& s=x.stats;const auto now=PositionNow();const auto generation=CharacterSpawnGeneration();
    if(s.generation!=generation){const bool enabled=s.enabled;NpcPositionChannelReset();s.enabled=enabled;s.generation=generation;x.nonce=PositionNonce();x.nextCapture=x.nextHello=x.nextReport=now;}
    const uint64_t replayPeer=ReplayHost;
    if(localReplay.replaying||localReplay.prepared){
        if(count){localReplay.error="real_peer_joined_during_replay";NpcPositionReplayStop();}
        else {host=ReplayHost;admitted=&replayPeer;count=1;}
    }
    s.self=SteamTransport::Get().SelfSteamId();
    // Explicit local replay supplies its own bounded authority. A disabled
    // Steam transport has self=0 and must not erase that local ingress.
    if(!s.self&&!localReplay.replaying&&!localReplay.prepared)host=0;
    if(!s.self&&(localReplay.replaying||localReplay.prepared))s.self=ReplayHost-1;
    if(host!=s.self&&!PositionContains(admitted,count,host))host=0;
    if(s.host!=host){PositionRevoke();x.nonce=PositionNonce();s.host=host;}
    // Membership revocation happens every frame, before Session polls packets.
    for(auto& p:x.peers)if(p.id&&(!PositionContains(admitted,count,p.id)||(host!=s.self&&p.id!=host))){if(p.id==s.host){NpcLifecycleNativeResetReplica();NpcPairedNativeClearAndroid();NpcPoseReset();NativeHealthSyncResetAndroid();NpcReplicaNativeReset();}p={};}
    if(s.enabled&&generation&&(int32_t(now-x.nextCapture)>=0||(host&&host==s.self&&PositionNews(now)))){
        // 16 a second, not 20 (frame_window.h NextDue), on purpose: 20 cost the host 8 KB/s more and the friend saw no difference once the pose was a
        // fresh one (latency_npc: 1.7 against 0.7 % of the poses stood still, 33 % before).
        x.nextCapture=now+50;x.capturedAt=now;
        if(!x.scopeChecked){x.scopeChecked=true;x.scopeVerified=NpcPositionScopeMatches();}
        NpcPositionActor captured[PositionActors];const auto previousCount=x.count;
        auto capturedCount=x.scopeVerified?NpcPositionCapture(captured,PositionActors):0;
        if(capturedCount>PositionActors)capturedCount=0;
        for(unsigned i=0;i<capturedCount;++i)if(captured[i].generation!=generation){capturedCount=0;break;}
        const bool source=localReplay.recording||(host&&host==s.self);
        unsigned untracked=0;const bool reconciled=PositionReconcileRoster(captured,capturedCount,source,&untracked,
            localReplay.recording||localReplay.replaying||localReplay.prepared);
        const bool changed=!reconciled&&(previousCount||capturedCount);
        if(changed){
            if(previousCount&&host&&count&&!localReplay.recording&&!localReplay.replaying&&!localReplay.prepared){
                PositionAbort("network_actor_binding_changed_requires_reload");host=0;admitted=nullptr;count=0;s.host=0;
            }
            if(localReplay.recording){PositionRetainBindingFailure(captured,capturedCount,previousCount,now);localReplay.error="recording_actor_binding_changed";NpcPositionRecordStop();}
            if(localReplay.replaying||localReplay.prepared){
                localReplay.error="replay_actor_binding_changed";NpcPositionReplayStop();
                // The synthetic ingress was selected above this capture. Do
                // not continue this pass with its retired ID as a Steam peer.
                host=0;admitted=nullptr;count=0;s.host=0;
            }
            PositionRevoke();x.nonce=PositionNonce();
            NpcLifecycleNativeResetSource();
            for(unsigned i=0;i<PositionActors;++i){x.absent[i]=x.unavailable[i]=false;x.retiredMotion[i]={};x.lifecycleSource[i]={};x.lifecycleNative[i]={};}
            for(auto& pose:x.poses){pose.valid=pose.motionFromPose=false;pose.rig=0;pose.sampledMs=pose.lastMotionMs=pose.lastPoseMs=0;}
            for(unsigned i=0;i<PositionActors;++i){x.pairs[i]={};x.pairOpen[i]={};x.havePair[i]=false;}
        }
        if(!reconciled){x.count=capturedCount;std::copy(captured,captured+x.count,x.actors);}
        // Count only admitted-roster actors; an untracked Joe is native-local.
        s.untrackedActors=reconciled?untracked:0;
        s.localActors=capturedCount-s.untrackedActors;s.scopeReady=x.scopeVerified;
        const bool capturePose=s.scopeReady&&!localReplay.replaying&&!localReplay.prepared&&(localReplay.recording||(host&&host==s.self));
        NpcPositionActor live[PositionActors];unsigned liveCount=0;
        for(unsigned i=0;i<x.count;++i)if(!x.absent[i]&&!x.unavailable[i])live[liveCount++]=x.actors[i];
        NpcLifecycleNativeObserveRoster(live,liveCount,capturePose);
        NpcPoseObserveRoster(live,liveCount,capturePose);s.poseSources=0;
        NpcPairedNativeObserveRoster(live,liveCount,capturePose);NpcEyesObserveRoster(live,s.scopeReady&&host?liveCount:0,!host||host==s.self);
        for(unsigned i=0;i<x.count;++i){auto& pose=x.poses[i];pose.valid=capturePose&&
            !x.absent[i]&&!x.unavailable[i]&&
            NpcPoseCapture(x.actors[i],pose.frame,pose.rig,pose.sampledMs,pose.physics);
            // Readiness means a fresh native getter capture exists for every
            // actor. Source/render cadence need not align with this50ms poll;
            // rejecting a duplicate for transmission must not erase readiness.
            s.poseSources+=pose.valid;
            if(pose.valid&&pose.lastPoseMs&&!np::Newer(pose.sampledMs,pose.lastPoseMs))pose.valid=false;
            // Motion may already be newer than a just-published evaluated
            // frame (including a native callback at the previous poll's tick).
            // Send that fresh pose with its original time, while keeping the
            // independent movement timeline monotonic.
            pose.motionFromPose=pose.valid&&(!pose.lastMotionMs||np::Newer(pose.sampledMs,pose.lastMotionMs));
            if(pose.valid)pose.lastPoseMs=pose.sampledMs;
            pose.lastMotionMs=pose.motionFromPose?pose.sampledMs:now;
            x.havePair[i]=capturePose&&!x.absent[i]&&!x.unavailable[i]&&NpcPairedNativeCapture(x.actors[i],x.pairs[i],&x.pairOpen[i]);
            if(!x.havePair[i])x.pairOpen[i]={};}
        // Capture and native absence observation may wait on CATHODE. Record
        // their actual completion on this clock, not the earlier Tick entry.
        PositionRecordRows(PositionNow());
        if(!s.scopeReady){x.count=s.localActors=0;PositionRevoke();}
        else {
            if(host&&host==s.self)PositionBuildRoster();
            for(auto& p:x.peers)if(p.id&&(!PositionContains(admitted,count,p.id)||(host!=s.self&&p.id!=host)))p={};
            for(unsigned i=0;admitted&&i<count;++i)if(admitted[i]&&admitted[i]!=s.self&&(host==s.self||admitted[i]==host)&&!PositionFindPeer(admitted[i]))
                for(auto& p:x.peers)if(!p.id){p.id=admitted[i];break;}
            ++x.sequence;
            if(host&&host!=s.self&&int32_t(now-x.nextHello)>=0){
                x.challenge=PositionNonce();np::Handshake h;h.challenge=x.challenge;h.epoch.clientNonce=x.nonce;h.epoch.clientGeneration=generation;
                PositionSendHandshake(host,false,h);x.nextHello=now+1000;
            }
            const bool rosterDue=host&&host==s.self&&int32_t(PositionNow()-x.nextRoster)>=0;
            if(host&&host==s.self){PositionPoseSchedule(now);for(unsigned i=0;i<PositionActors;++i)x.seen[i]=i<x.count&&!x.absent[i]&&!x.unavailable[i]?PositionOutcome(x.actors[i]):0;}
            for(auto& p:x.peers)if(p.id){
                // Keep receiver tombstones over a handshake timeout. An old
                // frame must not become new merely because the lease expired.
                // Local replay replies synchronously through Receive, which
                // stamps its ACK after this Tick's capture began. Comparing
                // that newer receipt against the entry-time `now` underflows
                // and would revoke a healthy peer for the next Hello interval.
                // Unbinding aborts a pending client despawn, so this lease must
                // outlast either instance's stall (previously 5 s).
                if(p.bound&&uint32_t(PositionNow()-p.handshakeAt)>session_timeouts::kPeerSilenceMs)p.bound=false;
                if(host)PositionSendRows(p,host!=s.self);
                if(rosterDue)PositionSendRoster(p);
            }
            PositionPoseCommit(now);
            if(rosterDue)x.nextRoster=PositionNow()+np::RosterPeriodMs;
        }
    }
    if(s.enabled&&s.boundPeers&&host&&host==s.self&&Config::Get().adaptiveDelay&&int32_t(x.nextCapture-now)<=int32_t(frame_window::LocalFrameMs()))NpcPoseWant();
    PositionApplyHostRoster();PositionHostAlienSpawn();PositionSightTick(now);PositionTakeover(now);PositionWatch(now);
    // Passive replicas: this process is the client of a remote NPC authority.
    NpcOwnershipSetChannelClient(s.enabled&&!s.failed&&s.host&&s.self&&s.host!=s.self&&s.boundPeers);
    PositionNativeFaults();PositionRetryAborts(now);PositionReplayRows(now);PositionPairReplies(now);PositionLifecycleReplies();const auto native=NpcReplicaNativeRead();s.correctionAvailable=native.correctionAvailable;s.corrected=native.corrected;
    PositionMotionTick(PositionNow(),native);
    PositionRefreshLifecycleSnapshots();
    // A recursive ingress may have a later receipt than the Tick entry time.
    // Publish/read freshness against the current clock, never a future receipt.
    const auto publicationNow=PositionNow();PositionMetrics(publicationNow);PositionPublish(publicationNow);
}
const char* NpcPositionRecordStart(){
    return NpcPositionRecordStartAt(PositionNow());
}
const char* NpcPositionRecordStartAt(uint32_t sourceStartMs){
    auto& r=localReplay;const auto& s=positionStorage.stats;
    if(r.recording||r.replaying||r.prepared)return "record_or_replay_busy";
    if(!s.enabled||!s.scopeReady||s.peers)return "requires_verified_npcs_without_peers";
    if(!NpcLifecycleNativeAvailable()||!NpcLifecycleNativeQuiescent())return "native_lifecycle_unavailable_or_busy";
    for(unsigned i=0;i<positionStorage.count;++i)if(positionStorage.absent[i]||positionStorage.unavailable[i])return "recording_requires_present_npc_lifetimes";
    if(uint32_t(PositionNow()-sourceStartMs)>250)return "source_start_clock_invalid";
    NpcLifecycleNativeResetSource();NpcLifecycleNativeObserveRoster(positionStorage.actors,positionStorage.count,true);
    for(unsigned i=0;i<positionStorage.count;++i){NpcLifecycleSourceReceipt source;
        if(!NpcLifecycleNativeSourceRead(positionStorage.actors[i],source)||!PositionSameBinding(source.actor,positionStorage.actors[i])||
           source.failed||source.pending||source.completed||source.observed)return "native_lifecycle_source_not_ready";
    }
    r={};r.started=r.sourceStartMs=sourceStartMs;r.generation=s.generation;
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);
    r.file.open(dir+"\\npc-recording.bin.tmp",std::ios::binary|std::ios::trunc);
    if(!r.file||!npc_replay::WriteHeader(r.file,r.started,GetCurrentProcessId())){r.file.close();return "record_file_failed";}
    r.recording=true;return "recording";
}
const char* NpcPositionRecordStop(){
    auto& r=localReplay;if(!r.recording)return "not_recording";
    if(r.error.empty())for(unsigned i=0;i<positionStorage.count;++i){NpcLifecycleSourceReceipt source;
        if(!NpcLifecycleNativeSourceRead(positionStorage.actors[i],source)||source.failed||source.pending||
           (source.exerciseRequested&&!source.completed)||(source.completed&&!positionStorage.absent[i])){r.error="recording_native_lifecycle_unfinished_or_unrecorded";break;}}
    r.recording=false;NpcLifecycleNativeObserveRoster(nullptr,0,false);
    r.file.flush();const bool ok=bool(r.file);r.file.close();const auto dir=ModuleDir()+"\\aimp-agent";
    if(!ok||!r.framesCaptured||!r.error.empty())return "recording_incomplete";
    if(!MoveFileExA((dir+"\\npc-recording.bin.tmp").c_str(),(dir+"\\npc-recording.bin").c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))return "recording_publish_failed";
    std::ofstream meta(dir+"\\npc-recording.json",std::ios::trunc);
    meta<<"{\"schema\":1,\"version\":\""<<AIMP_VERSION_STRING<<"\",\"generation\":"<<r.generation<<",\"sourceStartMs\":"<<r.started<<",\"framesCaptured\":"<<r.framesCaptured<<",\"durationMs\":"<<r.durationMs<<",\"actors\":"<<positionStorage.count<<"}\n";
    return "recorded";
}
bool NpcPositionSourceActionsEnded(){
    if(!localReplay.recording)return true;
    const auto& x=positionStorage;if(x.stats.failed||x.stats.generation!=CharacterSpawnGeneration())return false;
    for(unsigned i=0;i<x.count;++i){
        if(x.havePair[i]&&x.pairs[i].phase!=npc_paired::Phase::Ended)return false;
        NpcLifecycleSourceReceipt source;
        if(!NpcLifecycleNativeSourceRead(x.actors[i],source)||source.failed||source.pending||
           (source.exerciseRequested&&!source.completed)||(source.completed&&!x.absent[i]))return false;
    }
    return true;
}
const char* NpcPositionExerciseSourceDespawn(){
    const auto& x=positionStorage;
    if(!localReplay.recording||!localReplay.error.empty()||localReplay.generation!=CharacterSpawnGeneration()||
       x.stats.failed||!x.stats.enabled||!x.stats.scopeReady||x.stats.peers||x.count!=8)return "requires_eight_actor_source_recording";
    for(unsigned i=0;i<x.count;++i)if(x.absent[i]||x.unavailable[i]||!x.poses[i].valid||uint32_t(PositionNow()-x.poses[i].sampledMs)>250)
        return "requires_all_eight_fresh_source_poses";
    const entity_path::Path path{6,{0x4AF05BFE,0x7560F209,0x6B437243,0x096D32DA,0x1571CE30,0xB360341C}};
    return NpcLifecycleNativeExerciseSource(path)?"queued":"native_source_despawn_refused";
}
const char* NpcPositionReplayStart(bool faults){
    const auto result=NpcPositionReplayPrepare(faults);if(strcmp(result,"prepared"))return result;
    return NpcPositionReplayRunAt(PositionNow());
}
const char* NpcPositionReplayPrepare(bool faults){
    auto& r=localReplay;const auto& s=positionStorage.stats;
    if(r.recording||r.replaying||r.prepared)return "record_or_replay_busy";
    if(replayBootstrap.active&&(!NpcPositionReplayBootstrapIdle()||replayBootstrap.sourceStartMs==0))return "replay_load_admission_not_ready";
    if(!s.enabled||!s.scopeReady||s.peers)return "requires_verified_npcs_without_peers";
    if(!NpcReplicaNativeAvailable())return "native_replica_unavailable";
    if(!NpcLifecycleNativeAvailable()||!NpcLifecycleNativeQuiescent())return "native_lifecycle_unavailable_or_busy";
    for(unsigned i=0;i<positionStorage.count;++i)if(positionStorage.absent[i]||positionStorage.unavailable[i])return "replay_requires_fresh_present_npc_lifetimes";
    const auto native=NpcReplicaNativeRead();
    if(!native.headingAvailable||!native.movingHeadingAvailable)return "native_heading_unavailable";
    if(!NpcPoseAvailable())return "native_pose_unavailable";
    if(!NpcPairedNativeAvailable())return "native_paired_unavailable";
    if(!NativeHealthSyncRead().available)return "native_health_unavailable";
    std::ifstream file(ModuleDir()+"\\aimp-agent\\npc-recording.bin",std::ios::binary);
    std::vector<npc_replay::Record> records;std::string error;uint32_t sourceStartMs=0,sourcePid=0;
    if(!npc_replay::Read(file,records,error,&sourceStartMs,&sourcePid)){r.error=error;return "recording_invalid";}
    if(replayBootstrap.active&&replayBootstrap.sourceStartMs!=sourceStartMs)return "replay_load_source_clock_changed";
    np::State source;np::Decode(false,records.front().bytes.data(),records.front().bytes.size(),source);
    unsigned poseCoverage[PositionActors]{};
    uint32_t incarnations[PositionActors]{};npc_lifecycle::Event terminal[PositionActors]{};
    bool paired[PositionActors]{};
    for(const auto& record:records){np::State state;np::Decode(false,record.bytes.data(),record.bytes.size(),state);
        const int index=PositionFind(state.path);if(index<0)return "recording_actor_not_bound";
        if(!(state.epoch==source.epoch))return "recording_source_epoch_changed";
        if(incarnations[index]&&incarnations[index]!=state.incarnation)return "recording_actor_incarnation_changed";
        if(!record.lifecycle.empty()){
            npc_lifecycle::Packet event;npc_lifecycle::Decode(record.lifecycle.data(),record.lifecycle.size(),event);
            if(!incarnations[index]||poseCoverage[index]<2||paired[index]||!sourceStartMs||
               int32_t(event.event.sourceMs-sourceStartMs)<0||uint32_t(event.event.sourceMs-sourceStartMs)>record.at)return "recording_lifecycle_source_incomplete";
            if(terminal[index].revision&&!npc_lifecycle::SameEvent(terminal[index],event.event))return "recording_lifecycle_equivocation";
            terminal[index]=event.event;
        }else if(terminal[index].revision)return "recording_motion_after_despawn";
        incarnations[index]=state.incarnation;
        if(!record.pair.empty()){npc_paired::Packet pair;npc_paired::Decode(record.pair.data(),record.pair.size(),pair);
            paired[index]=pair.event.phase!=npc_paired::Phase::Ended;}
        if(!record.pose.empty())++poseCoverage[index];
    }
    // Historical v2 movement evidence stays readable, but cannot silently pass
    // as a trial of the newly connected native pose consumer.
    for(unsigned i=0;i<positionStorage.count;++i)if(poseCoverage[i]<2)return "recording_requires_pose_for_every_actor";
    r={};r.durationMs=records.back().at;r.records=std::move(records);r.generation=s.generation;r.sourceStartMs=sourceStartMs;r.authorityNonce=PositionNonce();r.prepared=true;r.faults=faults;
    PositionRevoke();positionStorage.nonce=PositionNonce();positionStorage.nextCapture=positionStorage.nextHello=PositionNow();
    return "prepared";
}
const char* NpcPositionReplayRunAt(uint32_t timelineStartMs){
    auto& r=localReplay;if(!r.prepared||r.replaying)return "replay_not_prepared";
    if(r.generation!=CharacterSpawnGeneration()||uint32_t(PositionNow()-timelineStartMs)>250)return "replay_start_clock_invalid";
    r.started=timelineStartMs;r.prepared=false;r.replaying=true;
    return "replaying";
}
const char* NpcPositionReplayStop(){
    localReplay.prepared=localReplay.replaying=false;
    if(!NpcPositionReplayBootstrapCancel()){localReplay.error="replay_load_owner_changed";return "replay_load_owner_changed";}
    PositionRevoke();return "stopped";
}
bool NpcPositionReplayPrimeLoad(uint32_t sourceStart,uint32_t expectedGeneration){
    const auto generation=CharacterSpawnGeneration();const auto& s=positionStorage.stats;
    if(replayBootstrap.active||localReplay.recording||localReplay.prepared||localReplay.replaying||
       !sourceStart||!generation||generation==UINT32_MAX||expectedGeneration!=generation+1||
       !s.enabled||!s.scopeReady||s.peers||positionStorage.count!=8||NpcReplicaBootstrapRead().active)return false;
    uint32_t recorded=0;if(!NpcPositionRecordingSource(recorded)||recorded!=sourceStart)return false;
    if(!PositionSourceRosterCanReload())return false;
    std::ifstream file(ModuleDir()+"\\aimp-agent\\npc-recording.bin",std::ios::binary);
    std::vector<npc_replay::Record> records;std::string error;uint32_t start=0,process=0;np::State first;
    if(!npc_replay::Read(file,records,error,&start,&process)||records.empty()||process!=GetCurrentProcessId()||start!=sourceStart||
       !np::Decode(false,records.front().bytes.data(),records.front().bytes.size(),first)||first.epoch.clientGeneration!=generation)return false;
    LocalReplayBootstrap pending;pending.key={ReplayHost,PositionNonce(),PositionNonce(),1,expectedGeneration,true};
    pending.process=GetCurrentProcessId();pending.sourceStartMs=sourceStart;
    if(!NpcReplicaBootstrapBegin(pending.key))return false;
    pending.active=true;replayBootstrap=pending;return true;
}
bool NpcPositionReplayBootstrapActive(){return replayBootstrap.active;}
bool NpcPositionReplayBootstrapKeyRead(NpcReplicaBootstrapKey& out){out={};
    if(!replayBootstrap.active||replayBootstrap.process!=GetCurrentProcessId()||
       !NpcReplicaBootstrapMatches(replayBootstrap.key))return false;
    out=replayBootstrap.key;return true;
}
bool NpcPositionReplayBootstrapFailed(){
    if(!replayBootstrap.active)return false;
    const auto generation=CharacterSpawnGeneration();
    return replayBootstrap.process!=GetCurrentProcessId()||
        (generation!=replayBootstrap.key.generation&&generation+1!=replayBootstrap.key.generation)||
        !NpcReplicaBootstrapMatches(replayBootstrap.key)||NpcReplicaBootstrapRead().failed;
}
bool NpcPositionReplayBootstrapWorldReady(){
    if(!replayBootstrap.active||NpcPositionReplayBootstrapFailed()||
       CharacterSpawnGeneration()!=replayBootstrap.key.generation)return false;
    return NpcReplicaBootstrapWorldReady(replayBootstrap.key);
}
bool NpcPositionReplayBootstrapIdle(){
    if(!replayBootstrap.active||NpcPositionReplayBootstrapFailed()||
       CharacterSpawnGeneration()!=replayBootstrap.key.generation)return false;
    const auto state=NpcReplicaBootstrapRead();const auto gates=NpcReplicaGateRead();
    return state.worldReady&&!state.committed&&state.expected&&state.held==state.expected&&!state.adopted&&gates.actors==state.expected&&!gates.quiescing;
}
bool NpcPositionReplayBootstrapCommit(){
    if(!replayBootstrap.active)return true;
    if(NpcPositionReplayBootstrapFailed())return false;
    if(replayBootstrap.committed)return true;
    if(!NpcReplicaBootstrapCommit(replayBootstrap.key))return false;
    replayBootstrap.committed=true;return true;
}
bool NpcPositionReplayBootstrapCancel(){
    if(!replayBootstrap.active)return true;
    if(replayBootstrap.process!=GetCurrentProcessId()||!NpcReplicaBootstrapCancel(replayBootstrap.key))return false;
    replayBootstrap={};return true;
}
NpcPositionReplayStatus NpcPositionReplayRead(){const auto& r=localReplay;return {r.recording,r.prepared,r.replaying,!r.error.empty(),r.started,r.durationMs,r.sourceStartMs,r.error};}
bool NpcPositionRecordingSource(uint32_t& sourceStartMs){
    sourceStartMs=0;std::ifstream file(ModuleDir()+"\\aimp-agent\\npc-recording.bin",std::ios::binary);
    std::vector<npc_replay::Record> records;std::string error;uint32_t pid=0,start=0;
    if(!npc_replay::Read(file,records,error,&start,&pid)||!start||pid!=GetCurrentProcessId())return false;
    np::State first;np::Decode(false,records.front().bytes.data(),records.front().bytes.size(),first);
    const auto generation=CharacterSpawnGeneration();
    if(!generation||(first.epoch.clientGeneration!=generation&&
       (first.epoch.clientGeneration==UINT32_MAX||first.epoch.clientGeneration+1!=generation)))return false;
    for(const auto& record:records){np::State state;np::Decode(false,record.bytes.data(),record.bytes.size(),state);if(!(state.epoch==first.epoch))return false;}
    sourceStartMs=start;return true;
}
}
