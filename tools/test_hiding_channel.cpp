// Hiding (locker) channel baseline handshake under admission skew and stalls.
// One process is one endpoint (the channel keeps file-static state); the peer
// is played by hand-encoded packets. Native hiding is a double: these tests
// prove admission, ordering and re-capture, never native application.
#include <windows.h>
#include <algorithm>
DWORD TestHidingTick();
#define GetTickCount TestHidingTick
#include "../src/net/hiding_channel.cpp"
#undef GetTickCount
#include "world_channel_test_stubs.h"
#include "../src/game/level_registry.h"
#include <cstdio>
#include <cstring>
#include <vector>
namespace {
namespace hw=aimp::hiding_wire;
aimp::PlayerHidingNativeSnapshot native;
struct Source {bool enabled=false;uint32_t revision=0,begins=0,ends=0;std::vector<aimp::PlayerHidingState> journal;aimp::PlayerHidingState current;} source;
bool receiverStalled=false; // PlayerChannelAdmitScriptedState refuses (player admission not current)
// The native phase after SourceBegin publishes the current Outside state.
void Publish(){assert(source.enabled&&!source.revision);aimp::PlayerHidingState s;s.revision=++source.revision;
    s.sourceMs=world_channel_fixture::now;s.phase=aimp::PlayerHidingPhase::Outside;source.current=s;source.journal.push_back(s);}
void Begin(uint32_t now){world_channel_fixture::endpoint=1;world_channel_fixture::now=now;aimp::HidingChannelReset();
    native={};native.installed=true;source={};receiverStalled=false;world_channel_fixture::packets.clear();aimp::SteamTransport::Get().Init();}
const uint64_t peerId=2;
bool Prepare(){return aimp::HidingChannelPrepare(1,&peerId,1);}
void Tick(){aimp::HidingChannelTick(1,&peerId,1,false);}
void Advance(uint32_t ms,uint32_t step=50){for(uint32_t t=0;t<ms;t+=step){world_channel_fixture::now+=step;Tick();}}
hw::Packet Decoded(unsigned i){hw::Packet p;const auto& b=world_channel_fixture::packets.at(i);assert(hw::Decode(b.data(),unsigned(b.size()),p));return p;}
unsigned Count(hw::Kind kind){unsigned n=0;for(unsigned i=0;i<world_channel_fixture::packets.size();++i)if(Decoded(i).kind==kind)++n;return n;}
hw::Packet Last(hw::Kind kind){for(unsigned i=unsigned(world_channel_fixture::packets.size());i--;)if(Decoded(i).kind==kind)return Decoded(i);assert(false);return {};}
// Peer -> us (source=peer epoch). The fixture's endpoint 1 is the host:
// local {101,31}, peer 2 with {202,41}, load {1,11,22,3}.
hw::Packet FromPeer(hw::Kind kind,uint32_t sourceMs=0,uint16_t age=0){hw::Packet p;p.kind=kind;p.load={1,11,22,3};p.source={202,41};p.target={101,31};
    if(kind!=hw::Kind::Hello){p.state.revision=1;p.state.sourceMs=sourceMs;p.state.phase=aimp::PlayerHidingPhase::Outside;p.age=age;}return p;}
bool Deliver(hw::Packet p,hw::Kind kind){p.kind=kind;uint8_t b[hw::MaxBytes];const auto n=hw::Encode(p,b,sizeof(b));assert(n);return aimp::HidingChannelReceive(peerId,b,n);}
bool Deliver(const hw::Packet& p){return Deliver(p,p.kind);}
}
DWORD TestHidingTick(){return world_channel_fixture::now;}
namespace aimp {
void LogWrite(const char*,const char*,...){}
std::string ModuleDir(){return "";}
CheckpointSnapshot CheckpointRead(){return {};}
namespace level_scope {bool MatchesInstalled(const std::string&){return false;}}
bool NativePlayerHealthTerminalDrainActive(){return false;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return {};}
PlayerHidingKillNativeSnapshot PlayerHidingKillNativeRead(){return {};}
uint32_t startFrom=0;bool HidingKillChannelStartWaits(uint32_t revision){return startFrom&&revision>startFrom;}   // the revision a waiting start names
PlayerChannelReplayStatus PlayerChannelReplayRead(){return {};}
bool PlayerChannelAdmitScriptedState(uint64_t peer,uint64_t epoch,uint32_t sourceMs,uint16_t age,uint32_t now,uint32_t* admitted,bool,uint32_t windowMs){
    if(!windowMs)windowMs=PlayerChannelInteractionWindowMs();
    const auto p=world_channel_fixture::Player();const auto elapsed=(std::max)(uint32_t(age),now-sourceMs);if(admitted)*admitted=elapsed;
    return !receiverStalled&&peer==p.peer&&epoch==p.peerEpoch&&elapsed<=windowMs;
}
bool retireReady=true;unsigned restarts=0;
PlayerHidingNativeSnapshot PlayerHidingNativeRead(){return native;}
std::string PlayerHidingPlace(const PlayerHidingState&,bool){return "place";}
bool PlayerHidingNativeArm(uint64_t peer,uint64_t epoch,uint32_t generation){assert(peer==2&&epoch==202&&generation==31);native.armed=true;native.peer=peer;native.epoch=epoch;native.generation=generation;return true;}
bool PlayerHidingNativeSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const PlayerHidingState& s,uint32_t){
    if(peer!=native.peer||epoch!=native.epoch||generation!=native.generation||s.revision!=native.received+1||native.pending)return false;
    native.received=s.revision;native.pending=true;return true;}
uint32_t heartbeats=0,heartbeatWindow=0;
bool PlayerHidingNativeHeartbeat(uint64_t,uint64_t,uint32_t,uint32_t,uint32_t,uint32_t windowMs){++heartbeats;heartbeatWindow=windowMs;return true;}
void PlayerHidingNativeClear(){native.armed=native.pending=false;}
bool PlayerHidingNativeRetireReady(){return retireReady;}
void PlayerHidingNativeRestart(){++restarts;native.armed=native.pending=false;native.received=native.applied=0;}
bool PlayerHidingNativeRestartReady(){return true;}
void PlayerHidingNativeSetRecoverable(bool){}
bool PlayerHidingNativeSourceBegin(uint32_t generation){assert(generation==31);if(source.enabled)return true;
    source.enabled=true;source.revision=0;source.journal.clear();source.current={};++source.begins;return true;}
void PlayerHidingNativeSourceEnd(){if(source.enabled)++source.ends;source.enabled=false;}
bool PlayerHidingNativeSourceRestore(){return false;}
unsigned PlayerHidingNativeDrain(PlayerHidingState* out,unsigned capacity,bool& overflow){overflow=false;unsigned n=0;
    while(n<capacity&&!source.journal.empty()){out[n++]=source.journal.front();source.journal.erase(source.journal.begin());}return n;}
bool PlayerHidingNativeSourceCurrent(PlayerHidingState& out,uint32_t* observed){out=source.current;if(observed)*observed=world_channel_fixture::now;
    return source.enabled&&source.current.revision;}
bool PlayerHidingNativeSourceFinish(PlayerHidingState*,unsigned,unsigned& count,PlayerHidingState& current){count=0;current={};return false;}
}
int main(){using namespace aimp;using namespace world_channel_fixture;
    // 1. Skew: we prepare 8 s before the peer. Only Hellos go out meanwhile;
    // the baseline is captured once the peer's Hello arrives, so it is fresh.
    for(const uint32_t start:{1000u,0xfffff000u}){ // timer wrap included
        Begin(start);assert(!Prepare()&&HidingChannelRead().prepared&&packets.size()==1&&Decoded(0).kind==hw::Kind::Hello);
        assert(!std::strcmp(HidingChannelRead().reason,"awaiting_peer_hiding_hello"));
        Advance(8000);assert(!source.begins&&!Count(hw::Kind::State)&&Count(hw::Kind::Hello)>=30&&Count(hw::Kind::Hello)<=34);
        const auto hellos=Count(hw::Kind::Hello);now+=10;Tick();assert(Count(hw::Kind::Hello)==hellos); // rate: one per 250 ms
        assert(Deliver(FromPeer(hw::Kind::Hello)));Tick();assert(source.begins==1&&!Count(hw::Kind::State));
        Publish();Tick();const auto ours=Last(hw::Kind::State);assert(ours.state.revision==1&&ours.age==0&&ours.state.sourceMs==now);
        // The late peer's own fresh baseline is admitted and applied.
        assert(Deliver(FromPeer(hw::Kind::State,now-40,40)));Tick();assert(native.received==1&&native.pending);
        native.pending=false;native.applied=1;Tick();assert(Count(hw::Kind::Applied)==1&&!HidingChannelRead().ready);
        Deliver(ours,hw::Kind::Applied);Tick();
        assert(HidingChannelRead().ready&&!std::strcmp(HidingChannelRead().reason,"native_hiding_baseline_ready")&&!HidingChannelRead().failed);
        const auto done=Count(hw::Kind::Hello);Advance(2000);assert(Count(hw::Kind::Hello)==done); // Hellos end once ready
        assert(HidingChannelPrepare(1,&peerId,1));
    }
    // 2. The peer prepared first: its fresh baseline may arrive before any of
    // its Hellos sent after our Prepare; an admitted state is the Hello.
    Begin(5000);Prepare();assert(Deliver(FromPeer(hw::Kind::State,now,0)));Tick();assert(source.begins==1&&native.received==1);
    // 3. Our stall aged the peer's baseline past the window: it is refused
    // (never admitted), and the peer's fresh re-capture is admitted without
    // any equivocation; a different revision 1 after that is equivocation.
    Begin(9000);Prepare();Deliver(FromPeer(hw::Kind::Hello));
    const auto stale=FromPeer(hw::Kind::State,now-3500,10);assert(Deliver(stale));
    assert(!native.received&&HidingChannelRead().refused==1&&Count(hw::Kind::Refused)==1);
    {const auto r=Last(hw::Kind::Refused);assert(hw::Same(r,stale)&&r.source==stale.source&&r.target==stale.target);}
    receiverStalled=true;assert(Deliver(FromPeer(hw::Kind::State,now,0)));assert(HidingChannelRead().refused==2&&!native.received);
    receiverStalled=false;now+=300;const auto fresh=FromPeer(hw::Kind::State,now-20,20);assert(Deliver(fresh));
    Tick();assert(native.received==1&&!HidingChannelRead().failed);
    auto other=fresh;other.state.sourceMs+=5;Deliver(other);
    assert(HidingChannelRead().failed&&!std::strcmp(HidingChannelRead().reason,"hiding_source_equivocation"));
    // A refusal only ever concerns a baseline; later ordered states keep
    // their semantics (rejected, nothing re-captured, no Refused sent).
    Begin(12000);Prepare();Deliver(FromPeer(hw::Kind::Hello));auto second=FromPeer(hw::Kind::State,now,0);second.state.revision=2;
    Deliver(second);assert(!Count(hw::Kind::Refused)&&!native.received);
    // 4. The peer refused our baseline (its stall): exactly that offer is
    // re-captured fresh, at most once per HelloMs; an older refusal is ignored.
    Begin(20000);Prepare();Deliver(FromPeer(hw::Kind::Hello));Tick();Publish();Tick();
    const auto first=Last(hw::Kind::State);assert(source.begins==1);
    Deliver(first,hw::Kind::Refused);assert(HidingChannelRead().refusedByPeer==1);
    now+=100;Tick();assert(source.begins==1); // rate limited
    now+=150;Tick();assert(source.begins==2&&source.ends==1&&HidingChannelRead().reoffered==1);
    Publish();now+=10;Tick();const auto again=Last(hw::Kind::State);
    assert(again.state.revision==1&&again.state.sourceMs==now-10&&again.age==10&&!hw::Same(again,first));
    Deliver(first,hw::Kind::Refused);now+=1000;Tick();assert(source.begins==2&&HidingChannelRead().reoffered==1); // stale refusal
    Deliver(first,hw::Kind::Applied);Tick();assert(!HidingChannelRead().failed); // an Applied for the replaced offer proves nothing
    Deliver(again,hw::Kind::Applied);Deliver(FromPeer(hw::Kind::State,now,0));Tick();native.pending=false;native.applied=1;Tick();
    assert(HidingChannelRead().ready);
    Deliver(again,hw::Kind::Refused);now+=1000;Tick();assert(source.begins==2&&HidingChannelRead().ready); // acknowledged: never re-offered
    // 5. Our own stall between capture and send: re-capture, not a fatal expiry.
    Begin(30000);Prepare();Deliver(FromPeer(hw::Kind::Hello));Tick();Publish();
    now+=session_timeouts::kOrderedEventMaxAgeMs+500;Tick();
    assert(!HidingChannelRead().failed&&!Count(hw::Kind::State));
    Tick();assert(source.begins==2);Publish();now+=5;Tick();
    assert(Count(hw::Kind::State)==1&&Last(hw::Kind::State).age==5&&!HidingChannelRead().failed);
    // 6. Identity: a Hello for other epochs or before Prepare starts nothing.
    Begin(40000);assert(Deliver(FromPeer(hw::Kind::Hello))&&HidingChannelRead().early==1);Prepare();Tick();assert(!source.begins);
    auto foreign=FromPeer(hw::Kind::Hello);foreign.target.session=999;Deliver(foreign);Tick();assert(!source.begins);
    foreign=FromPeer(hw::Kind::Hello);++foreign.load.sequence;Deliver(foreign);Tick();assert(!source.begins);
    Deliver(FromPeer(hw::Kind::Hello));Tick();assert(source.begins==1);
    // 7. Twin fault hiding_baseline_refusals=1: a fresh first baseline is refused
    // exactly like a stale one, once; the re-capture that follows is admitted.
    admission_skew::CurrentFaults()={true,1,0};
    Begin(50000);Prepare();Deliver(FromPeer(hw::Kind::Hello));assert(Deliver(FromPeer(hw::Kind::State,now,0)));
    assert(!native.received&&HidingChannelRead().refused==1&&Count(hw::Kind::Refused)==1);
    now+=300;assert(Deliver(FromPeer(hw::Kind::State,now,0)));Tick();assert(native.received==1&&!HidingChannelRead().failed);
    assert(admission_skew::CurrentFaults().baselineRefused==1);admission_skew::CurrentFaults()={};
    // 8. A heartbeat is a once-per-frame sample: admitted within the peer's
    // movement lease (500 ms for a 5 fps peer, net/frame_window.h), and the
    // native recheck gets that same window; older is still refused.
    Begin(60000);Prepare();Deliver(FromPeer(hw::Kind::Hello));Tick();
    const auto baseline=FromPeer(hw::Kind::State,now,0);assert(Deliver(baseline));Tick();assert(native.received==1);
    interactionWindow=500;heartbeats=0;const auto rejected=HidingChannelRead().rejected;
    auto beat=baseline;beat.observedMs=now;beat.age=10;now+=400;assert(Deliver(beat,hw::Kind::Heartbeat));
    assert(heartbeats==1&&heartbeatWindow==500&&HidingChannelRead().rejected==rejected);
    beat.observedMs=now;beat.age=501;assert(Deliver(beat,hw::Kind::Heartbeat));
    assert(heartbeats==1&&HidingChannelRead().rejected==rejected+1);
    interactionWindow=250;beat.observedMs=now;beat.age=251;assert(Deliver(beat,hw::Kind::Heartbeat));
    assert(heartbeats==1&&HidingChannelRead().rejected==rejected+2); // 250 ms at 20+ fps
    // 9. In play: a state that comes late is taken, not refused for good; our own late one is sent late.
    const auto open=[&](uint32_t at){Begin(at);Prepare();Deliver(FromPeer(hw::Kind::Hello));Tick();Publish();Tick();Deliver(Last(hw::Kind::State),hw::Kind::Applied);
        Deliver(FromPeer(hw::Kind::State,now,0));Tick();native.pending=false;native.applied=1;Tick();assert(HidingChannelRead().ready&&HidingChannelGameplayOpen());};
    open(70000);now+=4000;auto late=FromPeer(hw::Kind::State,now-4000,4000);late.state.revision=2;assert(Deliver(late));Tick();
    assert(native.received==2&&HidingChannelRead().late==1&&!HidingChannelRead().failed);
    {PlayerHidingState next=source.current;next.revision=++source.revision;next.sourceMs=now;source.current=next;source.journal.push_back(next);}now+=4000;packets.clear();Tick();assert(Count(hw::Kind::State)==1&&Last(hw::Kind::State).state.revision==2&&Last(hw::Kind::State).age>=4000&&!HidingChannelRead().failed);
    // 10. A failure in play tells the peer nothing here (feature_recovery.h does); a restart goes through Hello and baseline again
    // although the native half still keeps its graph (RetireReady false, RestartReady true).
    open(90000);packets.clear();auto twice=FromPeer(hw::Kind::State,now-1,1);twice.state.sourceMs+=5;Deliver(twice);
    assert(HidingChannelRead().failed&&!Count(hw::Kind::Abort));
    retireReady=false;HidingChannelRestart();assert(restarts==1&&!HidingChannelRead().failed&&!HidingChannelRead().ready);
    packets.clear();Prepare();Deliver(FromPeer(hw::Kind::Hello));Tick();Publish();Tick();Deliver(Last(hw::Kind::State),hw::Kind::Applied);
    Deliver(FromPeer(hw::Kind::State,now,0));Tick();native.pending=false;native.applied=1;Tick();assert(HidingChannelRead().ready&&HidingChannelGameplayOpen());
    HidingChannelReset();packets.clear();Prepare();Tick();assert(!Count(hw::Kind::Hello));retireReady=true;   // after a real reset only a retired native half will do
    // 11. A place of more than 8 ids (TECH_RND) goes out as it is. One of more than the packet takes, which no level has, is told as "hidden,
    // here" from the enter to the way out. Either way the next state goes out, and hiding goes on.
    const auto* rnd=level_registry::FindByLevel("TECH_RND");assert(rnd&&active_level::Activate(*rnd));
    entity_path::Path deep;for(const auto& p:player_hiding_catalog::Paths())if(p.count>deep.count)deep=p;assert(deep.count==11);
    auto tooDeep=deep;while(tooDeep.count<=hw::MaxPath)tooDeep.ids[tooDeep.count++]=7;
    for(const bool takes:{true,false}){
        open(takes?100000u:110000u);packets.clear();
        for(const auto phase:{PlayerHidingPhase::Enter,PlayerHidingPhase::Idle,PlayerHidingPhase::Exit,PlayerHidingPhase::Outside}){
            PlayerHidingState next;next.revision=++source.revision;now+=20;next.sourceMs=now;next.phase=phase;
            if(phase!=PlayerHidingPhase::Outside){next.path=takes?deep:tooDeep;next.matrix[0]=next.matrix[5]=next.matrix[10]=1;next.invisible=true;next.alienVariant=2;next.seen=true;}
            source.current=next;source.journal.push_back(next);Tick();const auto sent=Last(hw::Kind::State);
            assert(sent.state.revision==next.revision&&sent.state.phase==phase&&sent.state.invisible==next.invisible);
            if(phase!=PlayerHidingPhase::Outside){
                assert(player_hiding_catalog::Same(sent.state.path,takes?deep:player_hiding_catalog::Unlisted()));
                assert(takes||(sent.state.path.count<=hw::OldMaxPath&&!sent.state.alienVariant&&!sent.state.seen));}
            now+=100;Tick();const auto beat=Last(hw::Kind::Heartbeat);assert(hw::Same(beat,sent));          // the same words in between
            Deliver(sent,hw::Kind::Applied);Tick();assert(!HidingChannelRead().failed);}
        assert(Count(hw::Kind::State)==4);}
    // One that cannot be written at all starts hiding again at once, instead of holding up everything behind it for a minute.
    open(120000);{PlayerHidingState bad;bad.revision=++source.revision;bad.sourceMs=now;bad.phase=PlayerHidingPhase::Enter;bad.path=deep;   // no axes
        source.current=bad;source.journal.push_back(bad);Tick();assert(HidingChannelRead().failed&&!std::strcmp(HidingChannelRead().reason,"hiding_state_unwritable"));}
    // 12. Every state after the one that a waiting start names waits for it, from inside and "he is out"; the named one itself does not.
    open(130000);startFrom=2;auto inside=FromPeer(hw::Kind::State,now,0);inside.state.revision=2;inside.state.phase=PlayerHidingPhase::Enter;inside.state.path=deep;
    inside.state.matrix[0]=inside.state.matrix[5]=inside.state.matrix[10]=1;inside.state.invisible=true;assert(Deliver(inside));Tick();assert(native.received==2);
    native.pending=false;native.applied=2;Tick();auto later=inside;later.state.revision=3;later.state.phase=PlayerHidingPhase::Idle;later.state.sourceMs=now;assert(Deliver(later));
    auto out=FromPeer(hw::Kind::State,now,0);out.state.revision=4;assert(Deliver(out));Advance(300);
    assert(native.received==2&&!native.pending&&!HidingChannelRead().failed);
    startFrom=0;Tick();assert(native.received==3&&native.pending);native.pending=false;native.applied=3;Tick();Tick();assert(native.received==4&&!HidingChannelRead().failed);
    std::puts("hiding channel: Hello-gated fresh baseline under 8 s skew, refused stale baseline re-captured, own-stall re-capture, twin refusal fault, equivocation and epoch identity PASS");
}
