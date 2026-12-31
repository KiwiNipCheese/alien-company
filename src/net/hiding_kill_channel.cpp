#include "net/hiding_kill_channel.h"
#include "net/session_timeouts.h"
#include "net/frame_window.h"
#include "core/log.h"
#include "net/hiding_kill_wire.h"
#include "net/hiding_search_wire.h"
#include "game/player_hiding_native.h"
#include "net/hiding_channel.h"
#include "net/alien_channel.h"
#include "net/player_channel.h"
#include "net/load_channel.h"
#include "net/npc_position_channel.h"
#include "net/transport.h"
#include "game/player_hiding_kill_native.h"
#include "game/full_player_copy.h"
#include "game/native_health_sync.h"
#include "game/alien_lifecycle_native.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/tech_comms_scope.h"
#include "core/config.h"
#include <windows.h>
#include <deque>
#include <fstream>
#include <sstream>
#include <vector>
#include <algorithm>
using namespace aimp::session_timeouts;
namespace aimp {namespace {
namespace kw=hiding_kill_wire;namespace hk=hiding_kill;
constexpr uint64_t ReplayHost=0xfffffffffffffffeULL,ReplaySelf=0xfffffffffffffffdULL;
constexpr uint32_t RecordMagic=0x31524b48,Seal=0xc105ed01,Limit=120000,MaxRows=1024;
HidingKillChannelSnapshot status;kw::Packet envelope;uint64_t peer=0,self=0;bool offline=false;
bool terminal=false;uint32_t terminalAt=0;uint64_t terminalRevision=0;
struct Pending {kw::Packet packet;uint32_t queued=0,mapped=0,sent=0,window=250;};
std::deque<Pending> outgoing,incoming;hk::Event sourceLast,receivedLast,appliedLast;
// The partner's (the host's) own drag-out is only shown here: what became of the host comes with its health and its hiding state. One that
// cannot begin any more is let go, acknowledged like the others, and the feature goes on. Client: that action; host: one it cannot tell.
uint64_t notShown=0,untold=0;
void NotShown(uint64_t revision,const char* why){if(notShown==revision)return;notShown=revision;++status.notShown;
    AIMP_WARN("hiding kill: the partner's drag-out (revision %llu) is not shown here: %s",static_cast<unsigned long long>(revision),why);}
struct Row {uint32_t at=0;kw::Packet packet;};
struct Replay {HidingKillReplaySnapshot status;uint32_t generation=0,sourceGeneration=0,count=0;size_t cursor=0;std::ofstream file;std::vector<Row> rows;std::string path;};
Replay replay;
// HKS1, the locker-search QTE relay (net/hiding_search_wire.h): idempotent
// state, sent on change and every kSearchResendMs until the other side holds it.
namespace sw=hiding_search_wire;
constexpr uint32_t kSearchResendMs=500;
struct SearchLink {uint32_t sentSerial=0,sentAt=0,sentResolved=0,doneSerial=0,peerResolved=0,lastSerial=0,sent=0,received=0,rejected=0,unbound=0;
    uint8_t sentPhase=0,sentVerdict=0;};
SearchLink searchLink;
bool Has(const uint64_t* ids,unsigned n,uint64_t id){if(!ids)return false;for(unsigned i=0;i<n;++i)if(ids[i]==id)return true;return false;}
bool Scope(){const auto c=CheckpointRead();const auto& config=Config::Get();return config.mode=="off"&&!config.multiplayerAlpha&&!config.lobbyEnabled&&SteamTransport::Get().Peers().empty()&&
    c.valid&&!c.pending&&!c.busy&&c.currentSlot==1&&CharacterSpawnGeneration()&&level_scope::MatchesInstalled(ModuleDir());}
bool Host(){return self==envelope.load.host;}
bool TerminalCurrent(){
    if(!terminal||GetTickCount()-terminalAt>=5000||!NativePlayerHealthTerminalDrainActive())return false;
    const auto n=FullPlayerRemoteGetSnapshot();const auto own=Host()?envelope.source:envelope.target,other=Host()?envelope.target:envelope.source;
    return n.bound&&n.verified&&!n.active&&n.restartRequired&&!n.nativeDestroyDispatched&&
        !std::strcmp(n.reason,"player_death_restart_required")&&n.peerId==peer&&n.epoch==other.session&&n.generation==own.generation;
}
bool Current(){if(replay.status.recording)return Scope()&&replay.generation==CharacterSpawnGeneration();
    const auto own=Host()?envelope.source:envelope.target,other=Host()?envelope.target:envelope.source;
    const auto p=PlayerChannelAdmissionRead();if(!status.prepared||!p.bound||(p.failed&&!TerminalCurrent())||p.peer!=peer||p.localEpoch!=own.session||p.peerEpoch!=other.session||
       p.generation!=own.generation||p.peerGeneration!=other.generation||CharacterSpawnGeneration()!=p.generation)return false;
    if(offline)return replay.status.prepared&&Scope();
    const auto l=LoadChannelRead();return l.gameplayReady&&!l.restartRequired&&l.host==envelope.load.host&&l.hostNonce==envelope.load.hostNonce&&l.clientNonce==envelope.load.clientNonce&&l.sequence==envelope.load.sequence;
}
// Envelope always records host->client direction; local validation above uses
// role-specific endpoint epochs, independent of who originated the hiding state.
bool Epochs(const kw::Packet& p){return p.load==envelope.load&&p.source==envelope.source&&p.target==envelope.target;}
bool Send(kw::Packet p,kw::Kind kind){p.kind=kind;uint8_t bytes[kw::MaxBytes];const auto n=kw::Encode(p,bytes,sizeof(bytes));if(!n)return false;
    if(offline){++status.sent;return true;}if(SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable)){++status.sent;return true;}return false;}
void Fail(const char* why){if(status.failed)return;status.failed=true;status.ready=false;status.reason=why;
    AIMP_WARN("hiding kill channel: failed: %s",why);
    if(receivedLast.revision){auto p=envelope;p.event=receivedLast;Send(p,kw::Kind::Abort);}else if(!outgoing.empty())Send(outgoing.front().packet,kw::Kind::Abort);
    PlayerHidingKillNativeSourceEnd();PlayerHidingKillNativeClear(true);if(replay.status.prepared||replay.status.recording){replay.status.failed=true;replay.status.reason=why;}}
void ResetStorage(){searchLink={};status={};envelope={};peer=self=0;offline=terminal=false;terminalAt=0;terminalRevision=0;outgoing.clear();incoming.clear();sourceLast={};receivedLast={};appliedLast={};notShown=untold=0;}
bool Write(const kw::Packet& p){const auto at=GetTickCount()-replay.status.sourceStartMs;uint8_t bytes[kw::MaxBytes],h[8]{};const auto n=kw::Encode(p,bytes,sizeof(bytes));
    if(!n||replay.count==MaxRows||at>Limit)return false;kw::Put(h,at,4);kw::Put(h+4,n,2);replay.file.write(reinterpret_cast<char*>(h),8);replay.file.write(reinterpret_cast<char*>(bytes),n);
    ++replay.count;replay.status.durationMs=at;return bool(replay.file);}
// How old an event may be at the client: a Begin starts the native kill and
// must be fresh, the host's movement lease plus one retransmission on the
// measured link (PlayerChannelInteractionWindowMs, 250 ms at 20+ fps and ~0 ms
// RTT). Active continues an action already running; the native side never
// judges its age, so it gets the shared ordered-event window and lateness alone
// never ends the session there. Ended is never judged by age.
uint32_t EventWindowMs(hk::Phase phase){return phase==hk::Phase::Begin?PlayerChannelInteractionWindowMs():kOrderedEventMaxAgeMs;}
void SendSource(){const auto now=GetTickCount();for(auto& row:outgoing){if(now-row.queued>kPeerReceiptMs){Fail("hiding_kill_peer_receipt_timeout");return;}
    // Captured in a native phase, first sent at the next Present: up to a frame
    // old (250 ms floor, net/frame_window.h). Older is our own stall, or a send
    // the transport refused (Steam's queue full): retried while the client could
    // still admit it, so with the same retransmission allowance its window has.
    if(!row.sent){const auto age=now-row.packet.event.sourceMs;
        const auto limit=row.packet.event.phase==hk::Phase::Begin?
            frame_window::ReliableWindowMs(frame_window::SourceAge(250,frame_window::LocalFrameMs())):kOrderedEventMaxAgeMs;
        if(age>limit&&row.packet.event.phase!=hk::Phase::Ended){Fail("hiding_kill_source_expired");return;}
        row.packet.age=uint16_t((std::min<uint32_t>)(age,65535u));if(!Send(row.packet,kw::Kind::Event))break;row.sent=now;}}
    if(!outgoing.empty()&&outgoing.front().sent&&now-outgoing.front().sent>=100){auto& row=outgoing.front();if(Send(row.packet,kw::Kind::Event))row.sent=now;}}
void Apply(){const auto n=PlayerHidingKillNativeRead();if(n.failed){Fail(n.reason);return;}if(incoming.empty())return;
    auto& row=incoming.front();if(GetTickCount()-row.queued>kNativeApplicationMs){Fail("hiding_kill_native_receipt_timeout");return;}
    if(hk::Same(n.applied,row.packet.event)){if(Send(row.packet,kw::Kind::Applied)){appliedLast=row.packet.event;++status.applied;incoming.pop_front();}return;}
    if(n.pending)return;AlienReplicaOwnerBinding owner;
    {const auto& e=row.packet.event;const bool stale=e.victim==npc_paired::Victim::HostPlayer&&e.phase==hk::Phase::Begin&&notShown!=e.revision&&
        GetTickCount()-row.mapped>(std::min)(row.window,frame_window::kLeaseMaxMs);
    if(stale)NotShown(e.revision,n.active?"another drag-out is still playing":PlayerHidingNativeRead().applied>e.hidingRevision?"he is shown further on already":
        PlayerHidingNativeRead().applied<e.hidingRevision?"the state it begins from is not shown yet":n.reason);
    if(notShown==e.revision&&e.revision){if(Send(row.packet,kw::Kind::Applied)){appliedLast=e;++status.applied;incoming.pop_front();}return;}}
    if(PlayerHidingNativeTwinStartLate()&&row.packet.event.phase==hk::Phase::Begin&&row.packet.event.victim==npc_paired::Victim::HostPlayer&&GetTickCount()-row.queued<100){
        static uint64_t told=0;if(told!=row.packet.event.revision){told=row.packet.event.revision;AIMP_INFO("hiding kill: twin: the start (revision %llu) waits 100 ms",static_cast<unsigned long long>(told));}return;}
    // Native submit rechecks exact attacker, victim, hiding revision, and the
    // authored type5/action18 ownership before either animation can execute.
    // A pull-out's attacker is a Joe: only the generic replica below can name it.
    if(!hk::Pullout(row.packet.event.variant)&&AlienLifecycleNativeBinding(owner)){
        if(owner.incarnation==row.packet.event.alienIncarnation)PlayerHidingKillNativeSubmit(owner,row.packet.event,row.mapped,row.window);return;}
    // Generic NPC sync (the default): the passive replica of the host's Alien
    // path, with the incarnation the host's NPC stream names for it.
    NpcPositionActor replica;uint32_t incarnation=0;
    if(NpcPositionChannelReplica(row.packet.event.alienPath,replica,incarnation)&&incarnation==row.packet.event.alienIncarnation)
        PlayerHidingKillNativeSubmitGeneric(replica,incarnation,row.packet.event,row.mapped,row.window);
}
bool SendSearch(sw::Packet p){p.load=envelope.load;p.source=envelope.source;p.target=envelope.target;uint8_t bytes[sw::MaxBytes];
    const auto n=sw::Encode(p,bytes,sizeof(bytes));if(!n)return false;if(!SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable))return false;++searchLink.sent;return true;}
void SearchHostTick(){const auto s=PlayerHidingKillNativeSearchRead();if(!s.serial||searchLink.doneSerial==s.serial)return;const auto now=GetTickCount();
    const uint8_t phase=uint8_t(s.ended?sw::Phase::Ended:sw::Phase::Searching);
    const bool changed=s.serial!=searchLink.sentSerial||phase!=searchLink.sentPhase||s.resolved!=searchLink.sentResolved;
    if(!changed&&now-searchLink.sentAt<kSearchResendMs)return;
    uint32_t incarnation=0;if(!AlienChannelSourceIdentity(s.alien,incarnation)&&!NpcPositionChannelSourceIncarnation(s.alien,incarnation))return;
    if(s.alien.path.count>sw::MaxPath)return;
    sw::Packet p;p.kind=sw::Kind::Search;p.serial=s.serial;p.hidingRevision=s.hidingRevision;p.sourceMs=s.startedMs;p.alienIncarnation=incarnation;
    p.resolved=s.resolved;p.phase=phase;p.alienPath=s.alien.path;
    if(!SendSearch(p))return;searchLink.sentSerial=s.serial;searchLink.sentPhase=phase;searchLink.sentResolved=s.resolved;searchLink.sentAt=now;
    // The client holds the settled, ended search: one more packet carried it.
    if(s.resolved==s.serial&&phase==uint8_t(sw::Phase::Ended))searchLink.doneSerial=s.serial;}
void SearchClientTick(){const auto r=PlayerHidingNativeSearchRelayRead();if(!r.serial||!r.verdict||searchLink.peerResolved>=r.serial)return;const auto now=GetTickCount();
    if(r.serial==searchLink.sentSerial&&r.verdict==searchLink.sentVerdict&&now-searchLink.sentAt<kSearchResendMs)return;
    sw::Packet p;p.kind=sw::Kind::Verdict;p.serial=r.serial;p.phase=r.verdict;p.sourceMs=r.verdictMs?r.verdictMs:r.receivedMs;
    if(SendSearch(p)){searchLink.sentSerial=r.serial;searchLink.sentVerdict=r.verdict;searchLink.sentAt=now;}}
bool SearchReceive(const uint8_t* data,unsigned size){sw::Packet p;
    if(!status.prepared||status.failed||!Current()||!sw::Decode(data,size,p)||!(p.load==envelope.load&&p.source==envelope.source&&p.target==envelope.target)){++searchLink.rejected;return true;}
    ++searchLink.received;
    if(Host()){if(p.kind!=sw::Kind::Verdict){++searchLink.rejected;return true;}PlayerHidingKillNativeSearchVerdict(p.serial,p.phase);return true;}
    if(p.kind!=sw::Kind::Search||p.serial<searchLink.lastSerial){++searchLink.rejected;return true;}
    searchLink.lastSerial=p.serial;if(p.resolved>searchLink.peerResolved)searchLink.peerResolved=p.resolved;
    // The searcher: the client's passive replica of the host's Alien (generic NPC sync).
    NpcPositionActor replica;uint32_t incarnation=0;uintptr_t searcher=0;
    if(NpcPositionChannelReplica(p.alienPath,replica,incarnation)&&incarnation==p.alienIncarnation)searcher=replica.body;else ++searchLink.unbound;
    PlayerHidingNativeSearchRelay(p.serial,p.phase==uint8_t(sw::Phase::Ended),searcher);return true;}
// ,"searchRelay":{...}: the host's search (native) and the link, or the client's relayed prompt.
std::string SearchJson(){std::ostringstream o;const auto now=GetTickCount();const auto& l=searchLink;
    o<<",\"searchRelay\":{\"sent\":"<<l.sent<<",\"received\":"<<l.received<<",\"rejected\":"<<l.rejected<<",\"unbound\":"<<l.unbound
     <<",\"peerResolved\":"<<l.peerResolved;
    const auto h=PlayerHidingKillNativeSearchRead();
    o<<",\"host\":{\"serial\":"<<h.serial<<",\"active\":"<<(h.active?"true":"false")<<",\"ended\":"<<(h.ended?"true":"false")
     <<",\"natural\":"<<(h.natural?"true":"false")<<",\"verdict\":"<<unsigned(h.verdict)<<",\"resolved\":"<<h.resolved
     <<",\"applied\":"<<(h.applied?"true":"false")<<",\"timedOut\":"<<(h.timedOut?"true":"false")<<",\"leverArmed\":"<<(h.leverArmed?"true":"false")
     <<",\"leverRadius\":"<<h.leverRadius<<",\"alienDistance\":"<<h.alienDistance<<",\"alienId\":"<<h.alien.id
     <<",\"ageMs\":"<<(h.startedMs?now-h.startedMs:0u)<<",\"verdictAfterMs\":"<<(h.verdictMs?h.verdictMs-h.startedMs:0u)
     <<",\"begins\":"<<h.begins<<",\"ends\":"<<h.ends<<",\"started\":"<<h.started<<",\"won\":"<<h.won<<",\"failed\":"<<h.failed
     <<",\"refused\":"<<h.refused<<",\"timeouts\":"<<h.timeouts<<",\"grants\":"<<h.grants<<",\"late\":"<<h.late<<",\"reason\":\""<<h.reason<<"\"}";
    const auto c=PlayerHidingNativeSearchRelayRead();const auto rel=[&](uint32_t at){return at&&c.startedMs?int32_t(at-c.startedMs):-1;};
    o<<",\"client\":{\"serial\":"<<c.serial<<",\"begun\":"<<(c.begun?"true":"false")<<",\"ended\":"<<(c.ended?"true":"false")
     <<",\"verdict\":"<<unsigned(c.verdict)<<",\"boundSearcher\":"<<(c.boundSearcher?"true":"false")<<",\"responder\":"<<(c.responder?"true":"false")
     <<",\"qteMs\":"<<rel(c.qteMs)<<",\"pressedMs\":"<<rel(c.pressedMs)<<",\"endMs\":"<<rel(c.endMs)<<",\"safeMs\":"<<rel(c.safeMs)
     <<",\"releasedMs\":"<<rel(c.releasedMs)<<",\"verdictMs\":"<<rel(c.verdictMs)<<",\"relayed\":"<<c.relayed<<",\"refused\":"<<c.refused
     <<",\"localEnds\":"<<c.localEnds<<",\"reason\":\""<<c.reason<<"\"}";
    const auto m=PlayerHidingNativeLocalSearchRead();const auto own=[&](uint32_t at){return at&&m.searchMs?int32_t(at-m.searchMs):-1;};
    o<<",\"local\":{\"searches\":"<<m.searches<<",\"flare\":"<<m.flare<<",\"revision\":"<<m.revision<<",\"searcher\":"<<m.searcher<<",\"verdict\":"<<unsigned(m.verdict)
     <<",\"ageMs\":"<<(m.searchMs?now-m.searchMs:0u)<<",\"qteMs\":"<<own(m.qteMs)<<",\"pressedMs\":"<<own(m.pressedMs)<<",\"safeMs\":"<<own(m.safeMs)
     <<",\"releasedMs\":"<<own(m.releasedMs)<<",\"verdictMs\":"<<own(m.verdictMs)<<"}}";
    return o.str();}
bool LoadRecord(){std::ifstream index(ModuleDir()+"\\aimp-agent\\hiding-kill-recording.path");std::string name;std::getline(index,name);
    if(name.rfind("hiding-kill-recording-",0)!=0||name.size()>100||name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.")!=std::string::npos)return false;
    replay.path=ModuleDir()+"\\aimp-agent\\"+name;std::ifstream in(replay.path,std::ios::binary);uint8_t h[32]{};
    if(!in.read(reinterpret_cast<char*>(h),32)||kw::Get(h,4)!=RecordMagic||h[4]!=1||kw::Get(h+5,3)||kw::Get(h+8,4)!=GetCurrentProcessId()||kw::Get(h+20,4)!=Seal)return false;
    const auto generation=uint32_t(kw::Get(h+12,4)),start=uint32_t(kw::Get(h+16,4)),duration=uint32_t(kw::Get(h+24,4)),count=uint32_t(kw::Get(h+28,4)),current=CharacterSpawnGeneration();
    if(!generation||(generation!=current&&(generation==UINT32_MAX||generation+1!=current))||duration>Limit||count>MaxRows)return false;
    replay.rows.clear();hk::Event previous;kw::Packet first;uint32_t at=0;
    while(in.peek()!=std::char_traits<char>::eof()){uint8_t prefix[8]{},bytes[kw::MaxBytes];Row row;
        if(!in.read(reinterpret_cast<char*>(prefix),8)||prefix[6]||prefix[7])return false;const auto size=unsigned(kw::Get(prefix+4,2));row.at=uint32_t(kw::Get(prefix,4));
        if(size<kw::Header||size>sizeof(bytes)||row.at<at||row.at>duration||replay.rows.size()==MaxRows||!in.read(reinterpret_cast<char*>(bytes),size)||!kw::Decode(bytes,size,row.packet))return false;
        const auto& p=row.packet;const auto& e=p.event;if(p.kind!=kw::Kind::Event||e.victim!=npc_paired::Victim::HostPlayer||p.source.generation!=generation||p.target.generation!=generation||!kw::Follows(previous,e)||
           e.sourceMs-start>row.at||row.at-(e.sourceMs-start)!=p.age||(e.phase!=hk::Phase::Ended&&p.age>250)||e.hiding.sourceMs-start>e.sourceMs-start)return false;
        if(previous.revision&&(!(p.load==first.load)||!(p.source==first.source)||!(p.target==first.target)))return false;
        if(!previous.revision)first=p;previous=e;at=row.at;replay.rows.push_back(row);
    }
    if(in.bad()||replay.rows.size()!=count||(previous.revision&&previous.phase!=hk::Phase::Ended))return false;
    replay.sourceGeneration=generation;replay.status.sourceStartMs=start;replay.status.durationMs=duration;return true;
}
}}
namespace aimp {
bool HidingKillChannelPrepare(uint64_t host,const uint64_t* ids,unsigned count){if(status.failed)return false;
    if(status.prepared){if(!Has(ids,count,peer)||host!=envelope.load.host||!Current()){Fail("hiding_kill_admission_changed");return false;}return status.ready;}
    const auto p=PlayerChannelAdmissionRead();const auto l=LoadChannelRead();const auto native=PlayerHidingKillNativeRead();
    if(!host||!p.ready||!p.bound||p.failed||p.host!=host||!Has(ids,count,p.peer)||!l.gameplayReady||l.restartRequired||!HidingChannelRead().ready||!AlienChannelRead().ready)return false;
    if(!native.available||native.failed){Fail(native.failed?native.reason:"hiding_kill_native_unavailable");return false;}
    self=SteamTransport::Get().SelfSteamId();peer=p.peer;envelope.load={host,l.hostNonce,l.clientNonce,l.sequence};
    // Store canonical host->client packet epochs even on the host endpoint.
    envelope.source={self==host?p.localEpoch:p.peerEpoch,self==host?p.generation:p.peerGeneration};
    envelope.target={self==host?p.peerEpoch:p.localEpoch,self==host?p.peerGeneration:p.generation};
    const npc_position::Epoch epoch{l.hostNonce,l.clientNonce,envelope.source.generation,envelope.target.generation};
    if(!PlayerHidingKillNativePrepare(host,self,epoch,peer,p.peerEpoch,p.generation)||(self==host&&!PlayerHidingKillNativeSourceBegin(p.generation))){Fail("hiding_kill_native_prepare_refused");return false;}
    status.prepared=status.ready=true;status.reason="native_hiding_kill_ready";return true;
}
bool HidingKillChannelStartWaits(uint32_t revision){
    if(offline||!status.prepared||status.failed||Host()||incoming.empty()||PlayerHidingNativeTwinUnrepaired())return false;
    const auto& row=incoming.front();const auto& e=row.packet.event;
    return e.victim==npc_paired::Victim::HostPlayer&&e.phase==hk::Phase::Begin&&revision>e.hidingRevision&&notShown!=e.revision&&!PlayerHidingKillNativeRead().active&&
        GetTickCount()-row.mapped<=(std::min)(row.window,frame_window::kLeaseMaxMs);}
void HidingKillChannelCollectSource(){if((!status.prepared&&!replay.status.recording)||status.failed||(!replay.status.recording&&!Host()))return;
    hk::Event e;NpcPositionActor actor;unsigned drained=0;
    while(PlayerHidingKillNativeCapture(e,actor)){if(++drained>64||outgoing.size()==64){Fail("hiding_kill_source_overflow");return;}
        if(terminal&&(e.revision!=terminalRevision||e.phase!=hk::Phase::Ended)){Fail("hiding_kill_new_source_after_death");return;}
        // The legacy channel's lifecycle incarnation, else the id the generic NPC stream names.
        uint32_t incarnation=0;if(!AlienChannelSourceIdentity(actor,incarnation)&&!NpcPositionChannelSourceIncarnation(actor,incarnation)){
            // The host's own pull-out by a Joe the friend does not have (yet): not told.
            if(hk::Pullout(e.variant)&&e.victim==npc_paired::Victim::HostPlayer&&(untold==e.revision||e.phase==hk::Phase::Begin)){
                untold=e.revision;PlayerHidingKillNativeCaptured(e);continue;}
            Fail("hiding_kill_source_incarnation_missing");return;}
        if(untold==e.revision){PlayerHidingKillNativeCaptured(e);continue;}
        const auto native=e;e.alienIncarnation=incarnation;if(!kw::Follows(sourceLast,e)){Fail("hiding_kill_source_order_invalid");return;}
        auto p=envelope;p.event=e;const auto now=GetTickCount();p.age=uint16_t((std::min<uint32_t>)(now-e.sourceMs,65535u));
        if(replay.status.recording){if(!Write(p)){Fail("hiding_kill_record_write_failed");return;}}
        else{
        // One that cannot be sent would hold up every later one for a minute.
        uint8_t bytes[kw::MaxBytes];auto probe=p;probe.kind=kw::Kind::Event;
        if(!kw::Encode(probe,bytes,sizeof(bytes))){
            AIMP_WARN("hiding kill: an event in a place of %u ids cannot be sent; the hiding kill starts again",e.hiding.path.count);Fail("hiding_kill_event_unwritable");return;}
        outgoing.push_back({p,now,now-p.age,0});}
    sourceLast=e;PlayerHidingKillNativeCaptured(native);
    }
    if(!replay.status.recording)SendSource();
}
bool HidingKillChannelSourceRetired(){if(!status.prepared&&!replay.status.recording)return true;const auto n=PlayerHidingKillNativeRead();
    return !status.failed&&!n.failed&&!n.active&&!n.pending&&!n.retiring&&outgoing.empty()&&(!sourceLast.revision||sourceLast.phase==hk::Phase::Ended);}
void HidingKillChannelTick(uint64_t host,const uint64_t* ids,unsigned count){if(offline)return;HidingKillChannelPrepare(host,ids,count);
    if(!status.prepared||status.failed||!Current())return;if(Host()){HidingKillChannelCollectSource();SearchHostTick();}else{Apply();SearchClientTick();}
    const auto n=PlayerHidingKillNativeRead();if(n.failed)Fail(n.reason);}
bool HidingKillChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(data&&size>=4&&kw::Get(data,4)==sw::Magic){if(sender!=peer||offline){++searchLink.rejected;return true;}return SearchReceive(data,size);}
    if(!data||size<4||kw::Get(data,4)!=kw::Magic)return false;kw::Packet p;
    if(!status.prepared||status.failed||sender!=peer||!Current()||!kw::Decode(data,size,p)||!Epochs(p)){++status.rejected;return true;}++status.received;
    if(p.kind==kw::Kind::Abort){Fail("peer_hiding_kill_failure");return true;}
    if(Host()){if(p.kind!=kw::Kind::Applied){++status.rejected;return true;}if(!outgoing.empty()&&kw::Same(outgoing.front().packet,p)){outgoing.pop_front();++status.applied;}return true;}
    if(p.kind!=kw::Kind::Event){++status.rejected;return true;}
    if(p.event.revision<receivedLast.revision||(p.event.revision==receivedLast.revision&&p.event.sequence<=receivedLast.sequence)){
        if(hk::Same(p.event,appliedLast))Send(p,kw::Kind::Applied);else if(p.event.revision==receivedLast.revision&&p.event.sequence==receivedLast.sequence&&!hk::Same(p.event,receivedLast))Fail("hiding_kill_source_equivocation");return true;}
    if(terminal&&(p.event.revision!=terminalRevision||p.event.phase!=hk::Phase::Ended)){Fail("hiding_kill_new_action_after_death");return true;}
    // A kill event is sampled once per host frame. Identity and order are
    // checked against the admitted player clock with the ordered-event window;
    // the event's own window (EventWindowMs) then judges its age, so lateness
    // is reported apart from an identity or order fault.
    const auto now=GetTickCount();const auto window=EventWindowMs(p.event.phase);uint32_t age=0;
    if(incoming.size()==64||!kw::Follows(receivedLast,p.event)||
       (p.event.phase!=hk::Phase::Ended&&!PlayerChannelAdmitScriptedState(peer,envelope.source.session,p.event.sourceMs,p.age,now,&age,false,kOrderedEventMaxAgeMs))){Fail("hiding_kill_authority_or_order_invalid");return true;}
    if(p.event.phase!=hk::Phase::Ended&&age>window){
        if(p.event.victim==npc_paired::Victim::HostPlayer){NotShown(p.event.revision,"it came too late");incoming.push_back({p,now,now-age,0,window});receivedLast=p.event;Apply();return true;}
        // Only a Begin can get here (Active's window is the ordered one). A kill
        // is a one-shot native action at the host's capture time: a resend is
        // no fresher, so there is no retry to wait for.
        AIMP_ERR("hiding kill: Begin revision %llu arrived %u ms after its capture, past its %u ms window (link rtt %u ms, network %u ms)",
            static_cast<unsigned long long>(p.event.revision),age,window,frame_window::RttMs(),frame_window::NetRttMs());
        Fail("hiding_kill_begin_late_restart_required");return true;
    }
    incoming.push_back({p,now,now-age,0,window});receivedLast=p.event;Apply();return true;
}
void HidingKillChannelReset(bool live){PlayerHidingKillNativeSourceEnd();PlayerHidingKillNativeClear(live);ResetStorage();}
bool HidingKillChannelRetireReady(){return PlayerHidingKillNativeRetireReady();}
bool HidingKillChannelDrainTerminal(){
    if(!status.prepared||status.failed)return false;
    if(!terminal){
        if(!NativePlayerHealthTerminalDrainActive())return false;
        // Drain already captured receipts before freezing the action identity.
        // The native death lease cannot admit another authored Begin.
        if(Host())HidingKillChannelCollectSource();
        if(status.failed)return false;
        terminal=true;terminalAt=GetTickCount();terminalRevision=Host()?sourceLast.revision:receivedLast.revision;
    }
    if(!TerminalCurrent()||!Current()){Fail("hiding_kill_terminal_lifetime_expired");return false;}
    if(Host())HidingKillChannelCollectSource();else Apply();
    const auto n=PlayerHidingKillNativeRead();if(n.failed){Fail(n.reason);return false;}
    const bool ended=Host()?HidingKillChannelSourceRetired():
        (!n.active&&!n.pending&&!n.retiring&&incoming.empty()&&
         (!receivedLast.revision||(receivedLast.phase==hk::Phase::Ended&&hk::Same(receivedLast,appliedLast))));
    if(ended)status.reason="native_hiding_kill_terminal_drained";
    return !ended&&!status.failed;
}
HidingKillChannelSnapshot HidingKillChannelRead(){return status;}
std::string HidingKillChannelJson(){const auto n=PlayerHidingKillNativeRead();std::ostringstream o;o<<"{\"ready\":"<<(status.ready?"true":"false")<<",\"failed\":"<<(status.failed?"true":"false")
    <<",\"state\":\""<<status.reason<<"\",\"sent\":"<<status.sent<<",\"received\":"<<status.received<<",\"rejected\":"<<status.rejected<<",\"applied\":"<<status.applied
    <<",\"native\":{\"available\":"<<(n.available?"true":"false")<<",\"active\":"<<(n.active?"true":"false")<<",\"pending\":"<<(n.pending?"true":"false")
    <<",\"failed\":"<<(n.failed?"true":"false")<<",\"retiring\":"<<(n.retiring?"true":"false")<<",\"started\":"<<n.started<<",\"completed\":"<<n.completed
    <<",\"graphRetained\":"<<(n.graphRetained?"true":"false")<<",\"graphRetirement\":{\"created\":"<<(n.graphRetirement.created?"true":"false")
    <<",\"closing\":"<<(n.graphRetirement.closing?"true":"false")<<",\"retired\":"<<(n.graphRetirement.retired?"true":"false")<<",\"failed\":"<<(n.graphRetirement.failed?"true":"false")
    <<",\"generation\":"<<n.graphRetirement.generation<<",\"ownerId\":"<<n.graphRetirement.ownerId
    <<",\"shutdownReturned\":"<<(n.graphRetirement.shutdownReturned?"true":"false")<<",\"managerRemoved\":"<<(n.graphRetirement.managerRemoved?"true":"false")
    <<",\"nodes\":"<<n.graphRetirement.nodes<<",\"baseReturns\":"<<n.graphRetirement.baseReturns<<",\"boxes\":"<<n.graphRetirement.boxes
    <<",\"boxReturns\":"<<n.graphRetirement.boxReturns<<",\"allocatorReturns\":"<<n.graphRetirement.allocatorReturns<<",\"reason\":\""<<n.graphRetirement.reason<<"\"}"
    <<",\"volume\":{\"active\":"<<(n.volumeActive?"true":"false")<<",\"box\":"<<n.volumeBox<<",\"busted\":"<<(n.busted?"true":"false")
    <<",\"hunted\":"<<(n.hunted?"true":"false")<<",\"seenHiding\":"<<(n.seenHiding?"true":"false")
    <<",\"motionTracker\":"<<(n.motionTracker?"true":"false")<<",\"exposures\":"<<n.exposures
    <<",\"ticks\":"<<n.volumeTicks<<",\"linksAllowed\":"<<n.linksAllowed<<",\"linksDenied\":"<<n.linksDenied<<",\"outputs\":"<<n.outputs
     <<",\"search\":{\"offers\":"<<n.searchOffers<<",\"allowed\":"<<n.searchAllowed<<",\"suspended\":"<<n.searchSuspended
     <<",\"internal\":"<<n.searchInternal<<",\"started\":"<<n.searchStarted<<",\"finished\":"<<n.searchFinished<<",\"cancelled\":"<<n.searchCancelled<<",\"flare\":"<<n.searchFlare<<",\"nodes\":"<<n.searchNodes<<",\"nodesSuspended\":"<<n.searchNodesSuspended
     <<",\"nodesAllowed\":"<<n.searchNodesAllowed<<",\"stateOr\":"<<n.searchStateOr
     <<",\"tasks\":"<<n.searchTasks<<",\"taskMoves\":"<<n.searchTaskMoves<<",\"taskUnplaced\":"<<n.searchTaskUnplaced
     <<",\"taskDistance\":"<<n.searchTaskDistance<<",\"hidingJobs\":"<<n.searchHidingJobs
     <<",\"progression\":{\"valid\":"<<(n.progressionValid?"true":"false")<<",\"learned\":"<<(n.lockerSearchLearned?"true":"false")
     <<",\"flags\":"<<n.progressionFlags<<",\"hidingSearches\":"<<n.progressionSearches<<",\"mode\":"<<n.progressionMode<<",\"debugIncrements\":"<<n.progressionLearned<<"}"
     <<",\"lastAgeMs\":"<<(n.lastSearchMs?GetTickCount()-n.lastSearchMs:0u)<<"}"
    <<",\"grants\":"<<n.grants<<",\"captureRefused\":"<<n.captureRefused<<",\"lastBoundKind\":"<<int32_t(n.lastBoundKind)<<",\"boxes\":{";
    {auto box=[&](const char* name,const PlayerHidingKillNativeSnapshot::BoxSeen* b,bool first){o<<(first?"":",")<<"\""<<name<<"\":[";
        for(unsigned i=0;i<2;++i){o<<(i?",":"");if(!b[i].valid){o<<"null";continue;}o<<"{\"id\":"<<b[i].id<<",\"m\":[";
            for(unsigned k=0;k<12;++k)o<<(k?",":"")<<b[i].matrix[k];o<<"],\"entry\":[";
            for(unsigned k=0;k<12;++k){o<<(k?",":"")<<"\""<<std::hex<<b[i].entry[k]<<std::dec<<"\"";}o<<"],\"shape\":[";
            for(unsigned k=0;k<48;++k){o<<(k?",":"")<<"\""<<std::hex<<b[i].shape[k]<<std::dec<<"\"";}o<<"]}";}o<<"]";};
     box("private",n.boxPrivate,true);box("shared",n.boxShared,false);}
    o<<"}}"
    <<",\"timeline\":{";
    const char* names[]={"attacker","victim","death"};
    for(unsigned i=0;i<3;++i){const auto& t=n.timeline[i];
        o<<(i?",":"")<<"\""<<names[i]<<"\":{\"started\":"<<(t.started?"true":"false")<<",\"readyMs\":"<<t.readyMs<<",\"callbackMs\":"<<t.callbackMs
         <<",\"ageMs\":"<<t.ageMs<<",\"event\":"<<t.event<<",\"loadMs\":"<<t.loadMs<<",\"loadState\":"<<t.loadState<<",\"sharedState\":"<<t.sharedState<<"}";}
    o<<",\"victimMoveM\":"<<n.victimMoveM<<",\"loadTimeouts\":"<<n.loadTimeouts<<",\"survived\":"<<n.survived<<",\"survivedResets\":"<<n.survivedResets
     <<",\"replicaPumps\":"<<n.replicaPumps<<",\"replicaPump\":\""<<n.replicaPump<<"\"}"
    <<",\"pullout\":{\"grants\":"<<n.pullout.grants<<",\"begins\":"<<n.pullout.begins<<",\"refused\":"<<n.pullout.refused
     <<",\"started\":"<<n.pullout.started<<",\"completed\":"<<n.pullout.completed<<",\"disables\":"<<n.pullout.disables
     <<",\"resets\":"<<n.pullout.resets<<",\"attacker\":"<<n.pullout.attacker<<",\"hostSeen\":"<<n.pullout.hostSeen
     <<",\"reason\":\""<<n.pullout.reason<<"\"}"
    <<",\"copy\":{\"borrowedStarts\":"<<n.borrowedStarts<<",\"borrowedEnds\":"<<n.borrowedEnds<<",\"skipped\":"<<n.victimSkipped<<",\"attackerLetGo\":"<<n.attackerLetGo<<",\"why\":\""<<n.victimSkip
     <<"\",\"notShown\":"<<status.notShown<<"}"
    <<",\"state\":\""<<n.reason<<"\"}"<<SearchJson()<<"}";return o.str();}
const char* HidingKillChannelRecordStartAt(uint32_t start){if(status.prepared||replay.status.recording||replay.status.prepared||!Scope()||GetTickCount()-start>250)return "hiding_kill_record_busy_or_scope";
    if(!PlayerHidingKillNativeSourceBegin(CharacterSpawnGeneration()))return "hiding_kill_source_unavailable";ResetStorage();replay={};
    replay.generation=CharacterSpawnGeneration();replay.status.sourceStartMs=start;self=ReplayHost;peer=ReplaySelf;offline=true;
    envelope.load={ReplayHost,1,2,1};envelope.source={1,replay.generation};envelope.target={2,replay.generation};
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);const auto name="hiding-kill-recording-"+std::to_string(start)+".bin";replay.path=dir+"\\"+name;
    replay.file.open(replay.path,std::ios::binary|std::ios::trunc);uint8_t h[32]{};kw::Put(h,RecordMagic,4);h[4]=1;kw::Put(h+8,GetCurrentProcessId(),4);kw::Put(h+12,replay.generation,4);kw::Put(h+16,start,4);
    replay.file.write(reinterpret_cast<char*>(h),32);std::ofstream index(dir+"\\hiding-kill-recording.path");index<<name;
    if(!replay.file||!index){replay.file.close();PlayerHidingKillNativeSourceEnd();return "hiding_kill_record_open_failed";}
    replay.status.recording=true;replay.status.reason="recording";return "recording";}
const char* HidingKillChannelRecordStop(){if(replay.status.recording){PlayerHidingKillNativeSourceEnd();HidingKillChannelCollectSource();
    if(!HidingKillChannelSourceRetired()){replay.status.failed=true;replay.status.reason="hiding_kill_record_ends_inside_action";}
    replay.status.durationMs=GetTickCount()-replay.status.sourceStartMs;replay.file.flush();if(!replay.file||replay.status.durationMs>Limit){replay.status.failed=true;replay.status.reason="hiding_kill_record_flush_or_duration_failed";}
    if(!replay.status.failed){uint8_t tail[12];kw::Put(tail,Seal,4);kw::Put(tail+4,replay.status.durationMs,4);kw::Put(tail+8,replay.count,4);replay.file.seekp(20);replay.file.write(reinterpret_cast<char*>(tail),12);replay.file.flush();if(!replay.file){replay.status.failed=true;replay.status.reason="hiding_kill_record_seal_failed";}}
    replay.file.close();replay.status.recording=false;ResetStorage();}return replay.status.failed?replay.status.reason:"recorded";}
bool HidingKillChannelRecordingSource(uint32_t& start){start=0;if(replay.status.recording||replay.status.prepared||!Scope()||!LoadRecord())return false;start=replay.status.sourceStartMs;return true;}
const char* HidingKillChannelReplayPrepare(){if(status.prepared||replay.status.recording||replay.status.prepared||!Scope())return "hiding_kill_replay_busy_or_scope";
    const auto p=PlayerChannelAdmissionRead();const auto player=PlayerChannelReplayRead();const auto alien=AlienLifecycleNativeRead();
    if(!player.baselineReady||!p.bound||p.failed||p.peer!=ReplayHost||!HidingChannelReplayRead().baselineReady||!AlienChannelReplayRead().lifecycleReady)return "hiding_kill_dependencies_pending";
    replay={};if(!LoadRecord())return "hiding_kill_record_invalid";
    if(!PlayerHidingKillNativePrepare(ReplayHost,ReplaySelf,alien.epoch,ReplayHost,p.peerEpoch,p.generation))return "hiding_kill_native_prepare_refused";
    self=ReplaySelf;peer=ReplayHost;offline=true;envelope.load={ReplayHost,p.peerEpoch,p.localEpoch,1};envelope.source={p.peerEpoch,p.peerGeneration};envelope.target={p.localEpoch,p.generation};
    status.prepared=status.ready=true;status.reason="native_hiding_kill_replay_ready";replay.generation=p.generation;replay.status.prepared=true;replay.status.reason="prepared";return "prepared";}
const char* HidingKillChannelReplayRunAt(uint32_t start){if(!replay.status.prepared||replay.status.failed||GetTickCount()-start>250)return "hiding_kill_replay_not_ready";
    replay.status.startedMs=start;replay.status.replaying=true;replay.status.reason="replaying";return "replaying";}
void HidingKillChannelReplayStop(){replay.status.replaying=replay.status.prepared=false;PlayerHidingKillNativeClear();ResetStorage();}
void HidingKillChannelLocalTick(){if(replay.status.recording){if(!Current()||GetTickCount()-replay.status.sourceStartMs>Limit){Fail("hiding_kill_record_lifetime_changed");HidingKillChannelRecordStop();return;}HidingKillChannelCollectSource();return;}
    if(!replay.status.prepared)return;
    if(NativePlayerHealthTerminalDrainActive())HidingKillChannelDrainTerminal();
    if(!Current()){Fail("hiding_kill_replay_identity_changed");return;}Apply();if(status.failed||!replay.status.replaying)return;
    const auto now=GetTickCount(),elapsed=now-replay.status.startedMs;
    while(replay.cursor<replay.rows.size()&&replay.rows[replay.cursor].at<=elapsed){auto p=replay.rows[replay.cursor++].packet;p.load=envelope.load;p.source=envelope.source;p.target=envelope.target;
        p.event.sourceMs=replay.status.startedMs+(p.event.sourceMs-replay.status.sourceStartMs);p.event.hiding.sourceMs=replay.status.startedMs+(p.event.hiding.sourceMs-replay.status.sourceStartMs);
        p.age=uint16_t((std::min<uint32_t>)(now-p.event.sourceMs,65535u));uint8_t bytes[kw::MaxBytes];const auto n=kw::Encode(p,bytes,sizeof(bytes));if(!n){Fail("hiding_kill_replay_encode_failed");return;}
        HidingKillChannelReceive(peer,bytes,n);if(status.failed)return;}
    Apply();if(replay.cursor==replay.rows.size()&&incoming.empty()&&elapsed>=replay.status.durationMs){const auto n=PlayerHidingKillNativeRead();if(n.active){Fail("hiding_kill_replay_ends_inside_action");return;}
        if(n.pending||n.retiring)return;
        replay.status.finished=true;replay.status.replaying=false;replay.status.reason="native_hiding_kill_replay_complete";}}
HidingKillReplaySnapshot HidingKillChannelReplayRead(){return replay.status;}
}
