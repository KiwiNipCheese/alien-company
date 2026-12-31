#include <cstring>
#include "net/player_channel.h"
#include "game/copy_drive.h"
#include "net/player_wire.h"
#include "game/copy_minute.h"
#include "net/player_replay.h"
#include "net/transport.h"
#include "net/session_timeouts.h"
#include "net/frame_window.h"
#include "net/admission_skew.h"
#include "game/full_player_copy.h"
#include "game/full_player_retirement.h"
#include "game/full_player_death_retirement.h"
#include "game/full_player_held.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/tech_comms_scope.h"
#include "game/player_hiding_native.h"
#include "game/alien_perception.h"
#include "game/native_health_sync.h"
#include "game/rejoin_inventory.h"
#include "game/friend_saves.h"
#include "core/config.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <deque>

namespace aimp {namespace {
// A peer instance can stall for several seconds (level streaming, a busy PC,
// a second game copy on the same machine). These bounds end a session only on
// a real loss, not on one hitch. Previously 5 s / 1.5 s / 5 s, then 30/10/20 s.
constexpr unsigned kEquipmentWindow  = 48;
constexpr uint32_t kHelloUnboundMs   = 100;
constexpr uint32_t kResendMs         = 5000;   // an unacknowledged edge or equipment revision is asked again (the receiver keeps what its copy cannot take yet, so this is the last resort)
constexpr uint32_t kApplicationAckMs = session_timeouts::kPeerSilenceMs;
constexpr uint32_t kTransitionAckMs  = session_timeouts::kPeerSilenceMs; // an in-flight edge waits out a peer stall
constexpr uint32_t kPeerTimeoutMs    = session_timeouts::kPeerSilenceMs;
constexpr uint32_t kOrderedEventMaxAgeMs = session_timeouts::kOrderedEventMaxAgeMs;
// How long the peer's "my copy of you is in a grab" is believed. No grab lasts so long; one whose end was lost did (60 s, then
// the session was given up). It is about OUR player's copy THERE and decides one thing here: how our presses travel. Nothing of the peer's waits for it.
constexpr uint32_t kHoldReportMs = 30000;
constexpr size_t kMaxTransitions = 1024;
namespace pw=player_wire;
constexpr uint64_t ReplayPeer=0xfffffffffffffffeULL;
constexpr uint64_t ReplayHost=ReplayPeer-1;
struct PendingTransition {FullPlayerInputTransition event{};uint32_t firstSent=0,lastSent=0,retireHold=0;bool scripted=false;};
struct EquipmentFlight {pw::Packet packet{};uint32_t firstSent=0,lastSent=0;};
struct ReliableState {pw::Packet packet{};uint32_t firstSent=0,lastSent=0,acked=0;};
struct TerminalHealth {
    bool started=false,active=false,complete=false,timedOut=false,captured=false,sourceStopped=false,failed=false;
    bool zeroArmed[2]{};uint8_t earlyZeroMask=0;
    uint32_t startedAt=0,received[2]{},finalRevision[2]{},superseded[2]{};
    pw::Packet incoming[2];
    const char* state="idle";
};
struct Storage {
    pw::Receiver receiver;uint32_t helloAt=0,sentSequence=0,lastReceive=0,nextInputAt=0,lastAuthenticated=0;
    uint32_t sent=0,received=0,rejected=0,appliedAt=0;bool ready=false,baselineAcked=false;unsigned realPeers=0;
    const char* state="disabled";copy_minute::Arrivals arrivals;copy_minute::Every arrivalsEvery;
    uint64_t host=0;bool captureArmed=false;
    std::deque<PendingTransition> transitions;
    uint32_t transitionSent=0,transitionAcked=0,transitionAckAt=0,equipmentAckAt=0;
    uint32_t resends=0,refusedOnPurpose=0,refuseSeen=0;   // kResendMs; [debug] player_refuse_every
    struct WaitingEdge {pw::Packet packet{};uint32_t receivedAt=0;};
    std::deque<WaitingEdge> edgeQueue;uint32_t edgeWaits=0;   // the peer's edges, received in order, not taken by the copy yet (EdgePump)
    std::deque<EquipmentFlight> equipmentFlight;             // sent, not acknowledged yet (SendEquipment)
    struct WaitingLook {pw::Packet packet{};uint32_t receivedAt=0;};
    std::deque<WaitingLook> equipmentQueue;uint32_t equipmentQueuePeak=0,equipmentOvertaken=0;   // received, not given to the copy yet (EquipmentPump)
    uint32_t equipmentLateSends=0;   // equipment revisions first sent more than 250 ms after their capture
    uint32_t equipmentReceived=0,equipmentSource=0,transitionAcknowledgments=0;
    ReliableState equipment,health[2];uint32_t healthReceived[2]{},healthAckAt[2]{};
    ReliableState medical;pw::Packet medicalIncoming{};uint32_t medicalReceived=0,medicalAckAt=0,medicalAt=0;bool medicalAdmitted=true,medicalAuthority=false;
    uint32_t equipmentApplied=0,healthApplied[2]{};
    uint32_t transitionRetired=0,transitionAppliedAck=0,retiredAckAt=0,transitionStale=0;
    uint32_t holdRevision=0,holdSentAt=0,peerHoldRevision=0,peerHoldSince=0,equipmentPauseTick=0;
    uint32_t nativeHoldRevision=0,nativeHoldAt=0;
    bool sentHeld=false,peerHeld=false;
    uint32_t scriptedRevision=0,scriptedSentAt=0,peerScriptedRevision=0,peerScriptedAt=0,nativeScriptedRevision=0,nativeScriptedAt=0;
    bool sentScripted=false,peerScripted=false;
    bool holdDoubted=false,overflowTold=false;uint32_t holdsDoubted=0,edgesMerged=0;   // PeerHolds; a journal nobody emptied
    bool equipmentWaived=false;   // this admission went on without the equipment of one of the two
    TerminalHealth terminal;
    // Host: the client's own HP as its Baseline reports it, and the one-time
    // seed of the copy with it before lane 1's first outcome (SendHealth).
    uint32_t peerHealth=0,peerMaximum=0,peerHealthAt=0;
    struct HealthSeed {bool done=false,queued=false,applied=false;uint32_t startedAt=0,desired=0,before=0,after=0;const char* reason="waiting_client_baseline_health";} seed;
} playerStorage;
struct Replay {
    bool recording=false,playing=false,faults=false,settled=false;
    bool held=false,baselineReady=false,coordinated=false,finished=false;
    bool perceptionRequested=false,perceptionStarted=false;
    // This ingress represents client input on the local NPC authority. Source
    // HP is not authoritative here; retain actual native host outcomes instead.
    bool hostHealthValid=false,hostHealthTerminal=false;
    uint32_t hostHealth[2]{},hostMaximum[2]{},hostRevision[2]{},hostHealthAt=0,ignoredSourceHealth=0;
    uint32_t started=0,generation=0,lastSequence=0,sequence=0,dropped=0,duplicates=0,recorded=0,recordedStates=0;
    uint32_t recordedExpiredStates=0,lastExpiredSequence=0;
    size_t cursor=0;std::ofstream file;std::vector<player_replay::Record> rows;
    pw::Packet previous{};bool hasPrevious=false;
    std::string path,error;
    bool failureCaptured=false;uint32_t failureAt=0;
    FullPlayerRemoteSnapshot failedNative{};
    uint32_t equipmentRecorded=0,transitionRecorded=0,healthRevision=0,healthValue=0,healthMaximum=0,sequenceOffset=0;
    uint32_t medicalRecorded=0;
    std::deque<FullPlayerEquipmentState> recordedEquipment;
    uint32_t sourceStarted=0,durationMs=0;
    uint32_t terminalRevision=0,terminalMaximum=0,terminalAt=0;
    bool terminalRecorded=false;uint32_t terminalRecordedAt=0;
    FullPlayerNativeContext nativeOwner;uint32_t nativeEquipmentBaseline=0;
    pw::Epoch nativeLocal,nativeRemote;
} playerReplay;
uint64_t Nonce(){LARGE_INTEGER t;QueryPerformanceCounter(&t);static uint64_t serial=0;return (uint64_t(t.QuadPart)^(uint64_t(GetCurrentProcessId())<<32)^(++serial<<16))|1;}
bool RecordingPath(std::string& path,uint32_t& sourceStart){
    const auto dir=ModuleDir()+"\\aimp-agent";std::ifstream index(dir+"\\player-recording.path");std::string name;std::getline(index,name);
    if(name.rfind("player-recording-",0)!=0||name.size()>100||name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.")!=std::string::npos)return false;
    path=dir+"\\"+name;std::ifstream meta(path+".meta");uint32_t process=0,generation=0;std::string extra;
    const auto current=CharacterSpawnGeneration();
    return bool(meta>>process>>generation>>sourceStart)&&!(meta>>extra)&&process==GetCurrentProcessId()&&
        generation&&(generation==current||(generation!=UINT32_MAX&&generation+1==current));
}
void StartReplayTimeline(uint32_t now){
    auto& r=playerReplay;r.settled=true;r.started=now;
    uint32_t minimum=UINT32_MAX;for(const auto& row:r.rows)if(pw::CarriesState(row.packet.kind))minimum=(std::min)(minimum,row.packet.input.sequence);
    r.sequenceOffset=r.sequence+1-minimum;
}
bool Scope(){const auto c=CheckpointRead();return c.valid&&!c.busy&&!c.pending&&c.currentSlot==1&&CharacterSpawnGeneration()&&level_scope::MatchesInstalled(ModuleDir());}
bool ReplayNativeContext(const FullPlayerRemoteSnapshot& native,const FullPlayerEquipmentSnapshot& equipment,FullPlayerNativeContext& context){
    const auto& r=playerReplay;const auto& x=playerStorage;const auto& cfg=Config::Get();
    if(!r.playing||r.recording||!r.error.empty()||cfg.mode!="off"||cfg.multiplayerAlpha||cfg.lobbyEnabled||
       x.realPeers||!SteamTransport::Get().Peers().empty()||!x.ready||x.host!=(r.perceptionRequested?ReplayHost:ReplayPeer)||x.terminal.started||
       !x.receiver.bound||x.receiver.restartRequired||!x.receiver.baselineReceived||!x.receiver.clockReady||
       x.receiver.peer!=ReplayPeer||r.generation!=CharacterSpawnGeneration()||x.receiver.local.generation!=r.generation||
       !native.active||!native.bound||!native.baseline||!native.verified||native.restartRequired||native.inputRevoked||
       native.nativeDestroyDispatched||native.peerId!=ReplayPeer||native.epoch!=x.receiver.remote.session||native.generation!=r.generation||
       equipment.failed||!equipment.appliedRevision||equipment.peer!=ReplayPeer||equipment.epoch!=native.epoch||equipment.generation!=r.generation||
       !FullPlayerCopyContext(context)||!context.base||!context.body||!context.inventory||!context.local||
       context.body==context.local||!context.id||!context.localId||context.id!=native.actorId||context.generation!=r.generation)return false;
    return true;
}
bool ReplayNativeReady(const FullPlayerRemoteSnapshot& native,const FullPlayerEquipmentSnapshot& equipment){
    const auto& r=playerReplay;FullPlayerNativeContext context;
    return r.baselineReady&&r.nativeEquipmentBaseline&&playerStorage.receiver.local==r.nativeLocal&&
        playerStorage.receiver.remote==r.nativeRemote&&equipment.appliedRevision>=r.nativeEquipmentBaseline&&
        ReplayNativeContext(native,equipment,context)&&context.base==r.nativeOwner.base&&context.body==r.nativeOwner.body&&
        context.id==r.nativeOwner.id&&context.local==r.nativeOwner.local&&context.localId==r.nativeOwner.localId&&
        context.inventory==r.nativeOwner.inventory&&context.generation==r.nativeOwner.generation;
}
bool ReplayHostCurrent(bool terminal=false){
    const auto& r=playerReplay;const auto& x=playerStorage;const auto& cfg=Config::Get();
    const auto n=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext c;
    return r.playing&&r.perceptionRequested&&r.settled&&r.baselineReady&&r.error.empty()&&
        cfg.mode=="off"&&!cfg.multiplayerAlpha&&!cfg.lobbyEnabled&&!x.realPeers&&SteamTransport::Get().Peers().empty()&&
        x.ready&&x.host==ReplayHost&&x.receiver.bound&&x.receiver.peer==ReplayPeer&&
        x.receiver.local==r.nativeLocal&&x.receiver.remote==r.nativeRemote&&r.generation==CharacterSpawnGeneration()&&
        n.peerId==ReplayPeer&&n.epoch==r.nativeRemote.session&&n.generation==r.generation&&n.bound&&n.verified&&
        n.actorId==r.nativeOwner.id&&!n.nativeDestroyDispatched&&
        (terminal?(!n.active&&n.restartRequired&&!std::strcmp(n.reason,"player_death_restart_required")):
                  (n.active&&!n.restartRequired&&!n.inputRevoked))&&
        FullPlayerCopyContext(c,false)&&c.base==r.nativeOwner.base&&c.body==r.nativeOwner.body&&
        c.local==r.nativeOwner.local&&c.id==r.nativeOwner.id&&c.localId==r.nativeOwner.localId&&
        c.inventory==r.nativeOwner.inventory&&c.generation==r.nativeOwner.generation;
}
bool CaptureReplayHostHealth(bool terminal=false){
    auto& r=playerReplay;uint32_t hp[2]{},maximum[2]{};
    if(!ReplayHostCurrent(terminal))return false;
    for(unsigned lane=0;lane<2;++lane){
        const auto owned=NativePlayerHealthRead(lane==1);
        if(owned.active||owned.pending||owned.failed||!NativePlayerHealthCapture(lane==1,hp[lane],maximum[lane])||
           !maximum[lane]||hp[lane]>maximum[lane])return false;
    }
    if(!ReplayHostCurrent(terminal))return false;
    for(unsigned lane=0;lane<2;++lane)if(!r.hostHealthValid||r.hostHealth[lane]!=hp[lane]||r.hostMaximum[lane]!=maximum[lane]){
        if(r.hostRevision[lane]==UINT32_MAX)return false;
        ++r.hostRevision[lane];r.hostHealth[lane]=hp[lane];r.hostMaximum[lane]=maximum[lane];
    }
    r.hostHealthValid=true;r.hostHealthAt=GetTickCount();return true;
}
pw::Packet MakeState(const FullPlayerRemoteState& s,pw::Epoch source,pw::Epoch target,uint32_t now){
    pw::Packet p;p.kind=pw::Kind::State;p.source=source;p.target=target;p.input=s.input;
    p.input.generation=source.generation;p.ageMs=uint16_t((std::min)(now-s.input.capturedMs,65535u));
    std::copy(s.root,s.root+3,p.root);p.rootValid=s.rootValid;p.revision=s.transitionRevision;p.equipmentRevision=s.equipmentRevision;return p;
}
bool Send(const pw::Packet& p){
    uint8_t b[pw::MaxBytes];auto n=pw::Encode(p,b,sizeof(b));if(!n)return false;
    if(playerReplay.playing&&playerStorage.receiver.peer==ReplayPeer){++playerStorage.sent;return true;}
    if(SteamTransport::Get().Send(playerStorage.receiver.peer,b,n,p.kind==pw::Kind::State?P2PSend::UnreliableNoDelay:P2PSend::Reliable)){++playerStorage.sent;return true;}return false;
}
bool SealRemoteDeath(FullPlayerDeathSealKind kind,uint32_t first,uint32_t second,unsigned remoteLane,uint32_t remoteHealth){
    if(remoteHealth)return true; // A living survivor needs no DEAD receipt.
    const auto& x=playerStorage;FullPlayerNativeContext owner;
    if(!x.ready||!x.receiver.bound||!FullPlayerCopyContext(owner,false))return false;
    FullPlayerDeathSeal seal;seal.kind=kind;seal.peer=x.receiver.peer;seal.epoch=x.receiver.remote.session;
    seal.generation=x.receiver.local.generation;seal.revision[0]=first;seal.revision[1]=second;seal.remoteLane=remoteLane;
    return FullPlayerDeathRetirementSeal(owner,seal);
}
void Revoke(const char* reason){
    // Say why a live session's player link ends; "disabled" is the ordinary reset.
    if(std::strcmp(reason,"disabled")&&playerStorage.ready)AIMP_WARN("player channel revoked: %s",reason);
    if(playerReplay.perceptionStarted){AlienPerceptionReset();playerReplay.perceptionStarted=false;}
    FullPlayerSourceHiddenAdmission(false);FullPlayerCaptureTransitions(false);FullPlayerHealClear();FullPlayerRemoteClear();NativePlayerHealthClear();
    playerStorage.receiver={};playerStorage.ready=false;playerStorage.captureArmed=false;frame_window::PublishPeer(0,0);
    playerStorage.transitions.clear();playerStorage.equipmentFlight.clear();playerStorage.equipmentQueue.clear();playerStorage.edgeQueue.clear();playerStorage.state=reason;
    if(playerStorage.terminal.active){playerStorage.terminal.active=false;playerStorage.terminal.failed=true;playerStorage.terminal.state="revoked_before_final_outcomes";}
}
pw::Packet EquipmentPacket(const FullPlayerEquipmentState& state,pw::Epoch source,pw::Epoch target,uint32_t now){
    pw::Packet p;p.kind=pw::Kind::Equipment;p.source=source;p.target=target;p.equipment=state;p.revision=state.revision;
    p.ageMs=uint16_t((std::min)(now-state.capturedMs,65535u));return p;
}
void Acknowledge(pw::Kind kind,uint32_t revision){
    if(!revision)return;pw::Packet p;p.kind=kind;p.revision=revision;
    p.source=playerStorage.receiver.local;p.target=playerStorage.receiver.remote;Send(p);
}
bool RefuseOnPurpose(const pw::Packet& p);
// One edge of the peer, next in order. False: the copy cannot take it now (being placed, entering or leaving an animation's
// hold); it stays first in the queue and is offered again, until it is applied or, too old, retired in order.
bool EdgeIngress(const pw::Packet& p,uint32_t now){
    auto& x=playerStorage;const auto sender=x.receiver.peer;
    if(RefuseOnPurpose(p))return false;
    auto candidate=x.receiver;
    if(FullPlayerRemoteGetSnapshot().pairedHeld||FullPlayerRemoteGetSnapshot().scriptedHeld){
        if(!candidate.RetireTransition(sender,p)||!FullPlayerRemoteRetireTransition(sender,p.source.session,x.receiver.local.generation,p.revision))return false;
        x.receiver=candidate;++x.received;x.lastReceive=x.lastAuthenticated=now;return true;
    }
    if(!candidate.AcceptTransition(sender,p,now)){
        // In order but older than the ordered-event window (a stall on either side): retire it, never applied or re-timed,
        // instead of leaving it unacknowledged. RetireTransition keeps every order/identity check.
        auto stale=x.receiver;
        if(!stale.RetireTransition(sender,p)||
           !FullPlayerRemoteRetireTransition(sender,p.source.session,x.receiver.local.generation,p.revision,true))return false;
        x.receiver=stale;++x.received;++x.transitionStale;x.lastReceive=x.lastAuthenticated=now;return true;
    }
    FullPlayerInputTransition event;event.revision=p.revision;event.state.input=p.input;event.state.rootValid=p.rootValid;
    event.state.transitionRevision=p.revision;event.state.equipmentRevision=p.equipmentRevision;std::copy(p.root,p.root+3,event.state.root);
    if(!FullPlayerRemoteTransition(sender,p.source.session,x.receiver.local.generation,event,now-candidate.acceptedAge))return false;
    x.receiver=candidate;++x.received;x.lastReceive=x.lastAuthenticated=now;return true;
}
void EdgePump(){
    auto& x=playerStorage;const auto now=GetTickCount();
    while(!x.edgeQueue.empty()){
        auto& waiting=x.edgeQueue.front();
        if(waiting.packet.revision<=x.receiver.transitionRevision){x.edgeQueue.pop_front();continue;}   // retired by request meanwhile
        auto p=waiting.packet;p.ageMs=uint16_t((std::min<uint32_t>)(uint32_t(p.ageMs)+uint32_t(now-waiting.receivedAt),65535u));
        if(!EdgeIngress(p,now)){++x.edgeWaits;return;}
        x.edgeQueue.pop_front();
    }
}
// The peer's equipment revisions are absolute: the newest one whose presses and medkit use are behind the copy goes to it, also over
// one it is still busy with. One after the other, each look the copy could not take cost every later one its whole wait: the friend
// saw the host's old item up to 29 s late. A press never meets a wrong item by this: what it needs is asked
// for by its own revision (full_player_copy.cpp).
void EquipmentPump(){
    auto& x=playerStorage;FullPlayerEquipmentNewerQueued(!x.equipmentQueue.empty());if(x.equipmentQueue.empty())return;
    const auto native=FullPlayerEquipmentRead();if(native.failed)return;
    const auto remote=FullPlayerRemoteGetSnapshot();const auto medical=FullPlayerHealRead().appliedRevision;const auto now=GetTickCount();
    const auto consumed=static_cast<int32_t>(remote.transitionRetired-remote.transitionApplied)>0?remote.transitionRetired:remote.transitionApplied;
    size_t take=FullPlayerEquipmentNewest(x.equipmentQueue.size(),consumed,medical,[&](size_t i)->const FullPlayerEquipmentState&{return x.equipmentQueue[i].packet.equipment;});
    if(!take){if(native.pending)return;take=1;}   // its press is still on the way: the native phase waits for it
    const auto& next=x.equipmentQueue[take-1];const uint32_t age=next.packet.ageMs+uint32_t(now-next.receivedAt);
    if(!FullPlayerEquipmentSubmit(x.receiver.peer,next.packet.source.session,x.receiver.local.generation,next.packet.equipment,(std::min)(age,uint32_t(kOrderedEventMaxAgeMs))))return;
    x.equipmentOvertaken+=uint32_t(take-1)+(native.pending?1:0);x.equipmentQueue.erase(x.equipmentQueue.begin(),x.equipmentQueue.begin()+ptrdiff_t(take));
}
// The peer's medkit use goes to its copy as soon as that can take it (it may be held, or between two baselines). One it never can
// is passed over, or the peer's equipment and input behind it would wait for good. It used to end the session at once.
constexpr uint32_t kMedicalAdmitMs=10000;
void PassMedical(const char* why){auto& x=playerStorage;const auto& p=x.medicalIncoming;x.medicalAdmitted=true;
    FullPlayerHealPassOver(x.receiver.peer,p.source.session,x.receiver.local.generation,p.medical,x.medicalAuthority,why);}
void AdmitMedical(uint32_t now){auto& x=playerStorage;if(x.medicalAdmitted||!x.medicalReceived)return;const auto& p=x.medicalIncoming;
    const auto native=FullPlayerRemoteGetSnapshot();if(native.pairedHeld||native.scriptedHeld)x.medicalAt=now;
    if(FullPlayerHealSubmit(x.receiver.peer,p.source.session,x.receiver.local.generation,p.medical,x.medicalAuthority,
        (std::min)(uint32_t(now-x.medicalAt+p.ageMs),uint32_t(kOrderedEventMaxAgeMs))))x.medicalAdmitted=true;
    else if(now-x.medicalAt>kMedicalAdmitMs)PassMedical("medical_use_not_admitted");}
void NativeAcknowledgments(uint32_t now){
    EquipmentPump();EdgePump();
    auto& x=playerStorage;const auto native=FullPlayerRemoteGetSnapshot();const auto equipment=FullPlayerEquipmentRead();
    if(native.scriptedHeld&&!x.terminal.started&&!native.restartRequired&&
       !PlayerHidingNativeCurrent(native.peerId,native.epoch,native.generation,native.scriptedHold)){
        // Hiding let go of its lease without letting go of the copy: the copy is freed, hiding restarts by itself.
        AIMP_WARN("player channel: an expired scripted hold of the copy is released");FullPlayerRemoteScriptedForget(native.scriptedHold);
    }
    if(native.bound&&(!x.holdRevision||native.pairedHeld!=x.sentHeld||now-x.holdSentAt>=1000)){
        if(!x.holdRevision||native.pairedHeld!=x.sentHeld)++x.holdRevision;
        if(native.pairedHeld&&!x.sentHeld)x.nativeHoldRevision=x.holdRevision;
        if(native.pairedHeld)x.nativeHoldAt=now;   // as long as it lasts, its number answers for the presses of that time
        pw::Packet p;p.kind=pw::Kind::PairedHold;p.source=x.receiver.local;p.target=x.receiver.remote;p.revision=x.holdRevision;p.pairedHeld=native.pairedHeld;
        if(Send(p)){x.sentHeld=native.pairedHeld;x.holdSentAt=now;}
    }
    if(native.bound&&(!x.scriptedRevision||native.scriptedHeld!=x.sentScripted||now-x.scriptedSentAt>=1000)){
        if(!x.scriptedRevision||native.scriptedHeld!=x.sentScripted)++x.scriptedRevision;
        if(native.scriptedHeld&&!x.sentScripted){x.nativeScriptedRevision=x.scriptedRevision;x.nativeScriptedAt=now;}
        if(native.scriptedHeld)x.nativeScriptedAt=now;
        pw::Packet p;p.kind=pw::Kind::ScriptedHold;p.source=x.receiver.local;p.target=x.receiver.remote;
        p.revision=x.scriptedRevision;p.pairedHeld=native.scriptedHeld;
        if(Send(p)){x.sentScripted=native.scriptedHeld;x.scriptedSentAt=now;}
    }
    if(native.transitionRetired&&(!x.retiredAckAt||now-x.retiredAckAt>=100)){
        Acknowledge(pw::Kind::TransitionRetired,native.transitionRetired);x.retiredAckAt=now;
    }
    if(native.transitionApplied&&(!x.transitionAckAt||now-x.transitionAckAt>=100)){
        Acknowledge(pw::Kind::TransitionApplied,native.transitionApplied);x.transitionAckAt=now;++x.transitionAcknowledgments;
    }
    if(equipment.appliedRevision&&!equipment.failed&&equipment.peer==x.receiver.peer&&equipment.epoch==x.receiver.remote.session&&
       (!x.equipmentAckAt||x.equipmentApplied!=equipment.appliedRevision||now-x.equipmentAckAt>=100)){
        Acknowledge(pw::Kind::EquipmentApplied,equipment.appliedRevision);x.equipmentAckAt=now;x.equipmentApplied=equipment.appliedRevision;
    }
    AdmitMedical(now);const auto medical=FullPlayerHealRead();
    if(x.medicalReceived&&x.medicalAdmitted&&medical.appliedRevision==x.medicalReceived&&!medical.pending&&
       medical.peer==x.receiver.peer&&medical.epoch==x.receiver.remote.session&&medical.generation==x.receiver.local.generation&&
       (!x.medicalAckAt||now-x.medicalAckAt>=100)){
        auto packet=x.medicalIncoming;packet.kind=pw::Kind::MedicalApplied;std::swap(packet.source,packet.target);
        if(Send(packet))x.medicalAckAt=now;
    }
    // Death closes native input admission. Preserve the outcome readback long
    // enough to acknowledge HP0 before retiring wire authority.
    if(x.host==x.receiver.peer)for(unsigned lane=0;lane<2;++lane){
        const auto health=NativePlayerHealthRead(lane==0);
        if(health.appliedRevision&&!health.failed&&health.authority==x.host&&health.epoch==x.receiver.remote.session&&
           (!x.healthAckAt[lane]||x.healthApplied[lane]!=health.appliedRevision||now-x.healthAckAt[lane]>=100)){   // a new one at once: the host's next blow waits for it
            pw::Packet p;p.kind=pw::Kind::HealthApplied;p.source=x.receiver.local;p.target=x.receiver.remote;
            p.revision=health.appliedRevision;p.healthLane=uint8_t(lane);p.health=health.current;p.maximumHealth=health.maximum;
            p.terminalHealth=x.terminal.received[lane]==health.appliedRevision;
            p.healthCapturedMs=now;Send(p);x.healthAckAt[lane]=now;x.healthApplied[lane]=health.appliedRevision;
        }
    }
}
// [debug] player_refuse_every (twin only): the peer's Nth new edge or equipment revision is refused for as long as its sender
// repeats it by itself (250 ms), as a copy held by an animation refuses it.
bool RefuseOnPurpose(const pw::Packet& p){
    static uint32_t revision=0,until=0;static pw::Kind kind=pw::Kind::State;
    const int every=Config::Get().playerRefuseEvery;auto& x=playerStorage;const auto now=GetTickCount();
    if(every<=0||!x.baselineAcked)return false;
    if(revision==p.revision&&kind==p.kind)return int32_t(until-now)>0;
    if(int32_t(until-now)>0&&until)return kind==p.kind&&p.revision>revision;
    if(++x.refuseSeen%uint32_t(every))return false;
    revision=p.revision;kind=p.kind;until=now+400;++x.refusedOnPurpose;return true;
}
bool SendReliable(ReliableState& pending,uint32_t now,uint32_t timeout){
    if(!pending.packet.revision||pending.acked==pending.packet.revision)return true;
    if(pending.firstSent&&now-pending.firstSent>timeout)return false;
    if(pending.lastSent&&now-pending.lastSent<100)return true;
    // Equipment revisions go out one at a time, each behind the acknowledgment of the one before: a player who raises and
    // lowers the gun quickly over a slow link (160 ms, the first session between two PCs) queues them for
    // seconds. One that has waited its turn is absolute state and still right: its clock starts when it is first sent.
    // It used to be refused here as too old, which ended the session.
    if(pending.packet.kind==pw::Kind::Equipment&&!pending.firstSent&&now-pending.packet.equipment.capturedMs>250){
        pending.packet.equipment.capturedMs=now;++playerStorage.equipmentLateSends;}
    auto packet=pending.packet;
    const auto captured=packet.kind==pw::Kind::Equipment?packet.equipment.capturedMs:packet.healthCapturedMs;
    const auto age=now-captured;
    // Steam reliable owns retransmission after this application lease. Never
    // rewrite a stale payload's source clock to make a retry look fresh. The
    // first send may be up to the ordered-event window old (10-15 fps).
    if(pending.firstSent&&age>250){
        // The transport delivered it, yet nobody acknowledged: the peer may have refused it for a moment (its copy of us held
        // by an animation). Asked again every kResendMs; equipment is absolute state, a duplicate is only acknowledged.
        if(packet.kind!=pw::Kind::Equipment||Config::Get().playerNoResend||now-pending.lastSent<kResendMs)return true;
        pending.packet.equipment.capturedMs=now;packet=pending.packet;packet.ageMs=0;
        if(Send(packet)){pending.lastSent=now;++playerStorage.resends;}
        return true;
    }
    if(age>kOrderedEventMaxAgeMs)return pending.firstSent!=0;
    packet.ageMs=uint16_t(age);
    if(Send(packet)){if(!pending.firstSent)pending.firstSent=now;pending.lastSent=now;}
    return true;
}
// Equipment revisions and edges go out as they happen, in order, up to kEquipmentWindow unacknowledged: the transport keeps
// the order, the receiver queues the revisions (EquipmentPump) and each edge waits there for its own (full_player_copy.cpp).
// One at a time, as before, each gun raised or lowered cost two round trips: at 160 ms the friend fell seconds behind, and
// its edges were dropped as too old (229 of 234; the first sessions between two PCs).
bool SendEquipment(const FullPlayerEquipmentState& wanted,uint32_t now){
    auto& x=playerStorage;auto& last=x.equipment;
    if(!wanted.revision)return true;   // this player's equipment could not be read: the edge goes without one
    if(wanted.afterMedicalRevision>x.medical.acked)return false;
    if(last.packet.revision&&int32_t(wanted.revision-last.packet.revision)<=0)return true;   // handed to the transport before
    if(x.equipmentFlight.size()>=kEquipmentWindow)return false;
    auto packet=EquipmentPacket(wanted,x.receiver.local,x.receiver.remote,now);
    if(now-packet.equipment.capturedMs>250){packet.equipment.capturedMs=now;packet.ageMs=0;++x.equipmentLateSends;}
    if(!Send(packet))return false;
    last.packet=packet;last.firstSent=last.lastSent=now;x.equipmentFlight.push_back({packet,now,now});return true;
}
void EquipmentInFlight(uint32_t now){
    auto& x=playerStorage;
    while(!x.equipmentFlight.empty()&&int32_t(x.equipmentFlight.front().packet.revision-x.equipment.acked)<=0)x.equipmentFlight.pop_front();
    if(x.equipmentFlight.empty())return;
    auto& oldest=x.equipmentFlight.front();
    if(!x.peerHeld&&!x.peerScripted&&now-oldest.firstSent>kApplicationAckMs){
        AIMP_WARN("player channel: equipment revision %u unacknowledged for %u ms; still asking",oldest.packet.revision,now-oldest.firstSent);oldest.firstSent=now;}
    if(Config::Get().playerNoResend||now-oldest.lastSent<kResendMs)return;
    if(Send(oldest.packet)){oldest.lastSent=now;++x.resends;}
}
// Whether the peer has applied `wanted` (or something newer); sends it if it was not.
bool QueueEquipment(const FullPlayerEquipmentState& wanted,uint32_t now){
    auto& x=playerStorage;
    if(!wanted.revision||wanted.afterMedicalRevision>x.medical.acked)return false;
    if(x.equipment.acked&&int32_t(wanted.revision-x.equipment.acked)<=0)return true;
    SendEquipment(wanted,now);EquipmentInFlight(now);return false;
}
void SendMedical(uint32_t now){
    auto& x=playerStorage;FullPlayerHealEvent event;FullPlayerEquipmentState before;
    if(!FullPlayerHealCaptureSource(event,&before))return;
    auto& pending=x.medical;
    if(pending.packet.revision!=event.revision){
        if(pending.packet.revision&&pending.acked!=pending.packet.revision)AIMP_WARN("player channel: medkit use %u was never acknowledged; %u follows",pending.packet.revision,event.revision);
        const auto acked=pending.acked;pending={};pending.acked=acked;pending.packet.kind=pw::Kind::Medical;
        pending.packet.source=x.receiver.local;pending.packet.target=x.receiver.remote;pending.packet.revision=event.revision;pending.packet.medical=event;
    }
    if(x.transitionAcked<event.afterTransitionRevision)return;
    if(!QueueEquipment(before,now))return;
    if(pending.firstSent&&now-pending.firstSent>=kApplicationAckMs){
        AIMP_WARN("player channel: medkit use %u unacknowledged for %u ms; still asking",event.revision,now-pending.firstSent);pending.firstSent=now;}
    if(!pending.firstSent){
        pending.packet.ageMs=uint16_t((std::min)(uint32_t(now-event.sourceMs),uint32_t(kOrderedEventMaxAgeMs)));   // late, but still what happened
    }
    if((!pending.lastSent||now-pending.lastSent>=100)&&Send(pending.packet)){
        pending.lastSent=now;if(!pending.firstSent)pending.firstSent=now;
    }
}
// The peer's copy of our player takes no press now (a grab, a cupboard): ours are asked back instead of sent. Believed for as long as such a thing can last
// and is still being said; after that they go the ordinary way again, and a peer that really still holds it retires them itself (EdgeIngress).
bool PeerHolds(uint32_t now){
    auto& x=playerStorage;
    const bool said=x.peerHeld||x.peerScripted;
    const bool holds=(x.peerHeld&&now-x.peerHoldSince<=kHoldReportMs)||(x.peerScripted&&now-x.peerScriptedAt<=kPeerTimeoutMs);
    if(said&&!holds&&!x.holdDoubted){++x.holdsDoubted;
        AIMP_WARN("player channel: the partner's game says its copy of this player has been held for %u ms; no longer waited for",now-(x.peerHeld?x.peerHoldSince:x.peerScriptedAt));}
    x.holdDoubted=said&&!holds;return holds;
}
void SendTransitions(uint32_t now){
    auto& x=playerStorage;
    FullPlayerInputTransition captured[64];bool overflow=false;
    // Held buttons journal one edge per frame: 60 s of peer silence at 15 fps is 900 edges. When there is no more room the source journal keeps
    // the newest state in its last row (full_player_copy.h): presses are lost, the session is not (it ended here until 0.10.19).
    const auto count=x.transitions.size()+64>kMaxTransitions?0u:FullPlayerDrainTransitions(captured,64,overflow);
    if(overflow&&!x.overflowTold){x.overflowTold=true;AIMP_WARN("player channel: more presses than could be sent (%u wait); some are lost",unsigned(x.transitions.size()));}
    for(unsigned i=0;i<count;++i)x.transitions.push_back({captured[i]});
    if(x.transitions.empty())return;
    const bool holds=PeerHolds(now);
    // Asked back during a hold that is over or no longer believed, and never answered: sent like any other.
    if(!holds)for(auto& pending:x.transitions)if(pending.retireHold&&pending.firstSent&&now-pending.firstSent>kResendMs){pending.retireHold=0;pending.firstSent=pending.lastSent=0;}
    if(holds||x.transitions.front().retireHold){
        for(auto& pending:x.transitions){
            if(!pending.retireHold){if(!holds)break;pending.scripted=x.peerScripted;pending.retireHold=pending.scripted?x.peerScriptedRevision:x.peerHoldRevision;}
            // A held peer (grab, hiding) answers once it resumes; one stall must
            // not end the session (previously 5 s scripted / 15 s paired).
            if(pending.firstSent&&now-pending.firstSent>kPeerTimeoutMs){
                AIMP_WARN("player channel: input edge %u not retired by a held peer for %u ms; still asking",pending.event.revision,now-pending.firstSent);pending.firstSent=now;}
            if(pending.lastSent&&now-pending.lastSent<100)continue;
            pw::Packet p;p.kind=pending.scripted?pw::Kind::ScriptedRetireRequest:pw::Kind::TransitionRetireRequest;p.source=x.receiver.local;p.target=x.receiver.remote;p.revision=pending.event.revision;
            p.holdRevision=pending.retireHold;
            if(Send(p)){pending.lastSent=now;if(!pending.firstSent)pending.firstSent=now;x.transitionSent=(std::max)(x.transitionSent,p.revision);}
        }
        return;
    }
    // An edge follows its equipment revision on the same ordered transport: a new selection cannot overtake a fire/release
    // event for the previous weapon, whatever is still unacknowledged.
    EquipmentInFlight(now);if(!x.ready)return;
    for(auto& pending:x.transitions){
        if(!SendEquipment(pending.event.state.equipment,now))break;
        if(pending.firstSent&&now-pending.firstSent>kTransitionAckMs){
            AIMP_WARN("player channel: input edge %u unacknowledged for %u ms; still asking",pending.event.revision,now-pending.firstSent);pending.firstSent=now;}
        const auto age=now-pending.event.state.input.capturedMs;
        // Sent: the reliable transport owns delivery after the 250 ms lease;
        // keep serving the edges behind it. Unsent and older than the window
        // (our own stall): send it anyway. Its source clock stays old, so the
        // receiver's mapped age refuses to apply it and retires it in order.
        // But one the peer refused is gone for good, and everything behind it waited for it until the session ended (the
        // first sessions between two PCs). Asked again with its true age: applied late, or retired in order.
        const bool again=pending.firstSent&&age>250;
        if(again&&(Config::Get().playerNoResend||now-pending.lastSent<kResendMs))continue;
        if(pending.lastSent&&now-pending.lastSent<100)continue;
        auto p=MakeState(pending.event.state,x.receiver.local,x.receiver.remote,now);
        p.kind=pw::Kind::Transition;p.revision=pending.event.revision;
        if(p.ageMs>kOrderedEventMaxAgeMs)p.ageMs=uint16_t(kOrderedEventMaxAgeMs); // codec bound only; capturedMs is unchanged
        // The highest revision ever sent: a retry of an older edge must not lower it. The receiver acknowledges only
        // its newest edge, and an acknowledgment above this mark is refused: every edge and equipment revision behind
        // it then waited for good (flare_client: 7 resent after 8, the ack of 8 refused).
        if(Send(p)){x.resends+=again;pending.lastSent=now;if(!pending.firstSent)pending.firstSent=now;x.transitionSent=(std::max)(x.transitionSent,p.revision);}
    }
}
// The host's copy of the client is constructed at the template's full HP; lane
// 1's first outcome would impose that on the client's loaded player (776 ->
// 1000 at CHSV01). Once, before that first outcome, the client's own HP from
// its Baseline replaces the default through the native commit in the copy's
// actor phase (NativePlayerHealthSeedCopy). Host outcomes stay the only HP
// authority afterwards. True once resolved (seeded, already equal, or refused
// with a reason: then lane 1 starts from the copy as before).
bool SeedPeerHealth(uint32_t now,uint32_t copyHealth,uint32_t copyMaximum){
    auto& x=playerStorage;auto& s=x.seed;
    if(s.done)return true;
    if(!s.startedAt)s.startedAt=now?now:1;
    if(s.queued){
        const auto native=NativePlayerHealthSeedRead();
        // The copy's actor phase has not run it yet. That phase expires it after
        // its own lease; one that never runs at all is bounded the same way here.
        if(native.queued&&int32_t(now-s.startedAt)<int32_t(session_timeouts::kNativeApplicationMs))return false;
        s.done=true;
        if(native.queued){s.reason="seed_copy_phase_never_ran";NativePlayerHealthSeedClear();}
        else{s.applied=native.applied;s.after=native.after;s.reason=native.state;}
    }else if(!x.peerMaximum){
        // Every client Baseline carries its HP; one without (its capture failed)
        // is followed by others. A stalled client delays admission, not this seed.
        if(int32_t(now-s.startedAt)<int32_t(session_timeouts::kPeerReceiptMs))return false;
        s.done=true;s.reason="client_baseline_health_unreported";
    }else if(x.peerMaximum!=copyMaximum||x.peerHealth>copyMaximum){s.done=true;s.reason="client_health_maximum_differs";}
    else if(x.peerHealth==copyHealth){s.done=s.applied=true;s.desired=s.before=s.after=copyHealth;s.reason="copy_already_at_client_health";}
    else{
        const char* queued=NativePlayerHealthSeedCopy(x.peerHealth,x.peerMaximum);
        s.desired=x.peerHealth;s.before=copyHealth;
        if(std::strcmp(queued,"queued")){s.done=true;s.reason=queued;}
        else{s.queued=true;s.reason="seed_queued_for_copy_actor_phase";return false;}
    }
    AIMP_INFO("player health: client HP seed on the host copy desired=%u before=%u after=%u maximum=%u applied=%d result=%s",
        s.desired,s.before,s.after,copyMaximum,s.applied,s.reason);
    return true;
}
void SendHealth(uint32_t now){
    auto& x=playerStorage;if(!x.host||x.host!=SteamTransport::Get().SelfSteamId())return;
    uint32_t captured[2]{},maximums[2]{};
    // Check both actors before emitting either lane. HP0 belongs to the staged
    // terminal exchange, including the frame before PollRemote sees death.
    for(unsigned lane=0;lane<2;++lane)
        if(!NativePlayerHealthCapture(lane==1,captured[lane],maximums[lane])||!captured[lane])return;
    // No outcome before the seed resolves; the next tick captures its result.
    if(!x.health[1].packet.revision&&!x.seed.done){SeedPeerHealth(now,captured[1],maximums[1]);return;}
    FriendSavesHealth(x.receiver.peer,captured[1],maximums[1]);
    for(unsigned lane=0;lane<2;++lane){
        auto& pending=x.health[lane];const auto health=captured[lane],maximum=maximums[lane];
        if(!pending.packet.revision||((pending.acked==pending.packet.revision)&&
           (pending.packet.health!=health||pending.packet.maximumHealth!=maximum))){
            const auto revision=pending.packet.revision+1,acked=pending.acked;pending={};pending.acked=acked;
            auto& p=pending.packet;p.kind=pw::Kind::Health;p.source=x.receiver.local;p.target=x.receiver.remote;p.revision=revision;
            p.healthLane=uint8_t(lane);p.health=health;p.maximumHealth=maximum;p.healthCapturedMs=now;
        }
        if(!SendReliable(pending,now,kApplicationAckMs)){
            AIMP_WARN("player channel: health outcome %u of lane %u unacknowledged for %u ms; still asking",pending.packet.revision,lane,now-pending.firstSent);pending.firstSent=now;}
    }
}
void Inject(pw::Packet p,uint32_t now,bool bootstrap,uint32_t at=0){
    auto& x=playerStorage;auto& r=playerReplay;
    p.source=x.receiver.remote;p.target=x.receiver.local;
    if(!bootstrap&&r.perceptionRequested&&p.kind==pw::Kind::Health){
        // Recorded HP belongs to the recorded client, not this host's NPC
        // encounter. Do not apply it, suppress host damage, or fabricate an ACK.
        ++r.ignoredSourceHealth;return;
    }
    const auto mapped=r.started+at-p.ageMs;
    if(bootstrap){
        p.kind=pw::Kind::Baseline;p.revision=p.equipmentRevision=0;p.input.sequence=++r.sequence;p.input.capturedMs=now;
        p.input.enabled=0;p.input.direction=0;p.input.lateral=p.input.forward=p.input.magnitude=0;std::memset(p.input.actions,0x10,41);p.ageMs=0;
    }else{
        // Preserve both the original capture age and the replay scheduler's
        // delay. An expired unreliable snapshot is loss, not a codec fault;
        // ordered actions must still fail instead of being dropped or renewed.
        // Ordered rows get the live receiver's ordered-event window.
        const auto age=now-mapped;
        if(p.kind==pw::Kind::State&&age>frame_window::SourceAge(pw::kStateSendFloorMs,frame_window::LocalFrameMs())){++r.dropped;return;}
        if(age>kOrderedEventMaxAgeMs){r.error="replay_ordered_packet_expired";PlayerChannelReplayStop();return;}
        if(pw::CarriesState(p.kind)){p.input.sequence+=r.sequenceOffset;p.input.capturedMs=mapped;}
        else if(p.kind==pw::Kind::Equipment)p.equipment.capturedMs=mapped;
        else if(p.kind==pw::Kind::Health)p.healthCapturedMs=mapped;
        else if(p.kind==pw::Kind::Medical)p.medical.sourceMs=mapped;
        p.ageMs=uint16_t(age);
    }
    p.input.generation=p.source.generation;
    uint8_t b[pw::MaxBytes];auto n=pw::Encode(p,b,sizeof(b));
    if(!n){r.error="replay_encode_failed";PlayerChannelReplayStop();return;}
    PlayerChannelReceive(ReplayPeer,b,n);
    if(!bootstrap&&p.kind==pw::Kind::Health&&!p.health&&p.healthLane==0&&x.healthReceived[0]==p.revision){
        r.terminalRevision=p.revision;r.terminalMaximum=p.maximumHealth;
    }
    if(!bootstrap&&r.faults&&r.cursor%7==0){PlayerChannelReceive(ReplayPeer,b,n);++r.duplicates;}
    if(!bootstrap&&r.faults&&r.hasPrevious&&r.cursor%11==0){uint8_t old[pw::MaxBytes];auto bytes=pw::Encode(r.previous,old,sizeof(old));PlayerChannelReceive(ReplayPeer,old,bytes);}
    r.previous=p;r.hasPrevious=true;
}
}
void PlayerChannelReset(){
    PlayerChannelRecordStop();PlayerChannelReplayStop();Revoke("disabled");playerStorage.helloAt=playerStorage.sentSequence=playerStorage.lastReceive=playerStorage.nextInputAt=playerStorage.lastAuthenticated=0;
    // An explicit reset ends a finished or abandoned terminal drain too: a host
    // that keeps its world admits a rejoining client into a fresh handshake.
    // Only `started` is cleared (PlayerChannelTick waits on it): the outcome
    // stays, or the next drain call re-enters on a disabled channel and turns a
    // completed drain into terminal_health_identity_unavailable. The next handshake clears the rest.
    if(!playerStorage.terminal.active)playerStorage.terminal.started=false;
}
void PlayerChannelRemove(uint64_t peer){if(playerStorage.receiver.peer==peer)Revoke("peer_left_restart_required");}
uint64_t PlayerChannelBoundPeer(){auto s=FullPlayerRemoteGetSnapshot();return s.active&&s.bound?s.peerId:0;}
uint32_t PlayerChannelInteractionWindowMs(){
    // Every caller judges a RELIABLE request or event (doors, pickups, hiding
    // heartbeats, hiding kills): the requester's movement lease plus one
    // retransmission on the measured path (net/frame_window.h). Unchanged at
    // ~0 ms round trip (the twins).
    return frame_window::ReliableWindowMs((std::max)(full_player_input::kMovementLeaseMs,playerStorage.receiver.leaseMs));
}
PlayerChannelClockSnapshot PlayerChannelClockRead(){
    const auto& r=playerStorage.receiver;PlayerChannelClockSnapshot s;
    s.ready=playerStorage.ready&&r.clockReady;s.later=r.clockLater;s.laterMs=r.clockLaterMs;s.leaseMs=r.leaseMs;
    s.windowMs=s.ready?PlayerChannelInteractionWindowMs():0;s.anchorOffset=s.ready?int32_t(r.clockSource-r.clockLocal):0;return s;
}
bool PlayerChannelAdmitInteraction(uint64_t peer,uint64_t sourceEpoch,
        uint32_t sourceMs,uint16_t declaredAge,uint32_t now,uint32_t* admittedAgeMs,uint32_t windowMs){
    // What the peer's player asks for depends on the peer's player alone: its copy here and its samples. peerHeld and peerScripted
    // are about OUR player (the peer reports that ITS copy of us is in a grab, a locker, a terminal) and are no reason to refuse:
    // with the host in a cupboard no door opened for the friend, no pickup was granted (5 of 5 openings).
    if(admittedAgeMs)*admittedAgeMs=0;
    if(!windowMs)windowMs=PlayerChannelInteractionWindowMs();
    const auto& x=playerStorage;
    const auto native=FullPlayerRemoteGetSnapshot();
    const bool replayInput=playerReplay.settled&&!playerReplay.finished&&ReplayNativeReady(native,FullPlayerEquipmentRead());
    if(!peer||!sourceEpoch||!x.ready||(!replayInput&&(!x.captureArmed||!x.baselineAcked))||x.terminal.started||
       !x.receiver.bound||x.receiver.restartRequired||
       !x.receiver.baselineReceived||!x.receiver.clockReady||
       peer!=x.receiver.peer||sourceEpoch!=x.receiver.remote.session||
       x.receiver.local.generation!=CharacterSpawnGeneration())return false;
    if(!native.active||!native.bound||!native.baseline||!native.verified||native.restartRequired||
       native.inputRevoked||native.pairedHeld||native.scriptedHeld||native.peerId!=peer||native.epoch!=sourceEpoch||
       native.generation!=x.receiver.local.generation)return false;
    // Interaction traffic cannot establish or adjust the movement clock, revive
    // stale native input, or keep a disconnected player alive. A delayed reliable
    // request retains its original mapped source time even after newer states.
    const auto mappedDelay=int64_t(int32_t(now-x.receiver.clockLocal))-
        int64_t(int32_t(sourceMs-x.receiver.clockSource));
    if(mappedDelay< -250||mappedDelay>int64_t(windowMs))return false;
    auto clock=x.receiver;
    if(!clock.MapAge(sourceMs,declaredAge,now,windowMs)||clock.acceptedAge>windowMs)return false;
    if(admittedAgeMs)*admittedAgeMs=clock.acceptedAge;
    return true;
}
bool PlayerChannelAdmitScriptedState(uint64_t peer,uint64_t sourceEpoch,uint32_t sourceMs,uint16_t declaredAge,uint32_t now,uint32_t* admittedAge,bool terminalHiding,uint32_t windowMs){
    if(admittedAge)*admittedAge=0;if(!windowMs)windowMs=PlayerChannelInteractionWindowMs();
    const auto& x=playerStorage;const auto n=FullPlayerRemoteGetSnapshot();
    const bool terminal=terminalHiding&&NativePlayerHealthTerminalDrainActive()&&n.bound&&n.verified&&!n.active&&
        n.restartRequired&&!n.nativeDestroyDispatched&&!std::strcmp(n.reason,"player_death_restart_required");
    if(!x.ready||(x.terminal.started&&!terminal)||!x.receiver.bound||!x.receiver.baselineReceived||!x.receiver.clockReady||
       x.receiver.restartRequired||peer!=x.receiver.peer||sourceEpoch!=x.receiver.remote.session||
       CharacterSpawnGeneration()!=x.receiver.local.generation||!n.bound||!n.verified||
       (!terminal&&(!n.active||n.restartRequired||n.inputRevoked||n.pairedHeld))||
       n.peerId!=peer||n.epoch!=sourceEpoch||n.generation!=x.receiver.local.generation)return false;
    const auto delay=int64_t(int32_t(now-x.receiver.clockLocal))-int64_t(int32_t(sourceMs-x.receiver.clockSource));
    if(delay< -250||delay>int64_t(windowMs))return false;auto copy=x.receiver;
    if(!copy.MapAge(sourceMs,declaredAge,now,windowMs)||copy.acceptedAge>windowMs)return false;
    if(admittedAge)*admittedAge=copy.acceptedAge;return true;
}
bool PlayerChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||pw::Get(data,4)!=pw::Magic)return false;
    auto& x=playerStorage;pw::Packet p;
    if(!x.ready||!x.receiver.peer||sender!=x.receiver.peer||!pw::Decode(data,size,p)){++x.rejected;return true;}
    const uint32_t now=GetTickCount();
    if(p.kind==pw::Kind::Hello){pw::Packet ack;ack.kind=pw::Kind::Ack;ack.source=x.receiver.local;ack.target=p.source;Send(ack);return true;}
    if(p.kind==pw::Kind::Ack){
        const bool wasBound=x.receiver.bound;
        if(!x.receiver.Acknowledge(sender,p)){++x.rejected;if(x.receiver.restartRequired)Revoke("peer_restarted_restart_required");}
        else{x.lastAuthenticated=now;if(!wasBound)x.state="awaiting_native_baseline";}
        return true;
    }
    if(x.terminal.started&&p.kind!=pw::Kind::Health&&p.kind!=pw::Kind::HealthApplied&&p.kind!=pw::Kind::HealthDrainComplete){++x.rejected;return true;}
    if(p.kind==pw::Kind::HealthDrainComplete){
        if(!x.receiver.Matches(sender,p)||sender!=x.host||p.revision!=x.terminal.received[0]||p.holdRevision!=x.terminal.received[1]){++x.rejected;return true;}
        const auto a=NativePlayerHealthRead(true),b=NativePlayerHealthRead(false);
        if(a.failed||b.failed||a.appliedRevision!=p.revision||b.appliedRevision!=p.holdRevision){++x.rejected;return true;}
        if(!SealRemoteDeath(FullPlayerDeathSealKind::ClientSealed,p.revision,p.holdRevision,0,a.current)){++x.rejected;return true;}
        x.terminal.complete=true;x.terminal.active=false;x.terminal.state="final_host_outcomes_sealed";x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::Applied){
        if(x.receiver.Matches(sender,p)){x.baselineAcked=true;x.lastAuthenticated=now;}
        else ++x.rejected;
        return true;
    }
    if(p.kind==pw::Kind::PairedHold){
        if(!x.receiver.Matches(sender,p)||p.revision<x.peerHoldRevision||
           (p.revision==x.peerHoldRevision&&p.pairedHeld!=x.peerHeld)){++x.rejected;return true;}
        x.lastAuthenticated=now;
        if(p.revision>x.peerHoldRevision){
            if(p.pairedHeld&&!x.peerHeld)x.peerHoldSince=x.equipmentPauseTick=now;
            if(!p.pairedHeld&&x.peerHeld){
                if(x.equipment.firstSent)x.equipment.firstSent+=now-x.equipmentPauseTick;for(auto& f:x.equipmentFlight)f.firstSent+=now-x.equipmentPauseTick;
                x.equipmentPauseTick=0;
            }
            x.peerHeld=p.pairedHeld;x.peerHoldRevision=p.revision;
        }
        return true;
    }
    if(p.kind==pw::Kind::ScriptedHold){
        if(!x.receiver.Matches(sender,p)||p.revision<x.peerScriptedRevision||
           (p.revision==x.peerScriptedRevision&&p.pairedHeld!=x.peerScripted)|| (p.pairedHeld&&x.peerHeld)){
            ++x.rejected;return true;
        }
        if(p.pairedHeld&&!x.peerScripted)x.equipmentPauseTick=now;
        if(!p.pairedHeld&&x.peerScripted){if(x.equipment.firstSent)x.equipment.firstSent+=now-x.equipmentPauseTick;for(auto& f:x.equipmentFlight)f.firstSent+=now-x.equipmentPauseTick;x.equipmentPauseTick=0;}
        x.peerScripted=p.pairedHeld;x.peerScriptedRevision=p.revision;x.peerScriptedAt=now;x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::TransitionApplied||p.kind==pw::Kind::TransitionRetired){
        if(!x.receiver.Matches(sender,p)||p.revision>x.transitionSent){++x.rejected;return true;}
        x.lastAuthenticated=now;
        if(p.kind==pw::Kind::TransitionRetired)x.transitionRetired=(std::max)(x.transitionRetired,p.revision);
        else x.transitionAppliedAck=(std::max)(x.transitionAppliedAck,p.revision);
        x.transitionAcked=(std::max)(x.transitionAcked,p.revision);
        while(!x.transitions.empty()&&x.transitions.front().event.revision<=p.revision)x.transitions.pop_front();
        return true;
    }
    if(p.kind==pw::Kind::EquipmentApplied){
        if(!x.receiver.Matches(sender,p)||!p.revision||int32_t(p.revision-x.equipment.packet.revision)>0){++x.rejected;return true;}
        if(!x.equipment.acked||int32_t(p.revision-x.equipment.acked)>0)x.equipment.acked=p.revision;
        x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::HealthApplied){
        auto& pending=x.health[p.healthLane];
        if(!x.receiver.Matches(sender,p)||x.host!=SteamTransport::Get().SelfSteamId()||p.revision!=pending.packet.revision||
           p.health!=pending.packet.health||p.maximumHealth!=pending.packet.maximumHealth||p.terminalHealth!=pending.packet.terminalHealth){++x.rejected;return true;}
        pending.acked=p.revision;x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::MedicalApplied){
        if(!x.receiver.Matches(sender,p)||p.revision!=x.medical.packet.revision||
           !FullPlayerHealSame(p.medical,x.medical.packet.medical)){++x.rejected;return true;}
        if(x.medical.acked!=p.revision&&!FullPlayerHealSourceAck(p.revision))++x.rejected;   // its journal went with an older link
        x.medical.acked=p.revision;x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::Medical){
        if(!x.receiver.Matches(sender,p)||!x.receiver.baselineReceived){++x.rejected;return true;}
        if(p.revision<=x.medicalReceived){
            if(p.revision==x.medicalReceived&&!FullPlayerHealSame(p.medical,x.medicalIncoming.medical))++x.rejected;   // never applied twice
            else NativeAcknowledgments(now);return true;
        }
        if(!x.receiver.clockReady){++x.rejected;return true;}   // its sender repeats it
        if(!x.medicalAdmitted)PassMedical("medical_use_overtaken");
        x.medicalReceived=p.revision;x.medicalIncoming=p;x.medicalAt=now;x.medicalAdmitted=false;
        x.medicalAuthority=playerReplay.playing?ReplayHostCurrent():x.host==SteamTransport::Get().SelfSteamId();
        ++x.received;x.lastAuthenticated=now;AdmitMedical(now);return true;
    }
    if(p.kind==pw::Kind::Health){
        if(!x.receiver.Matches(sender,p)||!x.receiver.baselineReceived||sender!=x.host){++x.rejected;return true;}
        auto& revision=x.healthReceived[p.healthLane];
        if(p.revision<=revision){NativeAcknowledgments(now);return true;}
        const auto native=FullPlayerRemoteGetSnapshot();
        if(p.terminalHealth&&native.restartRequired&&!std::strcmp(native.reason,"player_death_restart_required"))
            NativePlayerHealthBeginTerminalDrain(x.receiver.peer,x.receiver.remote.session,x.receiver.local.generation);
        // A marked final snapshot can explicitly supersede the one outstanding
        // earlier normal outcome. No arbitrary gaps or ordinary supersession.
        const bool next=p.revision==revision+1||(p.terminalHealth&&p.revision==revision+2);
        if(!next||(x.terminal.received[p.healthLane]&&p.revision!=x.terminal.received[p.healthLane])||
           !x.receiver.MapAge(p.healthCapturedMs,p.ageMs,now,kOrderedEventMaxAgeMs)||
           !NativePlayerHealthSubmit(p.healthLane==0,sender,p.source.session,x.receiver.local.generation,p.revision,p.health)){
            ++x.rejected;return true;
        }
        if(p.terminalHealth){
            if(!x.terminal.started){x.terminal.started=x.terminal.active=true;x.terminal.startedAt=now;x.terminal.state="receiving_final_host_outcomes";}
            x.terminal.received[p.healthLane]=p.revision;x.terminal.incoming[p.healthLane]=p;
        }
        revision=p.revision;++x.received;x.lastReceive=x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::Equipment){
        if(!x.receiver.Matches(sender,p)||!x.receiver.baselineReceived){++x.rejected;return true;}
        if(p.revision<=x.equipmentReceived){NativeAcknowledgments(now);return true;}
        if(x.equipmentQueue.size()>=2*kEquipmentWindow){++x.rejected;return true;}   // its sender stops at kEquipmentWindow
        x.equipmentQueue.push_back({p,now});x.equipmentQueuePeak=(std::max)(x.equipmentQueuePeak,uint32_t(x.equipmentQueue.size()));EquipmentPump();
        // Host: the friend's own inventory, kept past its copy for its next fresh image ([net] rejoin_inventory).
        if(sender!=x.host){RejoinInventoryNote(sender,p.equipment);FriendSavesNote(sender,p.equipment);}
        x.equipmentReceived=p.revision;x.equipmentSource=p.equipment.capturedMs;++x.received;x.lastReceive=x.lastAuthenticated=now;return true;
    }
    if(p.kind==pw::Kind::Transition){
        if(!x.receiver.Matches(sender,p)){++x.rejected;return true;}
        if(p.revision<=x.receiver.transitionRevision){NativeAcknowledgments(now);return true;}
        if(!x.edgeQueue.empty()&&p.revision<=x.edgeQueue.back().packet.revision)return true;   // asked again while it waits here
        // A gap: the transport keeps the order, so the missing one was refused; its sender asks for everything from there again.
        if(p.revision!=(x.edgeQueue.empty()?x.receiver.transitionRevision:x.edgeQueue.back().packet.revision)+1){++x.rejected;return true;}
        if(x.edgeQueue.size()>=1024){++x.rejected;return true;}
        x.edgeQueue.push_back({p,now});EdgePump();return true;
    }
    if(pw::RetiresInput(p.kind)){
        if(x.receiver.Matches(sender,p)&&p.revision<=x.receiver.transitionRevision){NativeAcknowledgments(now);return true;}
        auto candidate=x.receiver;
        const bool scripted=p.kind==pw::Kind::ScriptedRetireRequest;
        // An older hold's token too: the sender keeps the one it first answered, and on a slow link the next hold can begin first.
        const bool token=p.holdRevision&&(scripted?(p.holdRevision<=x.nativeScriptedRevision&&now-x.nativeScriptedAt<=kPeerTimeoutMs):
            (p.holdRevision<=x.nativeHoldRevision&&now-x.nativeHoldAt<=kPeerTimeoutMs));
        if(token&&candidate.RetireRevision(sender,p)&&FullPlayerRemoteRetireTransition(sender,p.source.session,x.receiver.local.generation,p.revision,true)){
            x.receiver=candidate;++x.received;x.lastReceive=x.lastAuthenticated=now;
        }else ++x.rejected;
        return true;
    }
    // The movement lease follows the peer's measured frame and our own
    // (net/frame_window.h); at 20+ fps on both ends it is the 250 ms floor.
    if(!x.receiver.Accept(sender,p,now,frame_window::LocalFrameMs())){++x.rejected;x.arrivals.Refused("late, out of order or of another life");return true;}
    frame_window::PublishPeer(x.receiver.peerFrames.Max(),x.receiver.peerAges.Max());
    // The client's own HP, until the seed has consumed one (host only).
    if(p.kind==pw::Kind::Baseline&&p.maximumHealth&&!x.seed.queued&&!x.seed.done&&x.host==SteamTransport::Get().SelfSteamId()){
        x.peerHealth=p.health;x.peerMaximum=p.maximumHealth;x.peerHealthAt=now;}
    auto native=FullPlayerRemoteGetSnapshot();
    if(!native.active&&!FullPlayerRemoteBegin(sender,p.source.session,x.receiver.local.generation)){x.state="native_begin_refused";++x.rejected;return true;}
    FullPlayerRemoteState s;s.input=p.input;s.rootValid=p.rootValid;s.transitionRevision=p.revision;s.equipmentRevision=p.equipmentRevision;std::copy(p.root,p.root+3,s.root);
    if(FullPlayerRemoteReceive(sender,p.source.session,x.receiver.local.generation,s,now-x.receiver.acceptedAge,x.receiver.leaseMs)){++x.received;x.arrivals.Took(now);x.lastReceive=x.lastAuthenticated=now;x.state="native_receiver_active";}
    else{++x.rejected;x.arrivals.Refused(native.pairedHeld||native.scriptedHeld?"the copy is held by an animation":"too old, or not the next one");x.state="native_ingress_refused";}
    return true;
}
bool PlayerChannelDrainTerminalHealth(uint64_t host){
    auto& x=playerStorage;auto& terminal=x.terminal;const uint32_t now=GetTickCount();
    const auto native=FullPlayerRemoteGetSnapshot();
    const bool death=native.restartRequired&&!std::strcmp(native.reason,"player_death_restart_required");
    if(!terminal.started&&!death)return false;
    if(terminal.complete||terminal.timedOut||terminal.failed)return false;
    if(!x.ready||!x.receiver.bound||!host||x.host!=host||native.peerId!=x.receiver.peer||
       native.epoch!=x.receiver.remote.session||native.generation!=x.receiver.local.generation||
       CharacterSpawnGeneration()!=x.receiver.local.generation||!native.verified){
        terminal.active=false;terminal.failed=true;terminal.state="terminal_health_identity_unavailable";
        AIMP_WARN("player channel: terminal drain identity unavailable ready=%d bound=%d host=%d hostMatch=%d peer=%d epoch=%d gen=%d/%d spawnGen=%u verified=%d state=%s",
            x.ready,x.receiver.bound,host!=0,x.host==host,native.peerId==x.receiver.peer,native.epoch==x.receiver.remote.session,
            native.generation,x.receiver.local.generation,CharacterSpawnGeneration(),native.verified,x.state?x.state:"");
        return false;
    }
    if(!terminal.started){terminal.started=terminal.active=true;terminal.startedAt=now;terminal.state="draining_final_host_outcomes";}
    if(!terminal.sourceStopped){
        FullPlayerCaptureTransitions(false);x.captureArmed=false;x.transitions.clear();
        if(!FullPlayerRemoteNeutralizeTerminal(x.receiver.peer,x.receiver.remote.session,x.receiver.local.generation)){
            terminal.active=false;terminal.failed=true;terminal.state="terminal_native_input_revoke_refused";return false;
        }
        terminal.sourceStopped=true;
    }
    if(now-terminal.startedAt>=5000){terminal.active=false;terminal.failed=terminal.timedOut=true;
        terminal.state=terminal.earlyZeroMask?"terminal_health_timeout_after_early_death":"terminal_health_ack_timeout";return false;}
    const bool leased=death&&NativePlayerHealthBeginTerminalDrain(x.receiver.peer,x.receiver.remote.session,x.receiver.local.generation);
    const bool authority=host==SteamTransport::Get().SelfSteamId();
    if(authority){
        if(!terminal.captured){
            uint32_t value[2]{},maximum[2]{};
            if(!leased||!NativePlayerHealthCapture(false,value[0],maximum[0])||!NativePlayerHealthCapture(true,value[1],maximum[1]))return true;
            for(unsigned lane=0;lane<2;++lane){
                auto& pending=x.health[lane];const auto previous=pending.packet.revision;
                if(previous==UINT32_MAX){terminal.active=false;terminal.failed=true;terminal.state="terminal_health_revision_exhausted";return false;}
                if(previous&&!pending.packet.health&&pending.firstSent)terminal.earlyZeroMask|=uint8_t(1u<<lane);
                terminal.superseded[lane]=pending.acked!=previous?previous:0;
                const auto acked=pending.acked;pending={};pending.acked=acked;
                auto& packet=pending.packet;packet.kind=pw::Kind::Health;packet.source=x.receiver.local;packet.target=x.receiver.remote;
                packet.revision=previous+1;packet.healthLane=uint8_t(lane);packet.health=value[lane];packet.maximumHealth=maximum[lane];
                packet.healthCapturedMs=now;packet.terminalHealth=true;terminal.finalRevision[lane]=packet.revision;
            }
            terminal.captured=true;
        }
        // Damage can continue in native phases while the drain waits. Never
        // seal the frozen terminal snapshot if either source actor changed.
        uint32_t current[2]{},maximum[2]{};
        for(unsigned lane=0;lane<2;++lane){
            if(!NativePlayerHealthCapture(lane==1,current[lane],maximum[lane]))return true;
            if(current[lane]!=x.health[lane].packet.health||maximum[lane]!=x.health[lane].packet.maximumHealth){
                terminal.active=false;terminal.failed=true;terminal.state="terminal_source_health_changed";return false;
            }
        }
        bool positivesAcknowledged=true;
        for(auto& pending:x.health)if(pending.packet.health){
            SendReliable(pending,now,kApplicationAckMs);
            positivesAcknowledged&=pending.acked==pending.packet.revision;
        }
        if(!positivesAcknowledged){terminal.state="waiting_final_positive_health_readback";NativeAcknowledgments(now);return true;}
        terminal.state="waiting_final_death_readback";
        for(unsigned lane=0;lane<2;++lane)if(!x.health[lane].packet.health){
            auto& pending=x.health[lane];
            if(!terminal.zeroArmed[lane]){
                // This is its first send, backed by the fresh native HP0
                // capture above. Waiting for positive readback never makes an
                // old queued packet look fresh or extends the five-second cap.
                pending.packet.healthCapturedMs=now;terminal.zeroArmed[lane]=true;
            }
            SendReliable(pending,now,kApplicationAckMs);
        }
        if(x.health[0].acked==terminal.finalRevision[0]&&x.health[1].acked==terminal.finalRevision[1]){
            if(!SealRemoteDeath(FullPlayerDeathSealKind::HostAcknowledged,terminal.finalRevision[0],terminal.finalRevision[1],1,x.health[1].packet.health)){
                terminal.state="terminal_dead_identity_seal_refused";terminal.failed=true;terminal.active=false;return false;}
            pw::Packet seal;seal.kind=pw::Kind::HealthDrainComplete;seal.source=x.receiver.local;seal.target=x.receiver.remote;
            seal.revision=terminal.finalRevision[0];seal.holdRevision=terminal.finalRevision[1];
            if(Send(seal)){terminal.active=false;terminal.complete=true;terminal.state="final_host_outcomes_acknowledged";return false;}
        }
    }else if(leased){
        // A first lane can cause native death between receipt and the next
        // native phase. Retry only the same pinned absolute terminal outcome
        // under its fixed native lease; no packet clock/input lease is changed.
        for(unsigned lane=0;lane<2;++lane)if(terminal.received[lane]){
            const auto applied=NativePlayerHealthRead(lane==0);
            if(applied.appliedRevision!=terminal.received[lane]){
                const auto& packet=terminal.incoming[lane];
                NativePlayerHealthSubmit(lane==0,host,x.receiver.remote.session,x.receiver.local.generation,packet.revision,packet.health);
            }
        }
    }
    NativeAcknowledgments(now);return true;
}
bool PlayerChannelSealRetiredDeadCopy(){
    FullPlayerNativeContext owner;if(!FullPlayerCopyContext(owner,false))return false;
    uint32_t health=0;__try{health=*reinterpret_cast<const uint32_t*>(owner.body+0x33C);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    if(health&0xFFFF)return true; // alive: the ordinary retirement applies
    const auto remote=FullPlayerRemoteGetSnapshot();
    FullPlayerDeathSeal seal;seal.kind=FullPlayerDeathSealKind::HostRetiredPeer;
    seal.peer=remote.peerId;seal.epoch=remote.epoch;seal.generation=remote.generation;
    const bool sealed=FullPlayerDeathRetirementSeal(owner,seal);
    AIMP_WARN("player channel: dead copy id=%u generation=%u sealed for retirement by the host (peer retired): %s",
        owner.id,owner.generation,sealed?"sealed":"refused");
    return sealed;
}
bool PlayerChannelTerminalSettled(){const auto& t=playerStorage.terminal;return t.complete||t.failed||t.timedOut;}
const char* PlayerChannelTerminalState(){return playerStorage.terminal.state?playerStorage.terminal.state:"";}
void PlayerChannelTick(const uint64_t* admitted,unsigned count,bool ingressReady,uint64_t host,bool gameplayInput){
    auto& x=playerStorage;x.realPeers=count;
    if(x.terminal.started)return;
    if(playerReplay.playing){if(count){playerReplay.error="real_peer_joined";PlayerChannelReplayStop();}return;}
    if(!ingressReady||count!=1||!admitted||!admitted[0]){if(x.ready)Revoke(count>1?"two_players_only":"load_barrier");return;}
    FullPlayerRemoteSetGameplayReady(gameplayInput);
    const auto generation=CharacterSpawnGeneration();if(!generation)return;
    if(x.ready&&(x.receiver.peer!=admitted[0]||x.receiver.local.generation!=generation||x.host!=host)){Revoke("lifetime_changed_restart_required");return;}
    if(!x.ready){
        if(FullPlayerRemoteGetSnapshot().restartRequired){x.state="native_restart_required";return;}
        if(!FullPlayerCopyInstall()){x.state="native_source_hook_unavailable";return;}
        x.receiver.Begin(admitted[0],{Nonce(),generation});x.ready=true;x.helloAt=x.sentSequence=x.lastReceive=x.nextInputAt=x.lastAuthenticated=0;x.state="handshake";
        x.baselineAcked=false;x.appliedAt=0;x.equipmentWaived=false;
        x.host=host;x.captureArmed=false;x.transitions.clear();x.equipment={};x.equipmentFlight.clear();x.equipmentQueue.clear();x.edgeQueue.clear();x.health[0]=x.health[1]={};x.terminal={};
        x.medical={};x.medicalIncoming={};x.medicalReceived=x.medicalAckAt=x.medicalAt=0;x.medicalAdmitted=true;
        if(!FullPlayerHealSourceBegin(generation))AIMP_WARN("player channel: medkit uses are not synchronised (%s)",FullPlayerHealRead().reason);
        x.transitionSent=x.transitionAcked=x.transitionAckAt=x.equipmentAckAt=x.equipmentReceived=x.equipmentSource=0;
        x.healthReceived[0]=x.healthReceived[1]=x.healthAckAt[0]=x.healthAckAt[1]=0;
        x.equipmentApplied=x.healthApplied[0]=x.healthApplied[1]=0;
        x.transitionRetired=x.transitionAppliedAck=x.retiredAckAt=x.transitionStale=x.holdRevision=x.holdSentAt=x.peerHoldRevision=x.peerHoldSince=x.equipmentPauseTick=0;x.sentHeld=x.peerHeld=false;
        x.nativeHoldRevision=x.nativeHoldAt=0;
        x.scriptedRevision=x.scriptedSentAt=x.peerScriptedRevision=x.peerScriptedAt=x.nativeScriptedRevision=x.nativeScriptedAt=0;
        x.sentScripted=x.peerScripted=false;x.holdDoubted=x.overflowTold=false;
        x.peerHealth=x.peerMaximum=x.peerHealthAt=0;x.seed={};NativePlayerHealthSeedClear();
        FullPlayerCaptureTransitions(false);
    }
    // A hidden source keeps its State stream alive only for a peer being admitted.
    FullPlayerSourceHiddenAdmission(x.receiver.bound&&!gameplayInput);
    const uint32_t now=GetTickCount();
    if(x.peerHeld||x.peerScripted){
        if(x.equipment.firstSent)x.equipment.firstSent+=now-x.equipmentPauseTick;for(auto& f:x.equipmentFlight)f.firstSent+=now-x.equipmentPauseTick;
        x.equipmentPauseTick=now;
    }
    if(x.receiver.bound){NativeAcknowledgments(now);if(x.baselineAcked)SendHealth(now);if(!x.ready)return;}
    if(gameplayInput&&x.captureArmed&&x.receiver.bound&&x.baselineAcked){SendMedical(now);if(!x.ready)return;}
    if(gameplayInput&&x.receiver.bound&&x.baselineAcked&&!x.captureArmed){
        FullPlayerEquipmentState initial;
        if(FullPlayerEquipmentCapture(initial,now)&&QueueEquipment(initial,now)){
            // Discard every pre-commit edge. The next native capture establishes
            // a new source journal/clock; no cached sample is retimestamped.
            FullPlayerCaptureTransitions(true);x.captureArmed=true;
        }
    }
    // Until the peer's answer binds this player the greeting goes out ten times a second: the peer drops everything before its own
    // ingress opens, so the first greeting of whoever is ready first is lost. Asked again only after a second, that second was all of
    // the 1.15 s between "playing" and the partner's body (both logs: opened 36 ms apart, bound one second later).
    if(!x.helloAt||now-x.helloAt>=(x.receiver.bound?1000u:kHelloUnboundMs)){pw::Packet h;h.source=x.receiver.local;Send(h);x.helloAt=now;}
    FullPlayerRemoteState state;
    // The newest native capture is up to one frame old here (captured in the
    // update, sent from Present): 100 ms at 15+ fps, one and a half measured
    // frames below that. Older means our own stall; never re-timed.
    const auto sendAge=frame_window::SourceAge(pw::kStateSendFloorMs,frame_window::LocalFrameMs());
    if(x.receiver.bound&&x.arrivalsEvery.Due(now)){
        const auto& a=x.arrivals;
        AIMP_INFO("player samples, last minute: %.1f a second, longest gap %u ms, %u gaps over 100 ms, %u over 250 ms; refused %u%s%s",
            a.n*1000.f/copy_minute::kMs,a.longest,a.over100,a.over250,a.refused,a.refused?", the last one: ":"",a.why);
        x.arrivals.Clear();}
    if(x.receiver.bound&&(!x.nextInputAt||int32_t(now-x.nextInputAt)>=0)&&
       FullPlayerCaptureLocalState(state,now,sendAge)&&state.input.sequence!=x.sentSequence){
        // Movement stays at configured cadence; action transitions have their
        // own ordered reliable journal captured by the native source hook.
        const auto configured=Config::Get().sendRateHz;
        const auto hz=configured>0?(std::clamp)(configured,10,60):20;
        x.nextInputAt=Config::Get().evenSendRate?frame_window::NextDue(x.nextInputAt,now,uint32_t((1000+hz-1)/hz)):now+uint32_t((1000+hz-1)/hz);
        auto packet=MakeState(state,x.receiver.local,x.receiver.remote,now);
        if(!gameplayInput||!x.captureArmed){
            packet.input.enabled=0;packet.input.direction=0;packet.input.lateral=packet.input.forward=packet.input.magnitude=0;
            std::memset(packet.input.actions,0x10,41);packet.revision=0;
        }
        if(!x.baselineAcked){packet.kind=pw::Kind::Baseline;packet.revision=0;
            // This player's own loaded HP: the host seeds its copy of us with it.
            uint32_t health=0,maximum=0;
            if(NativePlayerHealthCapture(false,health,maximum)&&health&&maximum<=65535){packet.health=health;packet.maximumHealth=maximum;}
        }
        if(Send(packet))x.sentSequence=state.input.sequence;
    }
    if(x.receiver.bound&&x.baselineAcked){
        if(!gameplayInput||!x.captureArmed){
            FullPlayerEquipmentState initial;
            if(FullPlayerEquipmentCapture(initial,now))QueueEquipment(initial,now);
        }else SendTransitions(now);
        if(!x.ready)return;
    }
    if(x.receiver.bound&&FullPlayerRemoteGetSnapshot().baseline&&(!x.appliedAt||now-x.appliedAt>=1000)){
        pw::Packet applied;applied.kind=pw::Kind::Applied;applied.source=x.receiver.local;applied.target=x.receiver.remote;
        if(Send(applied))x.appliedAt=now;
    }
    // The ordinary native input producer pauses during a legitimate grab.
    // Nonce/epoch-matched control replies keep the peer alive independently;
    // they never touch source clocks, input leases or the paired hold deadline.
    if(x.receiver.bound&&now-x.lastAuthenticated>kPeerTimeoutMs)Revoke("peer_timeout_restart_required");
}
void PlayerChannelWaiveEquipment(){playerStorage.equipmentWaived=true;}
PlayerChannelAdmissionSnapshot PlayerChannelAdmissionRead(){
    const auto& x=playerStorage;PlayerChannelAdmissionSnapshot s;
    s.host=x.host;s.peer=x.receiver.peer;s.localEpoch=x.receiver.local.session;s.peerEpoch=x.receiver.remote.session;
    s.generation=x.receiver.local.generation;s.peerGeneration=x.receiver.remote.generation;s.bound=x.ready&&x.receiver.bound;s.state=x.state;
    const auto native=FullPlayerRemoteGetSnapshot();const auto equipment=FullPlayerEquipmentRead();
    s.failed=native.restartRequired||equipment.failed;
    // Offline replay has no second native player to acknowledge our observer.
    // Its exact receiver/context/equipment proof is separate from peer Applied.
    s.replayPhysical=ReplayNativeReady(native,equipment);
    // A verified copy the peer's hiding holds (it joined while the peer hides: twin
    // rejoin_host_hidden) has its body in the authored cupboard, not on a physical
    // baseline; the hold itself requires the earlier verified binding.
    s.physical=native.active&&native.bound&&native.verified&&(native.baseline||native.scriptedHeld)&&(x.baselineAcked||s.replayPhysical);
    s.equipmentLocal=equipment.appliedRevision&&equipment.appliedRevision==equipment.revision&&!equipment.pending&&
        equipment.peer==s.peer&&equipment.epoch==s.peerEpoch&&equipment.generation==s.generation&&!equipment.failed;
    s.equipmentPeer=x.equipment.acked&&x.equipment.acked==x.equipment.packet.revision;
    if(x.host==SteamTransport::Get().SelfSteamId())s.health=x.health[0].acked&&x.health[1].acked&&
        x.health[0].acked==x.health[0].packet.revision&&x.health[1].acked==x.health[1].packet.revision;
    else{
        const auto local=NativePlayerHealthRead(false),remote=NativePlayerHealthRead(true);
        s.failed|=local.failed||remote.failed;
        s.health=local.active&&remote.active&&local.appliedRevision&&remote.appliedRevision&&
            !local.pending&&!remote.pending&&local.appliedRevision==local.revision&&remote.appliedRevision==remote.revision&&
            local.authority==x.host&&remote.authority==x.host&&local.epoch==s.peerEpoch&&remote.epoch==s.peerEpoch&&
            local.generation==s.generation&&remote.generation==s.generation;
    }
    // Without the equipment the friend comes in all the same (Session, joinable_policy.h kEquipmentPatienceMs): it follows by itself.
    s.waived=x.equipmentWaived&&!(s.equipmentLocal&&s.equipmentPeer);
    s.ready=s.bound&&s.physical&&((s.equipmentLocal&&s.equipmentPeer)||s.waived)&&s.health&&!s.failed;
    // Twin testbed skew (net/admission_skew.h): inert unless Session selected
    // the native stage while AIMP_TWIN is active. Keyed by this player epoch.
    if(s.ready&&!admission_skew::Gate(admission_skew::Stage::Native,true,s.localEpoch^(uint64_t(s.generation)<<32),GetTickCount())){
        s.ready=false;s.held=true;
    }
    return s;
}
bool PlayerChannelGameplayOpen(){
    auto& x=playerStorage;
    if(!x.ready||!x.receiver.bound||x.terminal.started||!PlayerChannelAdmissionRead().ready)return false;
    if(x.captureArmed)return true;
    FullPlayerEquipmentState current;
    if((!FullPlayerEquipmentCapture(current,GetTickCount())||current.revision!=x.equipment.acked)&&!x.equipmentWaived)return false;
    FullPlayerCaptureTransitions(true);x.captureArmed=true;
    return true;
}
void PlayerChannelLocalTick(){
    auto& r=playerReplay;const uint32_t now=GetTickCount();
    if(r.recording){
        if(r.generation!=CharacterSpawnGeneration()||now-r.started>player_replay::LimitMs||r.recorded==player_replay::MaxRecords){PlayerChannelRecordStop();return;}
        if(r.terminalRecorded){
            uint32_t health=0,maximum=0;
            if(!NativePlayerHealthCapture(false,health,maximum)||health||maximum!=r.healthMaximum||now-r.terminalRecordedAt>=5000){
                r.error="record_terminal_health_changed_or_timeout";PlayerChannelRecordStop();
            }
            return;
        }
        const auto write=[&](const pw::Packet& p){
            if(r.recorded==player_replay::MaxRecords||!player_replay::Write(r.file,now-r.started,p))return false;
            ++r.recorded;r.durationMs=now-r.started;return true;
        };
        const auto equipment=[&](const FullPlayerEquipmentState& state){
            if(state.revision==r.equipmentRecorded)return true;
            if(!state.revision||state.revision<r.equipmentRecorded||!write(EquipmentPacket(state,{1,r.generation},{2,r.generation},now)))return false;
            r.equipmentRecorded=state.revision;r.recordedEquipment.push_back(state);
            if(r.recordedEquipment.size()>128)r.recordedEquipment.pop_front();return true;
        };
        unsigned medicalCount=0;
        const auto medical=[&](uint32_t required){
            FullPlayerHealEvent event;FullPlayerEquipmentState before;
            while(FullPlayerHealCaptureSource(event,&before)){
                if(event.afterTransitionRevision>r.transitionRecorded)break; // A newer native source publication waits for its journal row.
                if(++medicalCount>16||event.revision!=r.medicalRecorded+1||before.afterMedicalRevision>r.medicalRecorded||!equipment(before))return false;
                pw::Packet packet;packet.kind=pw::Kind::Medical;packet.source={1,r.generation};packet.target={2,r.generation};
                packet.revision=event.revision;packet.medical=event;packet.ageMs=uint16_t((std::min)(now-event.sourceMs,65535u));
                if(!write(packet)||!FullPlayerHealSourceAck(event.revision))return false;r.medicalRecorded=event.revision;
            }
            return required<=r.medicalRecorded;
        };
        FullPlayerInputTransition events[64];bool overflow=false;const auto count=FullPlayerDrainTransitions(events,64,overflow);
        if(overflow){r.error="source_transition_overflow";PlayerChannelRecordStop();return;}
        for(unsigned i=0;i<count;++i){
            auto p=MakeState(events[i].state,{1,r.generation},{2,r.generation},now);p.kind=pw::Kind::Transition;p.revision=events[i].revision;
            if(!medical(events[i].state.equipment.afterMedicalRevision)||!equipment(events[i].state.equipment)||!write(p)){
                r.error="record_transition_or_medical_dependency_failed";PlayerChannelRecordStop();return;}
            r.transitionRecorded=events[i].revision;
        }
        if(!medical(0)){r.error="record_medical_write_failed";PlayerChannelRecordStop();return;}
        FullPlayerRemoteState s;
        if(FullPlayerCaptureLocalState(s,now)&&s.input.sequence!=r.lastSequence){
            auto p=MakeState(s,{1,r.generation},{2,r.generation},now);
            // Snapshot may race a newer native capture after journal drain.
            // Defer it until every dependency is recorded, rather than writing
            // an impossible fixture that omits the matching action transition.
            if(p.ageMs>frame_window::SourceAge(pw::kStateSendFloorMs,frame_window::LocalFrameMs())){
                // Ordered transitions above retain their own ordered window.
                // The coalesced ordinary state has the live sender's stricter
                // limit (100 ms at 15+ fps): do not rewrite its age or turn
                // expiration into an apparent filesystem failure. Health capture still follows.
                if(r.lastExpiredSequence!=s.input.sequence){++r.recordedExpiredStates;r.lastExpiredSequence=s.input.sequence;}
            }else if(p.revision<=r.transitionRecorded&&s.equipment.afterMedicalRevision<=r.medicalRecorded){
                if(!equipment(s.equipment)){r.error="record_state_equipment_dependency_failed";PlayerChannelRecordStop();return;}
                if(!write(p)){r.error="record_state_encoding_or_write_failed";PlayerChannelRecordStop();return;}
                r.lastSequence=s.input.sequence;++r.recordedStates;
            }
        }
        uint32_t health=0,maximum=0;
        if(NativePlayerHealthCapture(false,health,maximum)&&(!r.healthRevision||health!=r.healthValue||maximum!=r.healthMaximum)){
            if(!health&&!r.healthRevision){r.error="record_initial_player_dead";PlayerChannelRecordStop();return;}
            pw::Packet p;p.kind=pw::Kind::Health;p.source={1,r.generation};p.target={2,r.generation};p.revision=++r.healthRevision;
            p.health=health;p.maximumHealth=maximum;p.healthCapturedMs=now;
            if(!write(p)){r.error="record_health_failed";PlayerChannelRecordStop();return;}
            r.healthValue=health;r.healthMaximum=maximum;
            if(!health){r.terminalRecorded=true;r.terminalRecordedAt=now;FullPlayerCaptureTransitions(false);}
        }
    }
    if(!r.playing)return;
    if(r.generation!=CharacterSpawnGeneration()){r.error="replay_lifetime_changed";PlayerChannelReplayStop();return;}
    const auto native=FullPlayerRemoteGetSnapshot();
    if(native.restartRequired){
        if(r.perceptionRequested){
            if(!ReplayHostCurrent(true)||!NativePlayerHealthBeginTerminalDrain(ReplayPeer,r.nativeRemote.session,r.generation)||
               !CaptureReplayHostHealth(true)||(r.hostHealth[0]&&r.hostHealth[1])){
                r.error="host_npc_terminal_identity_or_outcome_failed";PlayerChannelReplayStop();return;
            }
            if(!SealRemoteDeath(FullPlayerDeathSealKind::OfflineHostCaptured,r.hostRevision[0],r.hostRevision[1],1,r.hostHealth[1])){
                r.error="host_npc_terminal_native_seal_refused";PlayerChannelReplayStop();return;
            }
            r.hostHealthTerminal=true;r.finished=true;PlayerChannelReplayStop();return;
        }
        auto& x=playerStorage;
        // Only a final HP0 already admitted by the production receiver can
        // explain retirement. A recording cannot excuse an early/unrelated
        // death, another input fault, or commands after that terminal outcome.
        const bool exact=r.settled&&r.terminalRevision&&r.cursor==r.rows.size()&&
            x.ready&&x.receiver.bound&&x.healthReceived[0]==r.terminalRevision&&
            native.bound&&native.verified&&!native.active&&!native.nativeDestroyDispatched&&
            !std::strcmp(native.reason,"player_death_restart_required")&&
            native.peerId==ReplayPeer&&native.epoch==x.receiver.remote.session&&native.generation==r.generation;
        uint32_t localHealth=0,localMaximum=0;
        if(!exact||!NativePlayerHealthCapture(false,localHealth,localMaximum)||!localHealth||
           !NativePlayerHealthBeginTerminalDrain(ReplayPeer,x.receiver.remote.session,r.generation)){
            r.error="replay_unexpected_terminal_lifetime";PlayerChannelReplayStop();return;
        }
        if(!r.terminalAt)r.terminalAt=now;
        if(now-r.terminalAt>=5000||!NativePlayerHealthTerminalDrainActive()){
            r.error="replay_terminal_native_timeout";PlayerChannelReplayStop();return;
        }
        const auto health=NativePlayerHealthRead(true);
        if(health.failed||health.authority!=ReplayPeer||health.epoch!=x.receiver.remote.session||health.generation!=r.generation){
            r.error="replay_terminal_native_identity_changed";PlayerChannelReplayStop();return;
        }
        if(health.appliedRevision==r.terminalRevision&&!health.pending&&!health.current&&
           health.maximum==r.terminalMaximum&&health.deathRequested){
            if(!SealRemoteDeath(FullPlayerDeathSealKind::OfflineNativeApplied,r.terminalRevision,0,0,0)){
                r.error="replay_terminal_dead_identity_seal_refused";PlayerChannelReplayStop();return;}
            r.finished=true;
            // Combined replay still owns the exact context while native
            // paired/hiding-kill End callbacks and their receipts drain.
            if(!r.coordinated)PlayerChannelReplayStop();
        }
        return;
    }
    NativeAcknowledgments(now);if(!r.playing||!playerStorage.ready)return;
    if(!r.settled){
        if(now-r.started>15000){r.error="native_baseline_timeout";PlayerChannelReplayStop();return;}
        const auto first=std::find_if(r.rows.begin(),r.rows.end(),[](const auto& row){return row.packet.kind==pw::Kind::State;});
        Inject(first->packet,now,true);
        if(FullPlayerRemoteGetSnapshot().baseline){
            const auto initial=std::find_if(r.rows.begin(),r.rows.end(),[](const auto& row){return row.packet.kind==pw::Kind::Equipment;});
            const auto equipment=FullPlayerEquipmentRead();
            if(equipment.failed){r.error="native_equipment_baseline_failed";PlayerChannelReplayStop();return;}
            if(equipment.appliedRevision<initial->packet.revision){
                if(!equipment.pending){
                    auto p=initial->packet;p.source=playerStorage.receiver.remote;p.target=playerStorage.receiver.local;
                    p.equipment.capturedMs=now;p.ageMs=0;uint8_t data[pw::MaxBytes];const auto bytes=pw::Encode(p,data,sizeof(data));
                    PlayerChannelReceive(ReplayPeer,data,bytes);
                }
                return;
            }
            if(!r.baselineReady){
                FullPlayerNativeContext context;
                if(equipment.pending||equipment.appliedRevision!=initial->packet.revision||
                   !ReplayNativeContext(FullPlayerRemoteGetSnapshot(),equipment,context))return;
                r.nativeOwner=context;r.nativeEquipmentBaseline=initial->packet.revision;
                r.nativeLocal=playerStorage.receiver.local;r.nativeRemote=playerStorage.receiver.remote;r.baselineReady=true;
            }else if(!ReplayNativeReady(FullPlayerRemoteGetSnapshot(),equipment)){
                r.error="replay_native_baseline_identity_changed";PlayerChannelReplayStop();return;
            }
            if(!r.held)StartReplayTimeline(now);
        }
        return;
    }
    if(r.perceptionRequested){
        // Only this explicit offline mode admits host NPC queries. The normal
        // combined replay is a client and keeps its replica decision owners.
        const npc_position::Epoch epoch{r.nativeLocal.session,r.nativeRemote.session,r.generation,r.generation};
        if(!r.perceptionStarted){
            if(!ReplayNativeReady(native,FullPlayerEquipmentRead())||
               !CaptureReplayHostHealth()||!AlienPerceptionBegin(ReplayHost,ReplayHost,epoch,r.generation)){
                r.error="native_npc_perception_admission_refused";PlayerChannelReplayStop();return;}
            r.perceptionStarted=true;
        }
        const auto perception=AlienPerceptionRead();
        if(perception.failed||!perception.active||perception.authority!=ReplayHost||perception.self!=ReplayHost||
           perception.epoch!=epoch||perception.generation!=r.generation||!CaptureReplayHostHealth()){
            r.error="native_npc_perception_lifetime_failed";PlayerChannelReplayStop();return;}
    }
    const auto elapsed=now-r.started;unsigned processed=0;
    while(r.cursor<r.rows.size()&&r.rows[r.cursor].at<=elapsed&&processed++<128){
        const auto& row=r.rows[r.cursor];const auto kind=row.packet.kind;
        if(kind==pw::Kind::Equipment){
            const auto n=FullPlayerRemoteGetSnapshot();const auto e=FullPlayerEquipmentRead();
            // While the exact native pair owns input, complete equipment
            // snapshots may supersede its paused queue. Keep feeding ordinary
            // samples to the production retirement path; waiting here would
            // strand those samples behind an equipment dependency they retire.
            if(n.transitionQueued||(e.pending&&!n.pairedHeld&&!n.scriptedHeld))break;
        }
        ++r.cursor;
        // Fault profile drops only unreliable snapshots. Reliable transitions
        // still use the decoder, duplicates and original source-clock lease.
        if(kind==pw::Kind::State&&r.faults&&((elapsed>=5000&&elapsed<7000)||r.cursor%10==0))++r.dropped;
        else Inject(row.packet,now,false,row.at);
        if(!r.playing)return;
    }
    // Leave enough native time for the input lease to neutralize and readback.
    if(r.cursor==r.rows.size()&&elapsed>r.rows.back().at+1000){
        const auto n=FullPlayerRemoteGetSnapshot();const auto e=FullPlayerEquipmentRead();
        const auto medical=FullPlayerHealRead();
        if(n.transitionQueued||n.transitionReceived!=(std::max)(n.transitionApplied,n.transitionRetired)||e.pending||e.failed||
           medical.pending||medical.failed||medical.appliedRevision!=playerStorage.medicalReceived)r.error="replay_native_application_incomplete";
        r.finished=true;
        if(!r.coordinated||!r.error.empty())PlayerChannelReplayStop();
    }
    if(elapsed>player_replay::LimitMs+5000){r.error="replay_bounded_timeout";PlayerChannelReplayStop();}
}
const char* PlayerChannelRecordStart(){return PlayerChannelRecordStartAt(GetTickCount());}
const char* PlayerChannelRecordStartAt(uint32_t sourceStartMs){
    auto& r=playerReplay;if(r.recording||r.playing||playerStorage.realPeers||playerStorage.ready)return "player_channel_busy";
    if(uint32_t(GetTickCount()-sourceStartMs)>250)return "record_source_clock_outside_start_window";
    if(!Scope())return "requires_verified_TECH_COMMS_CHSV01";
    if(!FullPlayerCopyInstall())return "native_input_hook_unavailable";
    if(!FullPlayerHealSourceBegin(CharacterSpawnGeneration()))return "native_medical_source_unavailable";
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);
    const auto name="player-recording-"+std::to_string(GetTickCount64())+".bin";r.path=dir+"\\"+name;
    r.file.open(r.path,std::ios::binary|std::ios::trunc);
    if(!r.file||!player_replay::Header(r.file)){r.file.close();return "recording_open_failed";}
    std::ofstream index(dir+"\\player-recording.path",std::ios::trunc);index<<name;index.close();
    if(!index){r.file.close();return "recording_index_failed";}
    r.error.clear();r.failureCaptured=false;r.failureAt=0;r.failedNative={};
    r.generation=CharacterSpawnGeneration();r.started=r.sourceStarted=sourceStartMs;r.lastSequence=r.recorded=r.recordedStates=0;
    r.recordedExpiredStates=r.lastExpiredSequence=0;
    std::ofstream meta(r.path+".meta",std::ios::trunc);meta<<GetCurrentProcessId()<<" "<<r.generation<<" "<<sourceStartMs<<"\n";meta.close();
    if(!meta){r.file.close();return "recording_metadata_failed";}
    r.equipmentRecorded=r.transitionRecorded=r.healthRevision=r.healthValue=r.healthMaximum=r.durationMs=0;
    r.medicalRecorded=0;r.recordedEquipment.clear();
    r.terminalRevision=r.terminalMaximum=r.terminalAt=0;
    r.nativeOwner={};r.nativeEquipmentBaseline=0;r.nativeLocal=r.nativeRemote={};
    r.terminalRecorded=false;r.terminalRecordedAt=0;
    FullPlayerCaptureTransitions(true);r.recording=true;return "recording_native_input";
}
const char* PlayerChannelRecordStop(){
    auto& r=playerReplay;if(r.file.is_open()){r.file.flush();if(!r.file&&r.error.empty())r.error="record_flush_failed";r.file.close();}
    if(r.recording){FullPlayerCaptureTransitions(false);
        // Health records prove outcomes, not the native player producer. A
        // health-only capture cannot seal as a playable player timeline.
        if(r.error.empty()){
            if(!r.recorded)r.error="recording_empty";
            else if(!r.recordedStates)r.error="record_native_input_missing";
            else if(!r.equipmentRecorded)r.error="record_native_equipment_missing";
            else if(FullPlayerHealRead().sourceQueued)r.error="record_medical_source_not_drained";
        }
        FullPlayerHealClear();}
    r.recording=false;return "recording_stopped";
}
bool PlayerChannelRecordedEquipmentItem(uint32_t revision,uint32_t key,uint32_t count){
    const auto& r=playerReplay;if(!r.recording||!r.error.empty()||r.generation!=CharacterSpawnGeneration()||!revision||!key)return false;
    for(const auto& s:r.recordedEquipment)if(s.revision==revision){
        for(unsigned i=0;i<s.reserveCount;++i)if(s.reserves[i].itemKey==key)return s.reserves[i].count==count;
        for(unsigned i=0;i<s.materialCount;++i)if(s.materials[i].itemKey==key)return s.materials[i].count==count;
        for(unsigned i=0;i<s.held.count;++i)if(s.held.items[i].key==key)return s.held.items[i].count==count;
        return false;
    }
    return false;
}
namespace {const char* PrepareReplay(bool faults,bool held,bool hostPerception=false){
    auto& r=playerReplay;if(r.recording||r.playing||playerStorage.realPeers||playerStorage.ready)return "player_channel_busy";
    if(!Scope())return "requires_verified_TECH_COMMS_CHSV01";
    if(FullPlayerRemoteGetSnapshot().restartRequired||CharacterSpawnGetSnapshot().requestedId)return "fresh_process_without_clone_required";
    if(!RecordingPath(r.path,r.sourceStarted))return "recording_process_generation_mismatch";
    std::ifstream file(r.path,std::ios::binary);
    if(!player_replay::Read(file,r.rows))return "recording_invalid";
    r.durationMs=r.rows.back().at;
    if(!FullPlayerCopyInstall())return "native_input_hook_unavailable";
    FullPlayerRemoteSetGameplayReady(true); // Explicit offline ingress bypasses the network GMP barrier.
    auto& x=playerStorage;x={};x.receiver.Begin(ReplayPeer,{Nonce(),CharacterSpawnGeneration()});
    pw::Packet ack;ack.kind=pw::Kind::Ack;ack.source={Nonce(),1};ack.target=x.receiver.local;
    x.ready=true;x.state=hostPerception?"local_native_host_npc_replay":"local_native_replay";x.host=hostPerception?ReplayHost:ReplayPeer;x.equipmentReceived=0;
    x.healthReceived[0]=x.healthReceived[1]=x.healthAckAt[0]=x.healthAckAt[1]=0;
    x.equipmentApplied=x.healthApplied[0]=x.healthApplied[1]=0;
    r.playing=true;r.settled=false;r.baselineReady=false;r.held=r.coordinated=held;r.finished=false;r.faults=faults;r.error.clear();
    r.perceptionRequested=hostPerception;r.perceptionStarted=false;
    r.hostHealthValid=r.hostHealthTerminal=false;r.hostHealthAt=r.ignoredSourceHealth=0;
    for(unsigned i=0;i<2;++i)r.hostHealth[i]=r.hostMaximum[i]=r.hostRevision[i]=0;
    r.failureCaptured=false;r.failureAt=0;r.failedNative={};
    r.generation=CharacterSpawnGeneration();r.started=GetTickCount();r.cursor=0;r.sequence=r.dropped=r.duplicates=0;r.hasPrevious=false;
    r.terminalRevision=r.terminalMaximum=r.terminalAt=0;
    r.nativeOwner={};r.nativeEquipmentBaseline=0;r.nativeLocal=r.nativeRemote={};
    uint8_t bytes[pw::HeaderBytes];const auto size=pw::Encode(ack,bytes,sizeof(bytes));PlayerChannelReceive(ReplayPeer,bytes,size);
    return held?"prepared_native_baseline_pending":"replay_started_native_baseline_pending";
}}
const char* PlayerChannelReplayStart(bool faults){return PrepareReplay(faults,false);}
const char* PlayerChannelPerceptionReplayStart(){
    const auto& cfg=Config::Get();
    if(cfg.mode!="off"||cfg.multiplayerAlpha||cfg.lobbyEnabled||!SteamTransport::Get().Peers().empty())return "requires_offline_session";
    AlienPerceptionInstall();const auto perception=AlienPerceptionRead();
    if(!perception.available||perception.active||perception.failed||!AlienPerceptionQuiescent())return "npc_perception_not_idle";
    for(bool remote:{false,true}){const auto health=NativePlayerHealthRead(remote);
        if(health.active||health.pending||health.failed)return "native_health_authority_not_idle";}
    const auto* result=PrepareReplay(false,false,true);
    if(!std::strcmp(result,"replay_started_native_baseline_pending"))playerReplay.perceptionRequested=true;
    return result;
}
const char* PlayerChannelReplayPrepare(bool faults){return PrepareReplay(faults,true);}
const char* PlayerChannelReplayRunAt(uint32_t timelineStartMs){
    auto& r=playerReplay;
    if(!r.playing||!r.held||r.settled||!ReplayNativeReady(FullPlayerRemoteGetSnapshot(),FullPlayerEquipmentRead()))return "player_replay_not_prepared";
    if(uint32_t(GetTickCount()-timelineStartMs)>250)return "replay_clock_outside_start_window";
    r.held=false;StartReplayTimeline(timelineStartMs);return "replaying";
}
PlayerChannelReplayStatus PlayerChannelReplayRead(){
    const auto& r=playerReplay;return {r.recording,r.playing&&!r.settled,r.playing&&r.settled,r.baselineReady,!r.error.empty(),r.finished,r.sourceStarted,r.started,r.durationMs,r.terminalRecorded,r.terminalRecordedAt,r.error};
}
bool PlayerChannelRecordingSource(uint32_t& sourceStartMs){
    std::string path;if(playerReplay.recording||!RecordingPath(path,sourceStartMs))return false;
    std::ifstream file(path,std::ios::binary);std::vector<player_replay::Record> rows;
    if(!player_replay::Read(file,rows)){
        if(playerReplay.error.empty())playerReplay.error="recording_incomplete_native_timeline";
        return false;
    }
    return true;
}
const char* PlayerChannelReplayStop(){
    auto& r=playerReplay;
    if(r.playing){
        // Revoke deliberately replaces the live reason and later destruction
        // clears the native snapshot. Retain the first refusal beforehand.
        const auto native=FullPlayerRemoteGetSnapshot();
        if(!r.failureCaptured&&(!r.error.empty()||native.firstFailureReason[0])){
            r.failureCaptured=true;r.failureAt=GetTickCount();r.failedNative=native;
        }
        r.playing=false;Revoke("replay_stopped_restart_required");
    }
    return "replay_stopped";
}
namespace {
std::string RemotePhaseJson(const FullPlayerRemotePhaseSnapshot& p){
    std::ostringstream o;
    o<<"{\"atMs\":"<<p.atMs<<",\"lease\":"<<p.lease<<",\"inputThread\":"<<p.inputThread<<",\"physicsThread\":"<<p.physicsThread
     <<",\"neutralSerial\":"<<p.neutralSerial<<",\"neutralObserved\":"<<p.neutralObserved<<",\"neutralLease\":"<<p.neutralLease<<",\"pendingAt\":"<<p.pendingAt
     <<",\"neutralReturnedMs\":"<<p.neutralReturnedMs<<",\"neutralThread\":"<<p.neutralThread<<",\"neutralReceiptSerial\":"<<p.neutralReceiptSerial<<",\"neutralReceiptLease\":"<<p.neutralReceiptLease
     <<",\"neutralBody\":"<<p.neutralBody<<",\"neutralService\":"<<p.neutralService<<",\"neutralLink\":"<<p.neutralLink
     <<",\"inputDrainAcquired\":"<<(p.inputDrainAcquired?"true":"false")<<",\"inputResetOverlap\":"<<(p.inputResetOverlap?"true":"false")
     <<",\"moduleBase\":"<<p.moduleBase<<",\"body\":"<<p.body<<",\"link\":"<<p.link<<",\"service\":"<<p.service<<",\"entry\":"<<p.entry<<",\"wrapper\":"<<p.wrapper<<",\"physical\":"<<p.physical
     <<",\"pinnedLink\":"<<p.pinnedLink<<",\"pinnedService\":"<<p.pinnedService<<",\"pinnedEntry\":"<<p.pinnedEntry<<",\"pinnedWrapper\":"<<p.pinnedWrapper<<",\"pinnedPhysical\":"<<p.pinnedPhysical
     <<",\"shapeMask\":"<<p.shapeMask<<",\"pinnedShapeMask\":"<<p.pinnedShapeMask<<",\"shapeChangedMask\":"<<p.shapeChangedMask<<",\"shapeVtableChangedMask\":"<<p.shapeVtableChangedMask
     <<",\"controllerRead\":"<<(p.controllerRead?"true":"false")<<",\"pinned\":"<<(p.pinned?"true":"false")
     <<",\"neutralPending\":"<<(p.neutralPending?"true":"false")<<",\"fresh\":"<<(p.fresh?"true":"false");
    const auto array=[&](const char* name,const uint32_t* values){o<<",\""<<name<<"\":[";for(unsigned i=0;i<14;++i){if(i)o<<",";o<<values[i];}o<<"]";};
    array("shapes",p.shapes);array("shapeVtables",p.shapeVtables);array("pinnedShapes",p.pinnedShapes);array("pinnedShapeVtables",p.pinnedShapeVtables);
    o<<"}";
    return o.str();
}
std::string ReplayFailureJson(const Replay& r){
    const auto& n=r.failedNative;std::ostringstream o;
    o<<"{\"captured\":"<<(r.failureCaptured?"true":"false")<<",\"atMs\":"<<r.failureAt<<",\"reason\":\""<<(n.firstFailureReason[0]?n.firstFailureReason:n.reason)
     <<"\",\"native\":{\"reason\":\""<<n.reason<<"\",\"peer\":\""<<n.peerId<<"\",\"epoch\":\""<<n.epoch
     <<"\",\"generation\":"<<n.generation<<",\"actorId\":"<<n.actorId<<",\"active\":"<<(n.active?"true":"false")
     <<",\"bound\":"<<(n.bound?"true":"false")<<",\"baseline\":"<<(n.baseline?"true":"false")<<",\"restartRequired\":"<<(n.restartRequired?"true":"false")
     <<",\"applied\":"<<n.applied<<",\"neutral\":"<<n.neutral<<",\"ownerHeld\":"<<n.ownerHeld<<",\"copyHeld\":"<<n.copyHeld<<",\"heldAgain\":"<<n.heldAgain<<",\"ownerSpeed\":"<<n.ownerSpeed<<",\"copySpeed\":"<<n.copySpeed<<",\"ownerStick\":"<<n.ownerStick<<",\"copyStick\":"<<n.copyStick<<",\"copySprints\":"<<(n.copySprints?"true":"false")<<",\"stallHeld\":"<<n.stallHeld<<",\"steered\":"<<n.steered<<",\"peek\":"<<(n.peek?"true":"false")<<",\"stanceCorrections\":"<<n.stanceCorrections<<",\"corrections\":"<<n.corrections<<",\"verified\":"<<n.verified<<",\"offPath\":"<<n.offPath<<",\"behind\":"<<n.behind<<",\"walkIns\":"<<n.walkIns
     <<",\"copyDrive\":"<<CopyDriveJson()
     <<",\"why\":{\"offPath\":"<<n.why[2]<<",\"behind\":"<<n.why[3]<<",\"stands\":"<<n.why[4]<<",\"rest\":"<<n.why[5]<<",\"moved\":"<<n.why[6]
     <<"},\"error\":"<<n.error
     <<",\"rootValid\":"<<(n.rootValid?"true":"false")<<",\"physicsValid\":"<<(n.physicsValid?"true":"false")
     <<",\"root\":["<<n.root[0]<<","<<n.root[1]<<","<<n.root[2]<<"],\"physical\":["<<n.physical[0]<<","<<n.physical[1]<<","<<n.physical[2]
     <<"],\"target\":["<<n.target[0]<<","<<n.target[1]<<","<<n.target[2]<<"],\"phase\":"<<RemotePhaseJson(n.phase)
     <<",\"firstFailureAt\":"<<n.firstFailureAt<<",\"firstFailurePhase\":"<<RemotePhaseJson(n.firstFailurePhase)<<"}}";
    return o.str();
}
}
std::string PlayerChannelJson(){
    const auto n=FullPlayerRemoteGetSnapshot();const auto e=FullPlayerEquipmentRead();const auto aim=FullPlayerAimRead();const auto medical=FullPlayerHealRead();const auto& x=playerStorage;const auto& r=playerReplay;std::ostringstream o;
    const auto retirement=FullPlayerRetirementRead();const auto& receipt=retirement.receipt;
    const auto deathRetirement=FullPlayerDeathRetirementRead();
    const auto equipmentRetirement=FullPlayerEquipmentRetirementRead();const auto heldRetirement=FullPlayerHeldRetirementRead();
    o<<"{\"state\":\""<<x.state<<"\",\"peer\":\""<<x.receiver.peer<<"\",\"sent\":"<<x.sent<<",\"received\":"<<x.received<<",\"rejected\":"<<x.rejected
     <<",\"lastAuthenticatedMs\":"<<x.lastAuthenticated<<",\"lastStateReceiptMs\":"<<x.lastReceive
     <<",\"frames\":{\"localMs\":"<<frame_window::LocalFrameMs()<<",\"peerMs\":"<<x.receiver.peerFrames.Max()
     <<",\"peerSendAgeMs\":"<<x.receiver.peerAges.Max()<<",\"leaseMs\":"<<x.receiver.leaseMs
     <<",\"sendAgeMs\":"<<frame_window::SourceAge(pw::kStateSendFloorMs,frame_window::LocalFrameMs())
     <<",\"rttMs\":"<<frame_window::RttMs()<<",\"netRttMs\":"<<frame_window::NetRttMs()
     <<",\"interactionWindowMs\":"<<PlayerChannelInteractionWindowMs()
     <<",\"clockLater\":"<<x.receiver.clockLater<<",\"clockLaterMs\":"<<x.receiver.clockLaterMs<<"}"
     <<",\"terminalHealth\":{\"active\":"<<(x.terminal.active?"true":"false")<<",\"complete\":"<<(x.terminal.complete?"true":"false")
     <<",\"failed\":"<<(x.terminal.failed?"true":"false")<<",\"earlyOrdinaryDeathMask\":"<<unsigned(x.terminal.earlyZeroMask)
     <<",\"timedOut\":"<<(x.terminal.timedOut?"true":"false")<<",\"state\":\""<<x.terminal.state<<"\",\"startedMs\":"<<x.terminal.startedAt
     <<",\"finalRevisions\":["<<x.terminal.finalRevision[0]<<","<<x.terminal.finalRevision[1]<<"],\"receivedRevisions\":["<<x.terminal.received[0]<<","<<x.terminal.received[1]
     <<"],\"supersededRevisions\":["<<x.terminal.superseded[0]<<","<<x.terminal.superseded[1]<<"]}"
     <<",\"npcPerceptionExercise\":"<<(r.perceptionRequested?"true":"false")<<",\"npcPerception\":"<<AlienPerceptionJson()
     <<",\"npcPerceptionStarted\":"<<(r.perceptionStarted?"true":"false")
     <<",\"npcHostHealth\":{\"valid\":"<<(r.hostHealthValid?"true":"false")<<",\"terminal\":"<<(r.hostHealthTerminal?"true":"false")
     <<",\"atMs\":"<<r.hostHealthAt<<",\"ignoredSourceHealth\":"<<r.ignoredSourceHealth
     <<",\"current\":["<<r.hostHealth[0]<<","<<r.hostHealth[1]<<"],\"maximum\":["<<r.hostMaximum[0]<<","<<r.hostMaximum[1]
     <<"],\"revision\":["<<r.hostRevision[0]<<","<<r.hostRevision[1]<<"],\"peerAcknowledged\":false}"
     <<",\"recording\":"<<(r.recording?"true":"false")<<",\"replaying\":"<<(r.playing?"true":"false")<<",\"replayError\":\""<<r.error<<"\",\"dropped\":"<<r.dropped<<",\"duplicates\":"<<r.duplicates
     <<",\"replayFailure\":"<<ReplayFailureJson(r)
     <<",\"sourceCapture\":{\"records\":"<<r.recorded<<",\"stateFrames\":"<<r.recordedStates<<",\"expiredStateFrames\":"<<r.recordedExpiredStates<<",\"equipmentRevision\":"<<r.equipmentRecorded<<",\"transitionRevision\":"<<r.transitionRecorded<<"}"
     <<",\"transitions\":{\"sent\":"<<x.transitionSent<<",\"acked\":"<<x.transitionAcked<<",\"pending\":"<<x.transitions.size()
     <<",\"nativeReceived\":"<<n.transitionReceived<<",\"nativeApplied\":"<<n.transitionApplied<<",\"nativePending\":"<<n.transitionQueued
     <<",\"appliedAck\":"<<x.transitionAppliedAck<<",\"retiredAck\":"<<x.transitionRetired<<",\"nativeRetired\":"<<n.transitionRetired
     <<",\"nativeRetiredSamples\":"<<n.transitionRetiredSamples<<",\"peerPairedHeld\":"<<(x.peerHeld?"true":"false")
     <<",\"expired\":"<<n.transitionExpired<<",\"staleRetired\":"<<x.transitionStale<<",\"overflow\":"<<(n.transitionOverflow?"true":"false")
     <<",\"front\":{\"revision\":"<<(x.transitions.empty()?0:x.transitions.front().event.revision)
     <<",\"equipmentRevision\":"<<(x.transitions.empty()?0:x.transitions.front().event.state.equipmentRevision)
     <<",\"equipmentAfterTransition\":"<<(x.transitions.empty()?0:x.transitions.front().event.state.equipment.afterTransitionRevision)
     <<",\"equipmentAfterMedical\":"<<(x.transitions.empty()?0:x.transitions.front().event.state.equipment.afterMedicalRevision)
     <<",\"lastRevision\":"<<(x.transitions.empty()?0:x.transitions.back().event.revision)
     <<",\"lastEquipmentRevision\":"<<(x.transitions.empty()?0:x.transitions.back().event.state.equipmentRevision)<<"}"
     <<",\"nativeHead\":{\"revision\":"<<n.transitionHeadRevision<<",\"equipmentRevision\":"<<n.transitionHeadEquipment
     <<",\"equipmentWaits\":"<<n.transitionEquipmentWaits<<",\"paced\":"<<n.transitionPaced<<"}}"
     <<",\"aim\":{\"installed\":"<<(aim.installed?"true":"false")<<",\"failed\":"<<(aim.failed?"true":"false")
     <<",\"installationFailed\":"<<(aim.installationFailed?"true":"false")<<",\"hasFailureHistory\":"<<(aim.hasFailureHistory?"true":"false")
     <<",\"failureOwner\":{\"body\":"<<aim.failureOwner.body<<",\"id\":"<<aim.failureOwner.id
     <<",\"generation\":"<<aim.failureOwner.generation<<",\"lease\":"<<aim.failureOwner.lease<<"}"
     <<",\"failures\":"<<aim.failures<<",\"rejectedFailures\":"<<aim.rejectedFailures<<",\"failureSequence\":"<<aim.failureSequence
     <<",\"failureAt\":"<<aim.failureAt<<",\"failurePhase\":\""<<aim.failurePhase<<"\",\"retiredSerial\":\""<<aim.retiredSerial<<"\""
     <<",\"failureError\":"<<aim.failureError<<",\"failureOperands\":"<<aim.failureOperands
     <<",\"retirementBody\":"<<aim.retirementBody<<",\"retirementController\":"<<aim.retirementController
     <<",\"retirementId\":"<<aim.retirementId<<",\"retirementGeneration\":"<<aim.retirementGeneration<<",\"retirementHeads\":"<<aim.retirementHeads
     <<",\"phaseRefused\":"<<aim.phaseRefused<<",\"blockedCallbacks\":"<<aim.blockedCallbacks<<",\"retirementReason\":\""<<aim.retirementReason<<"\""
     <<",\"captured\":"<<aim.captured<<",\"rayApplied\":"<<aim.rayApplied<<",\"headApplied\":"<<aim.headApplied
     <<",\"neutral\":"<<aim.neutral<<",\"generation\":"<<aim.generation<<",\"sequence\":"<<aim.sequence
     <<",\"rayError\":"<<aim.rayError<<",\"headError\":"<<aim.headError<<"}"
     <<",\"equipment\":{\"resends\":"<<x.resends<<",\"refusedOnPurpose\":"<<x.refusedOnPurpose<<",\"inFlight\":"<<x.equipmentFlight.size()<<",\"queued\":"<<x.equipmentQueue.size()<<",\"queuePeak\":"<<x.equipmentQueuePeak<<",\"overtaken\":"<<x.equipmentOvertaken<<",\"heldLooks\":"<<e.heldLooks<<",\"softFailures\":"<<e.softFailures<<",\"passedOver\":"<<e.passedOver<<",\"ownActionWaits\":"<<e.ownActionWaits<<",\"ownActionMissed\":"<<e.ownActionMissed<<",\"roundsRepaired\":"<<e.roundsRepaired<<",\"roundsLeftOver\":"<<e.roundsLeftOver<<",\"selectedEarly\":"<<e.selectedEarly<<",\"looksRepaired\":"<<e.looksRepaired<<",\"hand\":{\"apartMs\":"<<e.handApartMs<<",\"longestMs\":"<<e.handApartLongestMs<<",\"times\":"<<e.handApartTimes<<",\"ownChanges\":"<<e.handOwnChanges<<",\"clockHeld\":"<<e.handClockHeld<<",\"lastRepair\":\""<<e.handLastRepair<<"\"}"<<",\"slotRequestsDropped\":"<<e.slotRequestsDropped<<",\"edgesWaiting\":"<<x.edgeQueue.size()<<",\"edgeWaits\":"<<x.edgeWaits<<",\"lateSends\":"<<x.equipmentLateSends<<",\"sentRevision\":"<<x.equipment.packet.revision<<",\"ackedRevision\":"<<x.equipment.acked<<",\"receivedRevision\":"<<x.equipmentReceived
     <<",\"appliedRevision\":"<<x.equipmentApplied<<",\"pending\":"<<(e.pending?"true":"false")<<",\"failed\":"<<(e.failed?"true":"false")
     <<",\"reason\":\""<<e.reason<<"\",\"sourceCaptured\":"<<e.sourceCaptured<<",\"sourceRejected\":"<<e.sourceRejected
     <<",\"receiptCount\":"<<e.receiptCount<<",\"receiptEvicted\":"<<e.receiptEvicted
     <<",\"oldestReceiptRevision\":"<<e.oldestReceiptRevision<<",\"latestReceiptRevision\":"<<e.latestReceiptRevision
     <<",\"sourceRejectedSlot\":"<<e.sourceRejectedSlot<<",\"sourceReason\":\""<<e.sourceReason<<"\",\"ammoContract\":\"absolute_native_readback_after_consumed_input\""
     <<",\"sentAfterTransition\":"<<x.equipment.packet.equipment.afterTransitionRevision<<",\"sentAfterMedical\":"<<x.equipment.packet.equipment.afterMedicalRevision
     <<",\"wantedAfterTransition\":"<<e.wantedAfterTransition<<",\"wantedAfterMedical\":"<<e.wantedAfterMedical
     <<",\"consumedTransition\":"<<(std::max)(n.transitionApplied,n.transitionRetired)
     <<",\"phaseVisits\":"<<e.phaseVisits<<",\"baselineWaits\":"<<e.baselineWaits<<",\"transitionWaits\":"<<e.transitionWaits<<",\"applyVisits\":"<<e.applyVisits
     <<",\"sourceRevision\":"<<e.sourceRevision<<",\"sourceAfterTransition\":"<<e.sourceAfterTransition<<",\"sourceAfterMedical\":"<<e.sourceAfterMedical<<"}"
     <<",\"medical\":{\"sentRevision\":"<<x.medical.packet.revision<<",\"ackedRevision\":"<<x.medical.acked<<",\"receivedRevision\":"<<x.medicalReceived
     <<",\"appliedRevision\":"<<medical.appliedRevision<<",\"sourceCompletedRevision\":"<<medical.sourceCompletedRevision<<",\"sourceQueued\":"<<medical.sourceQueued
     <<",\"pending\":"<<(medical.pending?"true":"false")<<",\"failed\":"<<(medical.failed?"true":"false")<<",\"reason\":\""<<medical.reason
     <<"\",\"softFailures\":"<<medical.softFailures<<",\"sourceMissed\":"<<medical.sourceMissed<<",\"beforeHealth\":"<<medical.beforeHealth<<",\"afterHealth\":"<<medical.afterHealth<<",\"beforeCount\":"<<medical.beforeCount<<",\"afterCount\":"<<medical.afterCount
     <<",\"sentAfterTransition\":"<<x.medical.packet.medical.afterTransitionRevision<<",\"sentEquipmentRevision\":"<<x.medical.packet.medical.equipmentRevision
     <<",\"firstSentMs\":"<<x.medical.firstSent<<"}"
     <<",\"health\":{\"host\":\""<<x.host<<"\",\"received\":["<<x.healthReceived[0]<<","<<x.healthReceived[1]<<"],\"applied\":["<<x.healthApplied[0]<<","<<x.healthApplied[1]
     <<"],\"acked\":["<<x.health[0].acked<<","<<x.health[1].acked<<"]"
     <<",\"peerBaseline\":{\"current\":"<<x.peerHealth<<",\"maximum\":"<<x.peerMaximum<<",\"atMs\":"<<x.peerHealthAt<<"}"
     <<",\"seed\":{\"done\":"<<(x.seed.done?"true":"false")<<",\"queued\":"<<(x.seed.queued?"true":"false")
     <<",\"applied\":"<<(x.seed.applied?"true":"false")<<",\"desired\":"<<x.seed.desired<<",\"before\":"<<x.seed.before
     <<",\"after\":"<<x.seed.after<<",\"reason\":\""<<x.seed.reason<<"\"}}"
     <<",\"deathRetirement\":{\"reason\":\""<<deathRetirement.reason<<"\",\"serial\":\""<<deathRetirement.serial
     <<"\",\"body\":"<<deathRetirement.owner.body<<",\"actorId\":"<<deathRetirement.owner.id<<",\"generation\":"<<deathRetirement.owner.generation
     <<",\"request\":"<<deathRetirement.request<<",\"completed\":"<<(deathRetirement.completed?"true":"false")
     <<",\"stable\":"<<(deathRetirement.stable?"true":"false")<<",\"sealed\":"<<(deathRetirement.sealed?"true":"false")
     <<",\"failed\":"<<(deathRetirement.failed?"true":"false")<<",\"dispatched\":"<<(deathRetirement.dispatched?"true":"false")
     <<",\"sealKind\":"<<unsigned(deathRetirement.seal.kind)<<",\"peer\":\""<<deathRetirement.seal.peer<<"\",\"epoch\":\""<<deathRetirement.seal.epoch
     <<"\",\"revisions\":["<<deathRetirement.seal.revision[0]<<","<<deathRetirement.seal.revision[1]<<"],\"remoteLane\":"<<deathRetirement.seal.remoteLane
     <<",\"bodyReturns\":"<<deathRetirement.bodyReturns<<",\"transitions\":"<<deathRetirement.transitions
     <<",\"inputExitSerial\":\""<<deathRetirement.inputExitSerial<<"\",\"inputExitedMs\":"<<deathRetirement.inputExitedMs
     <<",\"inputNeutralMs\":"<<deathRetirement.inputNeutralMs<<",\"inputNeutralLease\":"<<deathRetirement.inputNeutralLease
     <<",\"inputExitCalls\":"<<deathRetirement.inputExitCalls<<",\"inputExitEligible\":"<<deathRetirement.inputExitEligible
     <<",\"inputQuiet\":"<<(deathRetirement.inputQuiet?"true":"false")<<",\"inputQuietSinceMs\":"<<deathRetirement.inputQuietSinceMs
     <<",\"firstStableMs\":"<<deathRetirement.firstStableMs
     <<",\"completedMs\":"<<deathRetirement.completedMs<<",\"stableMs\":"<<deathRetirement.stableMs<<",\"consumedCoreSerial\":\""<<deathRetirement.consumedCoreSerial<<"\"}"
     <<",\"retirement\":{\"installed\":"<<(retirement.installed?"true":"false")<<",\"active\":"<<(retirement.active?"true":"false")
     <<",\"failed\":"<<(retirement.failed?"true":"false")<<",\"ready\":"<<(retirement.ready?"true":"false")<<",\"reason\":\""<<retirement.reason
     <<"\",\"serial\":\""<<receipt.serial<<"\",\"consumedSerial\":\""<<retirement.consumedSerial<<"\",\"generation\":"<<receipt.owner.generation
     <<",\"actorId\":"<<receipt.owner.id<<",\"body\":"<<receipt.owner.body<<",\"localBody\":"<<receipt.owner.local<<",\"localId\":"<<receipt.owner.localId
     <<",\"manager\":"<<receipt.manager<<",\"pool\":"<<receipt.pool<<",\"world\":"<<receipt.world<<",\"inventory\":"<<receipt.owner.inventory<<",\"input\":"<<receipt.input
     <<",\"service\":"<<receipt.service<<",\"recognition\":"<<receipt.recognition<<",\"beganMs\":"<<retirement.beganMs<<",\"completedMs\":"<<retirement.completedMs
     <<",\"releaseReturned\":"<<(retirement.releaseReturned?"true":"false")<<",\"bodyDestroyed\":"<<(receipt.bodyDestroyed?"true":"false")
     <<",\"executorDestroyed\":"<<(receipt.executorDestroyed?"true":"false")<<",\"serviceDestroyed\":"<<(receipt.serviceDestroyed?"true":"false")
     <<",\"inventoryReset\":"<<(receipt.inventoryReset?"true":"false")<<",\"inputDestroyed\":"<<(receipt.inputDestroyed?"true":"false")
     <<",\"equipment\":{\"serial\":\""<<equipmentRetirement.serial<<"\",\"prepared\":"<<(equipmentRetirement.prepared?"true":"false")
     <<",\"releasing\":"<<(equipmentRetirement.releasing?"true":"false")<<",\"ready\":"<<(equipmentRetirement.ready?"true":"false")
     <<",\"failed\":"<<(equipmentRetirement.failed?"true":"false")<<",\"released\":"<<equipmentRetirement.released<<",\"remaining\":"<<equipmentRetirement.remaining
     <<",\"reason\":\""<<equipmentRetirement.reason<<"\",\"graphAllocation\":"<<equipmentRetirement.graphAllocation
     <<",\"graphEntity\":"<<equipmentRetirement.graphEntity<<",\"graphOriginalId\":"<<equipmentRetirement.graphOriginalId<<",\"graphNativeId\":"<<equipmentRetirement.graphNativeId
     <<",\"graphRefs\":"<<equipmentRetirement.graphRefs<<",\"graphShutdownReturns\":"<<equipmentRetirement.graphShutdownReturns
     <<",\"graphAllocatorReturns\":"<<equipmentRetirement.graphAllocatorReturns<<",\"graphReason\":\""<<equipmentRetirement.graphReason<<"\"}"
     <<",\"held\":{\"serial\":\""<<heldRetirement.serial<<"\",\"prepared\":"<<(heldRetirement.prepared?"true":"false")
     <<",\"releasing\":"<<(heldRetirement.releasing?"true":"false")<<",\"ready\":"<<(heldRetirement.ready?"true":"false")
     <<",\"failed\":"<<(heldRetirement.failed?"true":"false")<<",\"released\":"<<heldRetirement.released<<",\"remaining\":"<<heldRetirement.remaining
     <<",\"reason\":\""<<heldRetirement.reason<<"\",\"graphAllocation\":"<<heldRetirement.graphAllocation
     <<",\"graphEntity\":"<<heldRetirement.graphEntity<<",\"graphOriginalId\":"<<heldRetirement.graphOriginalId<<",\"graphNativeId\":"<<heldRetirement.graphNativeId
     <<",\"graphRefs\":"<<heldRetirement.graphRefs<<",\"graphShutdownReturns\":"<<heldRetirement.graphShutdownReturns
     <<",\"graphAllocatorReturns\":"<<heldRetirement.graphAllocatorReturns<<",\"graphReason\":\""<<heldRetirement.graphReason<<"\"}}"
     <<",\"native\":{\"active\":"<<(n.active?"true":"false")<<",\"bound\":"<<(n.bound?"true":"false")<<",\"baseline\":"<<(n.baseline?"true":"false")<<",\"restartRequired\":"<<(n.restartRequired?"true":"false")<<",\"reason\":\""<<n.reason
     <<"\",\"actorId\":"<<n.actorId<<",\"applied\":"<<n.applied<<",\"neutral\":"<<n.neutral<<",\"ownerHeld\":"<<n.ownerHeld<<",\"copyHeld\":"<<n.copyHeld<<",\"heldAgain\":"<<n.heldAgain<<",\"ownerSpeed\":"<<n.ownerSpeed<<",\"copySpeed\":"<<n.copySpeed<<",\"ownerStick\":"<<n.ownerStick<<",\"copyStick\":"<<n.copyStick<<",\"copySprints\":"<<(n.copySprints?"true":"false")<<",\"stallHeld\":"<<n.stallHeld<<",\"steered\":"<<n.steered<<",\"peek\":"<<(n.peek?"true":"false")<<",\"stanceCorrections\":"<<n.stanceCorrections<<",\"corrections\":"<<n.corrections<<",\"verified\":"<<n.verified<<",\"offPath\":"<<n.offPath<<",\"behind\":"<<n.behind<<",\"walkIns\":"<<n.walkIns
     <<",\"copyDrive\":"<<CopyDriveJson()
     <<",\"why\":{\"offPath\":"<<n.why[2]<<",\"behind\":"<<n.why[3]<<",\"stands\":"<<n.why[4]<<",\"rest\":"<<n.why[5]<<",\"moved\":"<<n.why[6]
     <<"},\"error\":"<<n.error
     <<",\"controllersReplaced\":"<<n.controllersReplaced<<",\"motionsRestored\":"<<n.motionsRestored<<",\"relocation\":{\"granted\":"<<n.relocationsGranted<<",\"applied\":"<<n.relocationsApplied<<",\"verified\":"<<n.relocationsVerified
     <<",\"recovered\":"<<n.relocationsRecovered<<",\"expired\":"<<n.relocationsExpired<<",\"cause\":\""<<n.relocationCause<<"\",\"jump\":"<<n.relocationJump<<"}"
     <<",\"localChange\":\""<<n.localChange<<"\""
     <<",\"inputRevoked\":"<<(n.inputRevoked?"true":"false")<<",\"nativeDestroyDispatched\":"<<(n.nativeDestroyDispatched?"true":"false")
     <<",\"scriptedHeld\":"<<(n.scriptedHeld?"true":"false")<<",\"scriptedHold\":"<<n.scriptedHold
     <<",\"hands\":"<<n.hands<<",\"usesEnded\":"<<n.usesEnded<<",\"sceneSteps\":"<<n.sceneSteps
     <<",\"pairedHeld\":"<<(n.pairedHeld?"true":"false")<<",\"heldBy\":\""<<n.heldBy<<"\",\"heldMs\":"<<n.heldMs<<",\"holdsEnded\":"<<n.holdsEnded<<",\"holdEnded\":\""<<n.holdEnded
     <<"\",\"holdsDoubted\":"<<x.holdsDoubted<<",\"cleanupDeferredForPaired\":"<<(n.cleanupDeferredForPaired?"true":"false")
     <<",\"cleanupDeferredForNpc\":"<<(n.cleanupDeferredForNpc?"true":"false")
     <<",\"cleanupDeferredForEquipment\":"<<(n.cleanupDeferredForEquipment?"true":"false")
     <<",\"cleanupDeferredForWorld\":"<<(n.cleanupDeferredForWorld?"true":"false")
     <<",\"physicsThread\":"<<n.physicsThread<<",\"sourceReady\":"<<(n.sourceReady?"true":"false")<<",\"constructionAttempted\":"<<(n.constructionAttempted?"true":"false")<<",\"baselineAcked\":"<<(x.baselineAcked?"true":"false")
     <<",\"rootValid\":"<<(n.rootValid?"true":"false")<<",\"physicsValid\":"<<(n.physicsValid?"true":"false")
     <<",\"root\":["<<n.root[0]<<","<<n.root[1]<<","<<n.root[2]<<"],\"physical\":["<<n.physical[0]<<","<<n.physical[1]<<","<<n.physical[2]<<"],\"target\":["<<n.target[0]<<","<<n.target[1]<<","<<n.target[2]<<"]"
     <<",\"phase\":"<<RemotePhaseJson(n.phase)<<",\"firstFailure\":{\"atMs\":"<<n.firstFailureAt<<",\"reason\":\""<<n.firstFailureReason
     <<"\",\"phase\":"<<RemotePhaseJson(n.firstFailurePhase)<<"}}}";return o.str();
}
}
