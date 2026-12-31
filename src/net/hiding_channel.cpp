#include "net/hiding_channel.h"
#include "net/session_timeouts.h"
#include "net/admission_skew.h"
#include "core/log.h"
#include "net/hiding_wire.h"
#include "net/player_channel.h"
#include "net/load_channel.h"
#include "net/hiding_kill_channel.h"
#include "net/transport.h"
#include "game/player_hiding_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/native_health_sync.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/tech_comms_scope.h"
#include "core/config.h"
#include <windows.h>
#include <deque>
#include <vector>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstring>
using namespace aimp::session_timeouts;
namespace aimp {namespace {
namespace hw=hiding_wire;
constexpr uint64_t ReplayPeer=0xfffffffffffffffeULL;
constexpr unsigned MaxRows=24000;constexpr uint32_t LimitMs=120000;
HidingChannelSnapshot status;hw::LoadKey load;hw::Epoch local,remote;uint64_t peer=0;
bool opened=false,offline=false,restarted=false;uint32_t acknowledged=0,received=0,heartbeatAt=0,lastObserved=0;
struct Pending {hw::Packet packet;uint32_t first=0,last=0,admitted=0;};
// Baseline handshake. Each ordered state is sent once (reliable) and admitted
// only within kOrderedEventMaxAgeMs, so a baseline captured at our own Prepare
// was lost whenever the peer prepared more than ~3 s later (real PCs reach
// admission seconds apart; the twins ~30 ms apart): the later side then waited
// out the admission deadline (twin admission, debug admission_ready_delay_ms).
// Now each prepared endpoint repeats an epoch-bound Hello every HelloMs until
// ready, and begins its native source (capturing revision 1) only once the
// peer's Hello, or any admitted peer state, proved the peer prepared: the
// baseline is fresh when sent whatever the skew. A baseline the peer still
// could not admit in time (a stall on either side) comes back as Refused and
// is re-captured fresh; nothing newer can exist before admission.
constexpr uint32_t HelloMs=250,SubmitMs=5000;
bool peerHello=false,sourceBegun=false,reoffer=false;uint32_t helloAt=0,offeredAt=0;
std::deque<Pending> outgoing,incoming;hw::Packet lastApplied,lastReceived;
struct Record {uint32_t at=0;hw::Packet packet;};
struct Replay {HidingReplaySnapshot status;uint32_t generation=0,sourceGeneration=0,rowsWritten=0,lastHeartbeat=0,recordedRevision=0;
    size_t cursor=0;std::string path;std::ofstream output;std::vector<Record> rows;};
Replay replay;
bool Has(const uint64_t* ids,unsigned count,uint64_t id){if(!ids)return false;for(unsigned i=0;i<count;++i)if(ids[i]==id)return true;return false;}
bool Scope(){const auto c=CheckpointRead();return c.valid&&!c.pending&&!c.busy&&c.currentSlot==1&&CharacterSpawnGeneration()&&level_scope::MatchesInstalled(ModuleDir());}
bool TerminalCurrent(){if(!status.prepared||!NativePlayerHealthTerminalDrainActive())return false;
    const auto n=FullPlayerRemoteGetSnapshot();const auto k=PlayerHidingKillNativeRead();const auto h=PlayerHidingNativeRead();
    return n.bound&&n.verified&&n.peerId==peer&&n.epoch==remote.session&&n.generation==local.generation&&n.restartRequired&&
        !std::strcmp(n.reason,"player_death_restart_required")&&!k.failed&&(k.active||h.terminalRetired||
        (k.completed&&k.applied.phase==hiding_kill::Phase::Ended&&k.applied.end==hiding_kill::End::Dead)||
        (h.applied&&!h.active&&!h.pending&&lastApplied.state.phase==PlayerHidingPhase::Outside&&lastReceived.state.phase==PlayerHidingPhase::Outside));
}
bool Current(){const auto p=PlayerChannelAdmissionRead();if(!status.prepared||(p.failed&&!TerminalCurrent())||!p.bound||p.peer!=peer||p.localEpoch!=local.session||
    p.peerEpoch!=remote.session||p.generation!=local.generation||p.peerGeneration!=remote.generation||CharacterSpawnGeneration()!=local.generation)return false;
    if(offline)return peer==ReplayPeer&&replay.status.prepared;
    const auto l=LoadChannelRead();return l.enabled&&l.gameplayReady&&!l.restartRequired&&l.host==load.host&&l.hostNonce==load.hostNonce&&l.clientNonce==load.clientNonce&&l.sequence==load.sequence;
}
bool Epochs(const hw::Packet& p,bool other){return p.load==load&&p.source==(other?remote:local)&&p.target==(other?local:remote);}
bool Send(hw::Packet p,hw::Kind kind){p.kind=kind;uint8_t bytes[hw::MaxBytes];const auto n=hw::Encode(p,bytes,sizeof(bytes));
    if(!n)return false;if(offline){++status.sent;return true;}
    if(SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable)){++status.sent;return true;}return false;
}
PlayerHidingState inside;   // where the own player was last told to be (LogSent)
bool plainUse=false;uint32_t plainUses=0;   // this use is told as "hidden, here" (Told)
void Fail(const char* why){if(status.failed)return;AIMP_WARN("hiding channel: failed: %s",why);status.failed=true;status.ready=false;status.reason=why;
    // Gameplay is admitted: hiding alone starts again, on both machines, and says so itself (feature_recovery.cpp).
    if(opened&&!offline)return;
    if(lastReceived.state.revision)Send(lastReceived,hw::Kind::Abort);else if(!outgoing.empty())Send(outgoing.front().packet,hw::Kind::Abort);
    PlayerHidingNativeClear();if(replay.status.prepared){replay.status.failed=true;replay.status.reason=why;}}
void ClearStorage(){status={};load={};local={};remote={};peer=0;opened=offline=false;acknowledged=received=heartbeatAt=lastObserved=0;
    peerHello=sourceBegun=reoffer=false;helloAt=offeredAt=0;outgoing.clear();incoming.clear();lastApplied={};lastReceived={};inside={};plainUse=false;}
hw::Packet Packet(const PlayerHidingState& state){hw::Packet p;p.load=load;p.source=local;p.target=remote;p.state=state;return p;}
bool Writable(const PlayerHidingState& state){uint8_t bytes[hw::MaxBytes];return hw::Encode(Packet(state),bytes,sizeof(bytes))!=0;}
// A place that cannot be told as it is goes out as "hidden, here" from the first state to the last: the partner is concealed at least, and
// nothing behind it waits.
PlayerHidingState Told(const PlayerHidingState& s){
    if(!plainUse||s.phase==PlayerHidingPhase::Outside)return s;
    auto t=s;t.path=player_hiding_catalog::Unlisted();t.alienVariant=0;t.seen=t.motionTracker=false;return t;}
bool Decide(const PlayerHidingState& s){
    if(s.phase==PlayerHidingPhase::Outside)plainUse=false;
    else if(!plainUse&&!Writable(s)){plainUse=true;++plainUses;
        AIMP_WARN("player hiding: %s: its place (%u ids) cannot be sent; told as hidden here",PlayerHidingPlace(s,true).c_str(),s.path.count);}
    return Writable(Told(s));}
void ApplyPending(){const auto n=PlayerHidingNativeRead();if(n.failed){Fail(n.reason);return;}
    if(!incoming.empty()){
        auto& row=incoming.front();if(GetTickCount()-row.first>kNativeApplicationMs){Fail("hiding_native_readback_timeout");return;}
        if(n.applied==row.packet.state.revision){lastApplied=row.packet;if(Send(row.packet,hw::Kind::Applied)){++status.applied;incoming.pop_front();}}
        else if(!n.pending&&n.received<row.packet.state.revision&&HidingKillChannelStartWaits(row.packet.state.revision)){
            static uint32_t told=0;if(told!=row.packet.state.revision){told=row.packet.state.revision;
                AIMP_INFO("player hiding: the partner's next state (%s, revision %u) is here, but the start of its drag-out is still waiting here: that one first",
                    row.packet.state.phase==PlayerHidingPhase::Outside?"outside":"inside",told);}}
        else if(!n.pending&&n.received<row.packet.state.revision)
            // The copy can be in other hands for a moment (a grab, its placement): offered again before it counts as a failure.
            if(!PlayerHidingNativeSubmit(peer,remote.session,local.generation,row.packet.state,row.admitted)&&GetTickCount()-row.first>SubmitMs){
                Fail("hiding_native_submission_refused");return;}
    }
    status.ready=!status.failed&&n.applied&& (offline||acknowledged!=0);
    if(status.ready)status.reason=opened?"native_hiding_ready":"native_hiding_baseline_ready";
}
void Collect(){PlayerHidingState rows[64];bool overflow=false;const auto count=PlayerHidingNativeDrain(rows,64,overflow);
    if(overflow||outgoing.size()+count>64){Fail("hiding_source_journal_overflow");return;}
    for(unsigned i=0;i<count;++i){
        if(!Decide(rows[i])){AIMP_WARN("player hiding: a state (phase %u, revision %u) cannot be sent; hiding starts again",unsigned(rows[i].phase),rows[i].revision);
            Fail("hiding_state_unwritable");return;}      // at once, not after a minute with everything waiting behind it
        Pending p;p.packet=Packet(Told(rows[i]));p.first=GetTickCount();outgoing.push_back(p);}
}
// Only the never-acknowledged baseline (revision 1, Outside) may be re-captured:
// the peer has admitted nothing from us and nothing newer exists (local input
// stays held until admission). Anything else keeps the fatal ordered semantics.
bool BaselineOnly(){return !acknowledged&&outgoing.size()==1&&outgoing.front().packet.state.revision==1&&
    outgoing.front().packet.state.phase==PlayerHidingPhase::Outside;}
void SendHello(uint32_t now){
    if(status.ready||(helloAt&&now-helloAt<HelloMs))return;
    hw::Packet p;p.load=load;p.source=local;p.target=remote;if(Send(p,hw::Kind::Hello)){helloAt=now;++status.hellos;}
}
bool BeginSource(uint32_t now){
    if(sourceBegun)return true;if(!peerHello)return false;
    if(!PlayerHidingNativeSourceBegin(local.generation))return false;
    sourceBegun=true;offeredAt=now;status.reason="awaiting_native_hiding_baseline";return true;
}
void Reoffer(uint32_t now){
    // One fresh capture per refusal, at most every HelloMs: a peer that keeps
    // refusing (its own admission not current) cannot spin us at link speed.
    if(!reoffer||now-offeredAt<HelloMs)return;
    if(!BaselineOnly()){Fail("hiding_baseline_refused_after_newer_state");return;}
    PlayerHidingNativeSourceEnd();outgoing.clear();heartbeatAt=0;reoffer=sourceBegun=false;
    if(!PlayerHidingNativeSourceBegin(local.generation)){Fail("hiding_baseline_recapture_refused");return;}
    sourceBegun=true;offeredAt=now;++status.reoffered;status.reason="reoffering_native_hiding_baseline";
}
// One line when the own player gets into a hiding place and one when it leaves, as it goes out.
void LogSent(const PlayerHidingState& s,uint32_t age){const bool out=s.phase==PlayerHidingPhase::Outside;
    if(out?inside.phase==PlayerHidingPhase::Outside:inside.phase!=PlayerHidingPhase::Outside)return;
    AIMP_INFO("player hiding: own player %s a hiding place: %s; sent %u ms later",out?"left":"entered",PlayerHidingPlace(out?inside:s,true).c_str(),age);
    inside=out?PlayerHidingState{}:s;}
void SendSource(){const auto now=GetTickCount();for(auto& row:outgoing){
    if(now-row.first>kPeerReceiptMs){Fail("hiding_peer_readback_timeout");return;}
    if(row.last)continue;const auto age=now-row.packet.state.sourceMs;
    // An ordered state is sent once; 250 ms always fired at 10 fps. Our own
    // stall that aged the unsent baseline re-captures it instead (Reoffer).
    // A later one is sent late: it is still where the player is, and the peer takes it late (see Receive).
    if(age>kOrderedEventMaxAgeMs&&BaselineOnly()){reoffer=true;return;}
    row.packet.age=uint16_t((std::min<uint32_t>)(age,65535u));if(Send(row.packet,hw::Kind::State)){row.last=now;LogSent(row.packet.state,age);}
    else break;
    // All fresh immutable events enter reliable transport immediately, even
    // while an earlier native animation is starting. ACK is still ordered.
    }
    if(!heartbeatAt||now-heartbeatAt>=100){PlayerHidingState s;uint32_t observed=0;if(PlayerHidingNativeSourceCurrent(s,&observed)){
        const auto sentAt=GetTickCount();auto p=Packet(Told(s));p.kind=hw::Kind::Heartbeat;p.observedMs=observed;
        p.age=uint16_t((std::min<uint32_t>)(sentAt-observed,65535u));if(Send(p,p.kind))heartbeatAt=sentAt;}}
}
bool WriteRecord(uint32_t at,const hw::Packet& p){uint8_t prefix[8]{},bytes[hw::MaxBytes];const auto size=hw::Encode(p,bytes,sizeof(bytes));
    if(!size||at>LimitMs||replay.rowsWritten==MaxRows)return false;hw::Put(prefix,at,4);hw::Put(prefix+4,size,2);
    replay.output.write(reinterpret_cast<char*>(prefix),8);replay.output.write(reinterpret_cast<char*>(bytes),size);
    if(p.kind==hw::Kind::State)replay.recordedRevision=p.state.revision;
    ++replay.rowsWritten;replay.status.durationMs=at;return bool(replay.output);
}
bool Path(std::string& file,uint32_t& start,uint32_t& generation){std::ifstream index(ModuleDir()+"\\aimp-agent\\hiding-recording.path");std::string name;std::getline(index,name);
    if(name.rfind("hiding-recording-",0)!=0||name.size()>100||name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.")!=std::string::npos)return false;
    file=ModuleDir()+"\\aimp-agent\\"+name;std::ifstream in(file,std::ios::binary);uint8_t h[24]{};
    if(!in.read(reinterpret_cast<char*>(h),24)||hw::Get(h,4)!=0x31524448||h[4]!=1||hw::Get(h+5,3)||hw::Get(h+20,4)!=0xC105ED01u||hw::Get(h+8,4)!=GetCurrentProcessId())return false;
    generation=uint32_t(hw::Get(h+12,4));start=uint32_t(hw::Get(h+16,4));const auto current=CharacterSpawnGeneration();
    return generation&&(generation==current||(generation!=UINT32_MAX&&generation+1==current));
}
bool LoadRecord(){uint32_t sourceStart=0,generation=0;if(!Path(replay.path,sourceStart,generation))return false;
    std::ifstream in(replay.path,std::ios::binary);in.seekg(24);uint32_t previous=0,revision=0;hw::Packet latest,first;
    replay.rows.clear();while(in.peek()!=std::char_traits<char>::eof()){
        uint8_t prefix[8]{},bytes[hw::MaxBytes];if(!in.read(reinterpret_cast<char*>(prefix),8)||prefix[6]||prefix[7])return false;
        const auto size=unsigned(hw::Get(prefix+4,2)),at=uint32_t(hw::Get(prefix,4));Record row;row.at=at;
        if(size<hw::Header||size>sizeof(bytes)||at<previous||at>LimitMs||replay.rows.size()==MaxRows||!in.read(reinterpret_cast<char*>(bytes),size)||!hw::Decode(bytes,size,row.packet))return false;
        auto& p=row.packet;if(p.source.generation!=generation||p.kind!=hw::Kind::State&&p.kind!=hw::Kind::Heartbeat)return false;
        if(revision&&(!(p.load==first.load)||!(p.source==first.source)||!(p.target==first.target)))return false;
        if(p.kind==hw::Kind::State){if(!PlayerHidingStateFollows(latest.state,p.state)||p.age>250||p.age!=at-(p.state.sourceMs-sourceStart))return false;
            if(!revision)first=p;revision=p.state.revision;latest=p;}
        else if(!revision||!hw::Same(latest,p))return false;
        if(p.state.sourceMs-sourceStart>at||at-(p.state.sourceMs-sourceStart)>LimitMs)return false;
        if(p.kind==hw::Kind::Heartbeat&&(p.observedMs-sourceStart>at||at-(p.observedMs-sourceStart)>250||p.age!=at-(p.observedMs-sourceStart)))return false;
        replay.rows.push_back(row);previous=at;
    }
    replay.sourceGeneration=generation;replay.status.sourceStartMs=sourceStart;replay.status.durationMs=previous;
    return !in.bad()&&revision&&replay.rows.size()>1&&latest.state.phase==PlayerHidingPhase::Outside;
}
void Inject(const Record& row,bool baseline=false){auto p=row.packet;p.load=load;p.source=remote;p.target=local;const auto now=GetTickCount();
    if(baseline){p.kind=hw::Kind::State;p.state.sourceMs=now;p.state.afterTransitionRevision=0;p.age=0;p.observedMs=0;}
    else{p.state.sourceMs=replay.status.startedMs+(p.state.sourceMs-replay.status.sourceStartMs);
        if(p.kind==hw::Kind::Heartbeat)p.observedMs=replay.status.startedMs+(p.observedMs-replay.status.sourceStartMs);
        const auto at=p.kind==hw::Kind::Heartbeat?p.observedMs:p.state.sourceMs;p.age=uint16_t((std::min<uint32_t>)(now-at,65535u));}
    uint8_t bytes[hw::MaxBytes];const auto n=hw::Encode(p,bytes,sizeof(bytes));if(!n){Fail("hiding_replay_encode_failed");return;}
    HidingChannelReceive(peer,bytes,n);
}
}}
namespace aimp {
bool HidingChannelPrepare(uint64_t host,const uint64_t* ids,unsigned count){
    if(status.failed)return false;const auto n=PlayerHidingNativeRead();if(!n.installed||n.failed){Fail(n.failed?n.reason:"native_hiding_unavailable");return false;}
    if(status.prepared){if(!Has(ids,count,peer)||host!=load.host||!Current()){Fail("hiding_admission_changed");return false;}ApplyPending();return status.ready;}
    const auto l=LoadChannelRead();const auto p=PlayerChannelAdmissionRead();if(!host||!l.gameplayReady||l.restartRequired||l.host!=host||p.host!=host||
        // (Restarted while its owner is in the cupboard, the copy stands free without a physical baseline until this hides it again.)
       !(p.ready||restarted)||!p.bound||p.failed||!Has(ids,count,p.peer)||!(PlayerHidingNativeRetireReady()||(restarted&&PlayerHidingNativeRestartReady())))return false;
    if(!PlayerHidingNativeArm(p.peer,p.peerEpoch,p.generation))return false;
    load={host,l.hostNonce,l.clientNonce,l.sequence};local={p.localEpoch,p.generation};remote={p.peerEpoch,p.peerGeneration};peer=p.peer;
    // The source (our baseline) begins once the peer's Hello arrives; until
    // then only the Hello goes out (see the baseline handshake above).
    status.prepared=true;status.reason="awaiting_peer_hiding_hello";SendHello(GetTickCount());
    return false;
}
bool HidingChannelGameplayOpen(){if(!status.ready||status.failed||!Current())return false;opened=true;PlayerHidingNativeSetRecoverable(true);return true;}
void HidingChannelTick(uint64_t host,const uint64_t* ids,unsigned count,bool gameplayReady){if(offline)return;
    HidingChannelPrepare(host,ids,count);if(!status.prepared||status.failed||!Current())return;
    const auto now=GetTickCount();SendHello(now);
    if(BeginSource(now)){if(acknowledged)PlayerHidingNativeSourceRestore();Collect();if(status.failed)return;Reoffer(now);if(status.failed)return;SendSource();if(status.failed)return;}
    ApplyPending();if(gameplayReady&&!opened)HidingChannelGameplayOpen();
}
bool HidingChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){if(!data||size<4||hw::Get(data,4)!=hw::Magic)return false;
    hw::Packet p;
    // A peer captures its baseline only after our Hello, which we send only
    // once prepared, so nothing of this admission can precede our Prepare.
    if(!status.prepared&&!status.failed&&!offline){++status.early;++status.rejected;return true;}
    if(!status.prepared||status.failed||sender!=peer||!Current()||!hw::Decode(data,size,p)){++status.rejected;return true;}
    ++status.received;const auto now=GetTickCount();
    if(p.kind==hw::Kind::Abort){if(Epochs(p,true)||Epochs(p,false))Fail("peer_hiding_native_failure");else ++status.rejected;return true;}
    if(p.kind==hw::Kind::Applied){if(!Epochs(p,false)){++status.rejected;return true;}
        if(p.state.revision<=acknowledged)return true;
        if(outgoing.empty()||!hw::Same(outgoing.front().packet,p)){++status.rejected;return true;}
        acknowledged=p.state.revision;outgoing.pop_front();return true;
    }
    if(p.kind==hw::Kind::Refused){
        // Only the exact outstanding baseline offer; a refusal of an older
        // offer (already replaced) or after any acknowledgment is ignored.
        if(!Epochs(p,false)||!BaselineOnly()||!hw::Same(outgoing.front().packet,p)){++status.rejected;return true;}
        reoffer=true;++status.refusedByPeer;return true;
    }
    if(!Epochs(p,true)){++status.rejected;return true;}
    if(p.kind==hw::Kind::Hello){peerHello=true;return true;}
    if(p.kind==hw::Kind::State){
        if(p.state.revision<=received){if(p.state.revision==lastApplied.state.revision&&hw::Same(lastApplied,p))Send(p,hw::Kind::Applied);
            else if(p.state.revision==received&&!hw::Same(lastReceived,p))Fail("hiding_source_equivocation");return true;}
        // Twin testbed fault (net/admission_skew.h): refuse a first baseline as a stall would.
        const bool fault=p.state.revision==1&&!received&&admission_skew::TakeBaselineRefusal();
        // After the baseline a state in its turn is taken however late it comes. One refused for its age (a stall of more than 3 s on
        // either side) was never sent again: every later one was out of order, and 60 s on the sender ended the session.
        const bool next=p.state.revision==received+1&&incoming.size()<64;
        uint32_t age=0;if(fault||!next||
            // Ordered state: the shared ordered window. Heartbeats below keep the movement lease.
            !PlayerChannelAdmitScriptedState(peer,remote.session,p.state.sourceMs,p.age,now,&age,TerminalCurrent()&&p.state.phase==PlayerHidingPhase::Outside,kOrderedEventMaxAgeMs)){
            if(received&&next&&!offline)++status.late;else{
            ++status.rejected;
            // A baseline we cannot admit (a stall aged it past the window):
            // ask for a fresh capture rather than losing it. We have admitted
            // nothing from this peer, so its re-captured revision 1 is no
            // equivocation. Later ordered states keep their fatal semantics.
            if(p.state.revision==1&&!received&&Send(p,hw::Kind::Refused))++status.refused;
            return true;}
        }
        if(!PlayerHidingStateFollows(lastReceived.state,p.state)){Fail("hiding_source_transition_invalid");return true;}
        if(received&&lastReceived.state.phase!=PlayerHidingPhase::Outside&&p.state.phase!=PlayerHidingPhase::Outside&&
           !player_hiding_catalog::Same(lastReceived.state.path,p.state.path)){Fail("hiding_authored_path_changed_while_owned");return true;}
        // An admitted peer state proves the peer prepared and saw our Hello.
        peerHello=true;
        Pending row;row.packet=p;row.first=now;row.admitted=now-age;incoming.push_back(row);received=p.state.revision;lastReceived=p;return true;
    }
    if(p.kind==hw::Kind::Heartbeat){uint32_t age=0;
        // A heartbeat is a once-per-frame sample: the peer's movement lease
        // (250 ms at 20+ fps on both ends, net/frame_window.h below that).
        const auto window=PlayerChannelInteractionWindowMs();
        if(p.state.revision!=received||!hw::Same(p,lastReceived)||int32_t(p.observedMs-lastObserved)<0||
           !PlayerChannelAdmitScriptedState(peer,remote.session,p.observedMs,p.age,now,&age,TerminalCurrent()&&hw::Same(p,lastReceived),window)){++status.rejected;return true;}
        lastObserved=p.observedMs;const auto n=PlayerHidingNativeRead();if(n.received==p.state.revision)
            PlayerHidingNativeHeartbeat(peer,remote.session,local.generation,p.state.revision,now-age,window);
        for(auto& row:incoming)if(row.packet.state.revision==p.state.revision)row.admitted=now-age;
        return true;
    }
    ++status.rejected;return true;
}
void HidingChannelReset(){PlayerHidingNativeSourceEnd();PlayerHidingNativeClear();ClearStorage();restarted=false;}
void HidingChannelRestart(){PlayerHidingNativeSourceEnd();PlayerHidingNativeRestart();ClearStorage();restarted=true;}
bool HidingChannelRetireReady(){return PlayerHidingNativeRetireReady();}
HidingChannelSnapshot HidingChannelRead(){return status;}
bool HidingChannelTold(){return status.ready&&!status.failed&&outgoing.empty();}
std::string HidingChannelJson(){const auto n=PlayerHidingNativeRead();std::ostringstream o;o<<"{\"prepared\":"<<(status.prepared?"true":"false")<<",\"ready\":"<<(status.ready?"true":"false")
    <<",\"failed\":"<<(status.failed?"true":"false")<<",\"state\":\""<<status.reason<<"\",\"sent\":"<<status.sent<<",\"received\":"<<status.received<<",\"rejected\":"<<status.rejected<<",\"early\":"<<status.early
    <<",\"hellos\":"<<status.hellos<<",\"peerHello\":"<<(peerHello?"true":"false")<<",\"sourceBegun\":"<<(sourceBegun?"true":"false")
    <<",\"refused\":"<<status.refused<<",\"refusedByPeer\":"<<status.refusedByPeer<<",\"reoffered\":"<<status.reoffered<<",\"late\":"<<status.late
    <<",\"plainUses\":"<<plainUses
    <<",\"native\":{\"installed\":"<<(n.installed?"true":"false")<<",\"active\":"<<(n.active?"true":"false")<<",\"pending\":"<<(n.pending?"true":"false")<<",\"failed\":"<<(n.failed?"true":"false")
    <<",\"retiring\":"<<(n.retiring?"true":"false")<<",\"received\":"<<n.received<<",\"applied\":"<<n.applied<<",\"started\":"<<n.nativeStarted<<",\"stopped\":"<<n.nativeStopped
    <<",\"graphRetained\":"<<(n.graphRetained?"true":"false")<<",\"callbackDrained\":"<<(n.callbackDrained?"true":"false")
    <<",\"graphRetirement\":{\"created\":"<<(n.graphRetirement.created?"true":"false")<<",\"closing\":"<<(n.graphRetirement.closing?"true":"false")
    <<",\"retired\":"<<(n.graphRetirement.retired?"true":"false")<<",\"failed\":"<<(n.graphRetirement.failed?"true":"false")
    <<",\"generation\":"<<n.graphRetirement.generation<<",\"ownerId\":"<<n.graphRetirement.ownerId
    <<",\"shutdownReturned\":"<<(n.graphRetirement.shutdownReturned?"true":"false")<<",\"managerRemoved\":"<<(n.graphRetirement.managerRemoved?"true":"false")
    <<",\"nodes\":"<<n.graphRetirement.nodes<<",\"baseReturns\":"<<n.graphRetirement.baseReturns<<",\"boxes\":"<<n.graphRetirement.boxes
    <<",\"boxReturns\":"<<n.graphRetirement.boxReturns<<",\"allocatorReturns\":"<<n.graphRetirement.allocatorReturns<<",\"reason\":\""<<n.graphRetirement.reason<<"\"}"
    <<",\"searches\":"<<n.searches<<",\"reason\":\""<<n.reason<<"\"}}";return o.str();}
const char* HidingChannelRecordStartAt(uint32_t start){if(replay.status.recording||replay.status.prepared||status.prepared||!Scope()||GetTickCount()-start>250)return "hiding_record_busy_or_scope";
    if(!PlayerHidingNativeSourceBegin(CharacterSpawnGeneration()))return "hiding_source_unavailable";
    replay={};replay.generation=CharacterSpawnGeneration();replay.status.sourceStartMs=start;
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);const auto name="hiding-recording-"+std::to_string(start)+".bin";replay.path=dir+"\\"+name;
    replay.output.open(replay.path,std::ios::binary|std::ios::trunc);uint8_t h[24]{};hw::Put(h,0x31524448,4);h[4]=1;hw::Put(h+8,GetCurrentProcessId(),4);hw::Put(h+12,replay.generation,4);hw::Put(h+16,start,4);
    replay.output.write(reinterpret_cast<char*>(h),24);if(!replay.output){PlayerHidingNativeSourceEnd();return "hiding_record_open_failed";}
    std::ofstream index(dir+"\\hiding-recording.path");index<<name;if(!index){replay.output.close();PlayerHidingNativeSourceEnd();return "hiding_record_index_failed";}
    replay.status.recording=true;replay.status.reason="recording";return "recording";}
const char* HidingChannelRecordStop(){if(replay.status.recording){
    PlayerHidingState rows[64],current;unsigned count=0;
    const bool complete=PlayerHidingNativeSourceFinish(rows,64,count,current);
    const auto now=GetTickCount();
    for(unsigned i=0;i<count&&!replay.status.failed;++i){hw::Packet p;p.load={1,2,3,1};p.source={1,replay.generation};p.target={2,replay.generation};p.state=rows[i];
        p.age=uint16_t((std::min<uint32_t>)(now-p.state.sourceMs,65535u));if(p.age>250||!WriteRecord(now-replay.status.sourceStartMs,p))replay.status.failed=true;}
    if(!complete||current.phase!=PlayerHidingPhase::Outside)replay.status.failed=true;
    replay.output.flush();if(!replay.output)replay.status.failed=true;
    if(!replay.status.failed){uint8_t seal[4];hw::Put(seal,0xC105ED01u,4);replay.output.seekp(20);replay.output.write(reinterpret_cast<char*>(seal),4);replay.output.flush();if(!replay.output)replay.status.failed=true;}
    if(replay.status.failed&&replay.status.reason==std::string("recording"))replay.status.reason="hiding_record_incomplete_or_inside_action";
    replay.output.close();replay.status.recording=false;PlayerHidingNativeSourceEnd();}
    return replay.status.failed?replay.status.reason:"recorded";
}
bool HidingChannelRecordingSource(uint32_t& start){start=0;if(replay.status.recording||replay.status.prepared||!Scope()||!LoadRecord())return false;
    start=replay.status.sourceStartMs;return true;}
const char* HidingChannelReplayPrepare(){if(replay.status.recording||replay.status.prepared||status.prepared||!Scope())return "hiding_replay_busy_or_scope";
    const auto p=PlayerChannelAdmissionRead();const auto player=PlayerChannelReplayRead();if(!player.prepared||!player.baselineReady||p.peer!=ReplayPeer||!p.bound||p.failed)return "awaiting_player_baseline";
    replay={};if(!LoadRecord())return "hiding_record_invalid";
    if(!PlayerHidingNativeRetireReady()||!PlayerHidingNativeArm(p.peer,p.peerEpoch,p.generation))return "hiding_native_unavailable";
    load={ReplayPeer,p.peerEpoch,p.localEpoch,1};local={p.localEpoch,p.generation};remote={p.peerEpoch,p.peerGeneration};peer=ReplayPeer;offline=true;
    status.prepared=true;replay.generation=p.generation;replay.status.prepared=true;replay.status.reason="preparing_native_hiding_baseline";
    Inject(replay.rows.front(),true);return "prepared";}
const char* HidingChannelReplayRunAt(uint32_t start){if(!replay.status.prepared||replay.status.failed||!replay.status.baselineReady||GetTickCount()-start>250)return "hiding_replay_not_ready";
    replay.status.startedMs=start;replay.status.replaying=true;replay.status.reason="replaying";replay.cursor=0;opened=true;
    // The recorded initial Outside state was explicitly consumed as bootstrap.
    // Keep its exact mapped identity for subsequent immutable heartbeats.
    auto first=replay.rows.front().packet;first.load=load;first.source=remote;first.target=local;
    first.state.sourceMs=start+(first.state.sourceMs-replay.status.sourceStartMs);lastReceived=lastApplied=first;
    return "replaying";}
const char* HidingChannelReplayStop(){replay.status.replaying=false;replay.status.prepared=false;PlayerHidingNativeClear();ClearStorage();return replay.status.failed?replay.status.reason:"stopped";}
void HidingChannelLocalTick(){const auto now=GetTickCount();
    if(replay.status.recording){if(replay.generation!=CharacterSpawnGeneration()||now-replay.status.sourceStartMs>LimitMs){replay.status.failed=true;replay.status.reason="hiding_record_lifetime_changed";HidingChannelRecordStop();return;}
        PlayerHidingState states[64];bool overflow=false;const auto count=PlayerHidingNativeDrain(states,64,overflow);if(overflow){replay.status.failed=true;replay.status.reason="hiding_record_overflow";HidingChannelRecordStop();return;}
        auto packet=[&](const PlayerHidingState& state){hw::Packet p;p.load={1,2,3,1};p.source={1,replay.generation};p.target={2,replay.generation};p.state=state;return p;};
        for(unsigned i=0;i<count;++i){const auto capturedAt=GetTickCount();auto p=packet(states[i]);p.age=uint16_t((std::min<uint32_t>)(capturedAt-p.state.sourceMs,65535u));if(!WriteRecord(capturedAt-replay.status.sourceStartMs,p)){replay.status.failed=true;replay.status.reason="hiding_record_write_failed";HidingChannelRecordStop();return;}}
        if(now-replay.lastHeartbeat>=100){PlayerHidingState state;uint32_t observed=0;if(PlayerHidingNativeSourceCurrent(state,&observed)&&state.revision==replay.recordedRevision){
            const auto capturedAt=GetTickCount();auto p=packet(state);p.kind=hw::Kind::Heartbeat;p.observedMs=observed;p.age=uint16_t((std::min<uint32_t>)(capturedAt-observed,65535u));
            if(!WriteRecord(capturedAt-replay.status.sourceStartMs,p)){replay.status.failed=true;replay.status.reason="hiding_record_heartbeat_failed";HidingChannelRecordStop();return;}replay.lastHeartbeat=capturedAt;}}
    }
    if(!replay.status.prepared)return;if(replay.generation!=CharacterSpawnGeneration()||!Current()){Fail("hiding_replay_identity_changed");return;}
    ApplyPending();if(status.failed)return;if(!replay.status.replaying){replay.status.baselineReady=PlayerHidingNativeRead().applied==1;return;}
    const auto elapsed=now-replay.status.startedMs;while(replay.cursor<replay.rows.size()&&replay.rows[replay.cursor].at<=elapsed){
        const auto& row=replay.rows[replay.cursor++];if(row.packet.kind==hw::Kind::State&&row.packet.state.revision==1)continue;Inject(row);if(status.failed)return;}
    ApplyPending();if(replay.cursor==replay.rows.size()&&incoming.empty()){
        const auto n=PlayerHidingNativeRead();if(n.active){Fail("hiding_replay_ended_inside_authored_action");return;}
        replay.status.finished=true;replay.status.replaying=false;replay.status.reason="native_hiding_replay_complete";
    }
}
HidingReplaySnapshot HidingChannelReplayRead(){return replay.status;}
}
