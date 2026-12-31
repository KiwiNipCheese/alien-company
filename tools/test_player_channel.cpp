#include <windows.h>
DWORD PlayerTestTick();
#define GetTickCount PlayerTestTick
#include "../src/net/player_channel.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <vector>
#include <crtdbg.h>
#include "game/full_player_equipment.h"
namespace aimp {
void FullPlayerEquipmentNewerQueued(bool){}
}
namespace {
struct Wire{uint64_t from,to;std::vector<uint8_t> bytes;};
std::vector<Wire> packets;uint32_t testNow=100,testGeneration=3;uint64_t selfId=1;
unsigned begins=0,applies=0,clears=0;aimp::FullPlayerRemoteSnapshot native;
aimp::FullPlayerEquipmentSnapshot equipmentNative;aimp::NativePlayerHealthSnapshot healthNative[2];
unsigned transitionReceipts=0,healthReceipts=0;bool captureTransitions=false;
uint32_t lastNativeInputClock=0,lastNativeInputSequence=0;
uint32_t capturedStateAge=0,capturedTransitionRevision=0;
std::vector<aimp::FullPlayerInputTransition> capturedTransitions;
bool healthCaptureAvailable=false;uint32_t capturedHealth[2]{1000,1000};
aimp::NativePlayerHealthSeedSnapshot seedNative;unsigned seedRequests=0;
// The host copy's actor phase running the queued seed (native_health_sync.cpp SeedPhase).
void SeedPhaseDouble(){if(!seedNative.queued)return;seedNative.queued=false;seedNative.applied=true;
    capturedHealth[1]=seedNative.after=seedNative.desired;seedNative.state="seeded_native_commit";}
bool hooksInstalled=false,gameplayInputEnabled=true;
bool scriptedLeaseCurrent=true;
bool terminalNativeLease=false;
bool perceptionAllowed=false;
aimp::AlienPerceptionSnapshot perceptionNative;
aimp::FullPlayerNativeContext nativeContext;bool nativeContextAvailable=false;
aimp::FullPlayerDeathSeal lastDeathSeal;unsigned deathSeals=0;bool deathSealAccepted=true;
aimp::FullPlayerHealSnapshot medicalNative;aimp::FullPlayerHealEvent medicalSource;
aimp::FullPlayerEquipmentState medicalBefore;bool medicalSourcePending=false,medicalAuthority=false;unsigned medicalSubmits=0;
struct Endpoint{aimp::Storage channel;uint64_t id;uint32_t generation;aimp::FullPlayerRemoteSnapshot native;aimp::FullPlayerEquipmentSnapshot equipment;};
void Use(const Endpoint& e){aimp::playerStorage=e.channel;selfId=e.id;testGeneration=e.generation;native=e.native;equipmentNative=e.equipment;aimp::SteamTransport::Get().Init();}
void Save(Endpoint& e){e.channel=aimp::playerStorage;e.native=native;e.equipment=equipmentNative;}
void Tick(Endpoint& e,bool ready=true){Use(e);uint64_t peer=e.id==1?2:1;aimp::PlayerChannelTick(&peer,1,ready);Save(e);}
Wire Take(uint64_t to,aimp::player_wire::Kind kind){for(auto it=packets.begin();it!=packets.end();++it)if(it->to==to&&it->bytes[5]==uint8_t(kind)){auto p=*it;packets.erase(it);return p;}assert(false);return {};}
bool HasPacket(aimp::player_wire::Kind kind){for(const auto& packet:packets)if(packet.bytes[5]==uint8_t(kind))return true;return false;}
void Deliver(Endpoint& e,const Wire& p){Use(e);assert(aimp::PlayerChannelReceive(p.from,p.bytes.data(),unsigned(p.bytes.size())));Save(e);}
}
DWORD PlayerTestTick(){return testNow;}
namespace aimp {
// This channel fixture doubles the perception boundary. Its actual native
// adapter is compiled and exercised separately by test_alien_perception.
void AlienPerceptionInstall(){}
bool AlienPerceptionBegin(uint64_t host,uint64_t self,const npc_position::Epoch& epoch,uint32_t generation){
    if(!perceptionAllowed)return false;perceptionNative={};perceptionNative.available=perceptionNative.active=true;
    perceptionNative.authority=host;perceptionNative.self=self;perceptionNative.epoch=epoch;perceptionNative.generation=generation;return true;
}
void AlienPerceptionReset(){perceptionNative.active=false;}
bool AlienPerceptionQuiescent(){return true;}
AlienPerceptionSnapshot AlienPerceptionRead(){return perceptionNative;}
std::string AlienPerceptionJson(){return "{}";}std::string CopyDriveJson(){return "{}";}
Config& Config::Get(){static Config config;return config;}
SteamTransport& SteamTransport::Get(){static SteamTransport t;return t;}
bool SteamTransport::Init(){m_selfId=selfId;return true;}
bool SteamTransport::Send(uint64_t to,const void* data,uint32_t size,P2PSend){auto p=static_cast<const uint8_t*>(data);packets.push_back({selfId,to,{p,p+size}});return true;}
void LogWrite(const char*,const char*,...){}
void FullPlayerRemoteScriptedForget(uint32_t){native.scriptedHeld=false;}
std::string ModuleDir(){return ".";}
bool level_scope::MatchesInstalled(const std::string&){return true;}
CheckpointSnapshot CheckpointRead(){CheckpointSnapshot s;s.valid=true;s.currentSlot=1;return s;}
uint32_t CharacterSpawnGeneration(){return testGeneration;}
CharacterSpawnSnapshot CharacterSpawnGetSnapshot(){return {};}
bool FullPlayerCopyInstall(){hooksInstalled=true;return true;}
FullPlayerAimSnapshot FullPlayerAimRead(){FullPlayerAimSnapshot s;s.installed=hooksInstalled;return s;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return native;}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){return {};}
FullPlayerDeathRetirementSnapshot FullPlayerDeathRetirementRead(){return {};}
bool FullPlayerDeathRetirementSeal(const FullPlayerNativeContext& owner,const FullPlayerDeathSeal& seal){
    assert(owner.body==nativeContext.body);++deathSeals;lastDeathSeal=seal;return deathSealAccepted;
}
FullPlayerEquipmentRetirementSnapshot FullPlayerEquipmentRetirementRead(){return {};}
FullPlayerEquipmentRetirementSnapshot FullPlayerHeldRetirementRead(){return {};}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=nativeContext;return nativeContextAvailable;}
bool PlayerHidingNativeCurrent(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision){
    return scriptedLeaseCurrent&&native.scriptedHeld&&native.peerId==peer&&native.epoch==epoch&&native.generation==generation&&native.scriptedHold==revision;
}
void FullPlayerRemoteSetGameplayReady(bool enabled){gameplayInputEnabled=enabled;}
void FullPlayerRemoteClear(){++clears;if(native.constructionAttempted)native.restartRequired=true;native.active=false;native.bound=false;
    std::strcpy(native.reason,"peer_retired_restart_required");}
bool FullPlayerRemoteNeutralizeTerminal(uint64_t peer,uint64_t epoch,uint32_t generation){return peer==native.peerId&&epoch==native.epoch&&generation==native.generation&&native.verified;}
bool FullPlayerRemoteBegin(uint64_t peer,uint64_t epoch,uint32_t gen){++begins;native.active=native.bound=native.baseline=native.constructionAttempted=true;native.peerId=peer;native.epoch=epoch;native.generation=gen;return true;}
uint32_t lastNativeInputLease=0;
bool FullPlayerRemoteReceive(uint64_t peer,uint64_t epoch,uint32_t gen,const FullPlayerRemoteState& state,uint32_t received,uint32_t leaseMs){
    assert(peer==native.peerId&&epoch==native.epoch&&gen==testGeneration&&state.rootValid);
    assert(leaseMs>=full_player_input::kMovementLeaseMs&&leaseMs<=frame_window::kLeaseMaxMs&&testNow-received<=leaseMs);++applies;
    lastNativeInputClock=state.input.capturedMs;lastNativeInputSequence=state.input.sequence;lastNativeInputLease=leaseMs;return true;
}
bool FullPlayerEquipmentCapture(FullPlayerEquipmentState& out,uint32_t now,uint32_t){out={};out.revision=1;out.capturedMs=now;return true;}
FullPlayerEquipmentSnapshot FullPlayerEquipmentRead(){return equipmentNative;}
bool FullPlayerEquipmentSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerEquipmentState& state,uint32_t admittedAgeMs){
    assert(admittedAgeMs<=session_timeouts::kOrderedEventMaxAgeMs);
    if(!native.baseline)return false;equipmentNative.peer=peer;equipmentNative.epoch=epoch;equipmentNative.generation=generation;
    equipmentNative.revision=state.revision;equipmentNative.pending=true;return true;
}
void FullPlayerEquipmentClear(){equipmentNative={};}
// game/rejoin_inventory.h: the host keeps the client's accepted equipment states (never the host's own).
uint64_t rejoinNotedPeer=0;uint32_t rejoinNotedRevision=0,rejoinNotes=0;
void FriendSavesNote(uint64_t,const FullPlayerEquipmentState&){}
void FriendSavesHealth(uint64_t,uint32_t,uint32_t){}
void RejoinInventoryNote(uint64_t peer,const FullPlayerEquipmentState& state){rejoinNotedPeer=peer;rejoinNotedRevision=state.revision;++rejoinNotes;}
unsigned medicalPassed=0;bool medicalRefuse=false;
void FullPlayerHealPassOver(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerHealEvent& e,bool,const char*){++medicalPassed;
    medicalNative.peer=peer;medicalNative.epoch=epoch;medicalNative.generation=generation;medicalNative.revision=medicalNative.appliedRevision=e.revision;medicalNative.pending=false;}
bool FullPlayerHealSourceBegin(uint32_t){return true;}
bool FullPlayerHealCaptureSource(FullPlayerHealEvent& out,FullPlayerEquipmentState* before){out={};if(!medicalSourcePending)return false;out=medicalSource;if(before)*before=medicalBefore;return true;}
bool FullPlayerHealSourceAck(uint32_t revision){if(!medicalSourcePending||medicalSource.revision!=revision)return false;medicalSourcePending=false;return true;}
bool FullPlayerHealSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerHealEvent& e,bool authority,uint32_t age){
    if(medicalRefuse)return false;
    assert(age<=session_timeouts::kOrderedEventMaxAgeMs);++medicalSubmits;medicalAuthority=authority;medicalNative.peer=peer;medicalNative.epoch=epoch;medicalNative.generation=generation;
    medicalNative.revision=e.revision;medicalNative.pending=true;return true;
}
FullPlayerHealSnapshot FullPlayerHealRead(){return medicalNative;}
void FullPlayerHealClear(){medicalNative={};medicalSourcePending=false;}
void FullPlayerCaptureTransitions(bool enable){captureTransitions=enable;}
unsigned FullPlayerDrainTransitions(FullPlayerInputTransition* out,unsigned capacity,bool& overflow){overflow=false;
    const auto count=(std::min)(unsigned(capturedTransitions.size()),capacity);
    std::copy_n(capturedTransitions.begin(),count,out);capturedTransitions.erase(capturedTransitions.begin(),capturedTransitions.begin()+count);return count;}
bool FullPlayerRemoteTransition(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerInputTransition& event,uint32_t received){
    assert(peer==native.peerId&&epoch==native.epoch&&generation==native.generation&&testNow-received<=session_timeouts::kOrderedEventMaxAgeMs);
    lastNativeInputClock=event.state.input.capturedMs;lastNativeInputSequence=event.state.input.sequence;
    ++transitionReceipts;native.transitionReceived=event.revision;++native.transitionQueued;return true;
}
bool FullPlayerRemoteRetireTransition(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision,bool releasedHold){
    if(peer!=native.peerId||epoch!=native.epoch||generation!=native.generation||
       (!native.pairedHeld&&!native.scriptedHeld&&!releasedHold)||revision!=native.transitionReceived+1)return false;
    native.transitionReceived=native.transitionRetired=revision;++native.transitionRetiredSamples;return true;
}
bool NativePlayerHealthCapture(bool remote,uint32_t& value,uint32_t& maximum){if(!healthCaptureAvailable)return false;value=capturedHealth[remote?1:0];maximum=1000;return true;}
bool NativePlayerHealthBeginTerminalDrain(uint64_t,uint64_t,uint32_t){return true;}
bool NativePlayerHealthTerminalDrainActive(){return terminalNativeLease;}
bool NativePlayerHealthSubmit(bool remote,uint64_t authority,uint64_t epoch,uint32_t generation,uint32_t revision,uint32_t health){
    ++healthReceipts;auto& value=healthNative[remote?1:0];value.remote=remote;value.authority=authority;value.epoch=epoch;
    value.generation=generation;value.revision=revision;value.current=health;value.maximum=1000;value.pending=true;return true;
}
NativePlayerHealthSnapshot NativePlayerHealthRead(bool remote){return healthNative[remote?1:0];}
void NativePlayerHealthClear(){healthNative[0]=healthNative[1]={};}
// Copy seed double: a request queues; SeedPhaseDouble() is the copy's actor phase.
const char* NativePlayerHealthSeedCopy(uint32_t health,uint32_t maximum){
    ++seedRequests;if(seedNative.queued)return "seed_already_queued";if(!health||health>maximum)return "seed_above_copy_maximum";
    seedNative={};seedNative.queued=true;seedNative.desired=health;seedNative.before=capturedHealth[1];return "queued";}
NativePlayerHealthSeedSnapshot NativePlayerHealthSeedRead(){return seedNative;}
void NativePlayerHealthSeedClear(){seedNative={};}
void FullPlayerSourceHiddenAdmission(bool){}
bool FullPlayerCaptureLocalState(FullPlayerRemoteState& out,uint32_t now,uint32_t maxAgeMs){if(!hooksInstalled||capturedStateAge>maxAgeMs)return false;out={};out.input.generation=testGeneration;out.input.sequence=now-capturedStateAge;out.input.capturedMs=now-capturedStateAge;out.transitionRevision=capturedTransitionRevision;out.input.enabled=1;out.input.aim.valid=1;out.input.aim.direction[2]=1;out.input.aim.distance=100;out.rootValid=true;out.root[0]=float(selfId);out.equipmentRevision=1;FullPlayerEquipmentCapture(out.equipment,now);return true;}
}
int main(){
    _set_error_mode(_OUT_TO_STDERR);_CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    using namespace aimp;using player_wire::Kind;
    Endpoint a{{},1,3},b{{},2,9};Tick(a,false);Tick(b,false);assert(packets.empty()&&!begins);
    Tick(a);Tick(b);Deliver(a,Take(1,Kind::Hello));Deliver(b,Take(2,Kind::Hello));
    auto ackA=Take(1,Kind::Ack),ackB=Take(2,Kind::Ack);auto bad=ackA;bad.from=99;Deliver(a,bad);assert(!a.channel.receiver.bound);
    Deliver(a,ackA);Deliver(b,ackB);assert(a.channel.receiver.bound&&b.channel.receiver.bound&&!begins);
    Tick(a);auto state=Take(2,Kind::Baseline);Deliver(b,state);assert(begins==1&&applies==1&&b.native.generation==9&&hooksInstalled);
    Deliver(b,state);assert(applies==1);bad=state;bad.from=99;Deliver(b,bad);assert(applies==1);
    for(unsigned n=4;n<state.bytes.size();++n){bad=state;bad.bytes.resize(n);Deliver(b,bad);}assert(applies==1);
    Tick(b);Deliver(a,Take(1,Kind::Applied));
    testNow+=50;Tick(a);Deliver(b,Take(2,Kind::State));assert(applies==2&&begins==1);
    // Each admitted sample publishes the peer's measured stream (host NPC states
    // and request answers share it) and carries its movement lease to the copy.
    assert(frame_window::Peer().frameMs.load()==50&&lastNativeInputLease==250);
    Tick(b,false);assert(!b.channel.ready&&!b.native.active&&b.native.restartRequired);Deliver(b,state);assert(applies==2);
    assert(frame_window::Peer().frameMs.load()==0); // cleared with the channel
    Tick(b);assert(!b.channel.ready); // Cannot silently reuse one-shot contexts.
    {   // The first greeting meets a peer whose ingress is not open yet and is lost: asked again after 100 ms until bound, then every second.
        packets.clear();Endpoint first{{},1,3},late{{},2,9};const auto hellos=[&]{unsigned n=0;for(const auto& p:packets){player_wire::Packet d;
            if(p.to==2&&player_wire::Decode(p.bytes.data(),unsigned(p.bytes.size()),d)&&d.kind==Kind::Hello)++n;}return n;};
        testNow=5000;Tick(first);assert(hellos()==1);packets.clear();
        testNow+=99;Tick(first);assert(!hellos());testNow+=1;Tick(first);assert(hellos()==1);
        Tick(late);Deliver(late,Take(2,Kind::Hello));Deliver(first,Take(1,Kind::Ack));assert(first.channel.receiver.bound);packets.clear();
        testNow+=999;Tick(first);assert(!hellos());testNow+=1;Tick(first);assert(hellos()==1);packets.clear();testNow=100;}
    b={};b.id=2;b.generation=9;packets.clear();testNow=100;begins=applies=0;
    a={};a.id=1;a.generation=3;Tick(a);Tick(b);Deliver(a,Take(1,Kind::Hello));Deliver(b,Take(2,Kind::Hello));Deliver(a,Take(1,Kind::Ack));Deliver(b,Take(2,Kind::Ack));Tick(a);Deliver(b,Take(2,Kind::Baseline));
    // Peer silence must outlast a 30 s stall of either instance (kPeerSilenceMs).
    testNow+=4999;Tick(b);assert(b.channel.ready);
    testNow+=30001;Tick(b);assert(b.channel.ready); // 35 s without authenticated traffic
    testNow+=session_timeouts::kPeerSilenceMs-35000+1;Tick(b);assert(!b.channel.ready&&b.native.restartRequired);
    // A 349Hz render loop must not turn bootstrap into a reliable input FIFO.
    // Exercise the production sender with native capture continuously changing.
    for(const bool even:{false,true})for(const bool acknowledged:{false,true})for(const int configured:{20,1000,1,0}){
        Config::Get().sendRateHz=configured;Config::Get().evenSendRate=even;
        Endpoint paced{{},1,3};packets.clear();testNow=1000;
        Tick(paced);paced.channel.receiver.remote={77,9};paced.channel.receiver.bound=true;
        paced.channel.baselineAcked=acknowledged;packets.clear();
        for(unsigned frame=0;frame<349;++frame){testNow=1000+(frame*1000)/349;Tick(paced);}
        std::vector<player_wire::Packet> snapshots;
        for(const auto& sent:packets)if(player_wire::CarriesState(player_wire::Kind(sent.bytes[5]))){
            player_wire::Packet sample;assert(player_wire::Decode(sent.bytes.data(),unsigned(sent.bytes.size()),sample));
            snapshots.push_back(sample);
            assert(sample.kind==(acknowledged?Kind::State:Kind::Baseline));
            assert(sample.input.sequence==sample.input.capturedMs&&sample.ageMs==0);
        }
        const unsigned hz=configured>0?unsigned((std::clamp)(configured,10,60)):20;
        const unsigned interval=(1000+hz-1)/hz;
        assert(!snapshots.empty()&&snapshots.size()<=hz);
        for(unsigned i=1;i<snapshots.size();++i){
            const unsigned gap=snapshots[i].input.capturedMs-snapshots[i-1].input.capturedMs;assert(even?gap>=interval/2:gap>=interval);
            for(unsigned j=0;j<i;++j)assert(snapshots[i].input.capturedMs-snapshots[j].input.capturedMs+interval/2>=(i-j)*interval);}
        // The same frames bring the rate that is asked for; planned from `now` some were lost.
        if(even)assert(snapshots.size()+1>=1000/interval);
        // A stall produces one current frame, never a burst of catch-up sends.
        packets.clear();testNow=5000;Tick(paced);
        unsigned catchup=0;for(const auto& sent:packets)catchup+=player_wire::CarriesState(player_wire::Kind(sent.bytes[5]));
        assert(catchup==1);
    }
    Config::Get().sendRateHz=20;
    // 8 fps (twin frame_cap=8, a slow PC): the newest capture is ~120 ms old by
    // Present. The old 100 ms State bound refused every one and the peer's copy
    // froze on its last baseline sample. It is now sent with its true age; a
    // capture older than one and a half measured frames (our own stall) is not.
    {
        auto& clock=frame_window::Local();clock.Record(20000);clock.Record(20125);clock.Record(20250);
        assert(frame_window::LocalFrameMs()==125);
        Endpoint slow{{},1,3};packets.clear();testNow=20250;
        Tick(slow);slow.channel.receiver.remote={77,9};slow.channel.receiver.bound=true;slow.channel.baselineAcked=true;packets.clear();
        capturedStateAge=120;testNow+=125;Tick(slow);
        unsigned states=0;
        for(const auto& w:packets)if(w.bytes[5]==uint8_t(Kind::State)){
            player_wire::Packet s;assert(player_wire::Decode(w.bytes.data(),unsigned(w.bytes.size()),s)&&s.ageMs==120);++states;}
        assert(states==1);
        capturedStateAge=frame_window::SourceAge(player_wire::kStateSendFloorMs,125)+1;testNow+=125;packets.clear();Tick(slow);
        for(const auto& w:packets)assert(w.bytes[5]!=uint8_t(Kind::State));
        capturedStateAge=0;clock.frames={};clock.last=0;clock.frameMs=0;packets.clear();
    }
    // Application acknowledgments must follow native readback/consumption,
    // never merely accepted reliable receipt. Native boundaries are doubled.
    Endpoint ordered{{},2,9};Use(ordered);testNow=10000;playerStorage.ready=true;playerStorage.host=1;
    playerStorage.receiver.Begin(1,{72,9});player_wire::Packet ack;ack.kind=Kind::Ack;ack.source={31,3};ack.target={72,9};
    assert(playerStorage.receiver.Acknowledge(1,ack));playerStorage.receiver.baselineReceived=true;
    native={};native.active=native.bound=native.baseline=true;native.peerId=1;native.epoch=31;native.generation=9;
    playerStorage.holdRevision=1;playerStorage.holdSentAt=testNow;
    auto ingress=[&](player_wire::Packet p,uint64_t sender=1){uint8_t bytes[player_wire::MaxBytes];auto n=player_wire::Encode(p,bytes,sizeof(bytes));assert(n);assert(PlayerChannelReceive(sender,bytes,n));};
    player_wire::Packet eq;eq.kind=Kind::Equipment;eq.source={31,3};eq.target={72,9};eq.revision=eq.equipment.revision=1;eq.equipment.capturedMs=testNow;
    packets.clear();ingress(eq);NativeAcknowledgments(testNow);assert(!HasPacket(Kind::EquipmentApplied)&&equipmentNative.pending);
    equipmentNative.pending=false;equipmentNative.appliedRevision=1;NativeAcknowledgments(testNow);assert(Take(1,Kind::EquipmentApplied).bytes.size()==player_wire::HeaderBytes);
    player_wire::Packet event;event.kind=Kind::Transition;event.source=eq.source;event.target=eq.target;event.revision=event.equipmentRevision=1;
    event.input.generation=3;event.input.sequence=12;event.input.capturedMs=testNow;event.input.enabled=1;event.input.aim.valid=1;event.input.aim.direction[2]=1;event.input.aim.distance=100;event.input.actions[0]=0x11;event.rootValid=true;
    packets.clear();ingress(event);assert(transitionReceipts==1&&native.transitionQueued==1);NativeAcknowledgments(testNow);assert(!HasPacket(Kind::TransitionApplied));
    ingress(event);assert(transitionReceipts==1);auto gap=event;gap.revision=3;gap.input.sequence=14;ingress(gap);assert(transitionReceipts==1);
    native.transitionApplied=1;native.transitionQueued=0;NativeAcknowledgments(testNow);assert(Take(1,Kind::TransitionApplied).bytes.size()==player_wire::HeaderBytes);
    event.revision=2;event.input.sequence=13;event.input.actions[0]=0x10;ingress(event);assert(transitionReceipts==2);
    {
        // An in-order edge older than the ordered window (a stall on either
        // side) is retired, never applied or re-timed, so the sender's ACK
        // deadline cannot end the session. Order/identity checks still apply.
        const auto savedStorage=playerStorage;const auto savedNative=native;const auto savedNow=testNow;
        const auto savedReceipts=transitionReceipts;const auto clock=playerStorage.receiver;
        auto late=event;late.revision=3;late.input.sequence=14; // capture time unchanged (10000)
        testNow+=session_timeouts::kOrderedEventMaxAgeMs+1;packets.clear();ingress(late);
        assert(transitionReceipts==2&&native.transitionRetired==3&&playerStorage.transitionStale==1&&playerStorage.ready);
        assert(playerStorage.receiver.transitionRevision==3&&playerStorage.receiver.clockLocal==clock.clockLocal&&
               playerStorage.receiver.clockSource==clock.clockSource);
        NativeAcknowledgments(testNow);assert(HasPacket(Kind::TransitionRetired));
        auto skipped=late;skipped.revision=5;skipped.input.sequence=16;const auto rejected=playerStorage.rejected;
        ingress(skipped);assert(native.transitionRetired==3&&playerStorage.rejected==rejected+1);
        // A sender-clamped age (exactly the window) is retired even where the
        // mapped clock alone would admit it, and never rebases that clock.
        auto clamped=late;clamped.revision=4;clamped.input.sequence=15;clamped.input.capturedMs=testNow;
        clamped.ageMs=uint16_t(session_timeouts::kOrderedEventMaxAgeMs);ingress(clamped);
        assert(transitionReceipts==2&&native.transitionRetired==4&&playerStorage.transitionStale==2&&
               playerStorage.receiver.clockLocal==clock.clockLocal&&playerStorage.receiver.clockSource==clock.clockSource);
        // At 10-15 fps an edge 400 ms past capture is still applied in order.
        auto lowFps=clamped;lowFps.revision=5;lowFps.input.sequence=16;lowFps.ageMs=0;testNow+=400;ingress(lowFps);
        assert(transitionReceipts==3&&native.transitionReceived==5&&lastNativeInputClock==lowFps.input.capturedMs);
        playerStorage=savedStorage;native=savedNative;testNow=savedNow;transitionReceipts=savedReceipts;packets.clear();
    }
    {
        // A sender that stalled between capture and send serves its journal
        // instead of ending the session: a stale unsent edge goes out once
        // with a clamped codec age (its capture time unchanged), a sent edge
        // past the 250 ms lease is left to reliable transport, and the edges
        // behind it are still served.
        const auto savedStorage=playerStorage;const auto savedNow=testNow;
        playerStorage.equipment.acked=1;playerStorage.transitions.clear();packets.clear();
        FullPlayerInputTransition first;first.revision=1;first.state.input=event.input;first.state.input.capturedMs=testNow;
        first.state.equipment.revision=first.state.equipmentRevision=1;first.state.rootValid=true;
        auto second=first;second.revision=2;second.state.input.sequence=first.state.input.sequence+1;
        capturedTransitions={first,second};testNow+=5000;SendTransitions(testNow);
        assert(playerStorage.ready&&playerStorage.transitions.size()==2&&playerStorage.transitions[0].firstSent==testNow);
        std::vector<player_wire::Packet> edges;
        for(const auto& wire:packets)if(wire.bytes[5]==uint8_t(Kind::Transition)){player_wire::Packet q;
            assert(player_wire::Decode(wire.bytes.data(),unsigned(wire.bytes.size()),q));edges.push_back(q);}
        assert(edges.size()==2&&edges[0].revision==1&&edges[1].revision==2&&
               edges[0].ageMs==session_timeouts::kOrderedEventMaxAgeMs&&edges[0].input.capturedMs==first.state.input.capturedMs);
        packets.clear();testNow+=100;SendTransitions(testNow);assert(playerStorage.ready&&!HasPacket(Kind::Transition));
        // A backlog far beyond the old 64-edge cap (peer silent while a button is held).
        std::vector<FullPlayerInputTransition> held;for(uint32_t r=3;r<3+900;++r){auto e=first;e.revision=r;e.state.input.sequence+=r;held.push_back(e);}
        capturedTransitions=held;for(unsigned tick=0;tick<32&&!capturedTransitions.empty();++tick)SendTransitions(testNow);
        assert(capturedTransitions.empty()&&playerStorage.ready&&playerStorage.transitions.size()==902);
        playerStorage=savedStorage;testNow=savedNow;capturedTransitions.clear();packets.clear();
    }
    {
        // Edge 1 is retried while edge 2 is not due yet: the retry must not lower the sent mark, or the receiver's
        // acknowledgment of its newest edge (2) is refused and nothing behind it is ever sent (flare_client).
        const auto savedStorage=playerStorage;const auto savedNow=testNow;const auto rejected=playerStorage.rejected;
        playerStorage.equipment.acked=1;playerStorage.transitions.clear();playerStorage.transitionSent=playerStorage.transitionAcked=0;
        FullPlayerInputTransition first;first.revision=1;first.state.input=event.input;first.state.input.capturedMs=testNow;
        first.state.equipment.revision=first.state.equipmentRevision=1;first.state.rootValid=true;
        capturedTransitions={first};SendTransitions(testNow);
        auto second=first;second.revision=2;++second.state.input.sequence;second.state.input.capturedMs=testNow+=50;
        capturedTransitions={second};SendTransitions(testNow);assert(playerStorage.transitionSent==2);
        packets.clear();testNow+=60;SendTransitions(testNow);assert(HasPacket(Kind::Transition)&&playerStorage.transitionSent==2);
    // More than a minute without an answer (the copy was held by a terminal's animation): asked again, the session goes on
    // (it ended here).
    for(unsigned minute=0;minute<3;++minute){packets.clear();testNow+=session_timeouts::kPeerSilenceMs+1000;SendTransitions(testNow);
        assert(playerStorage.ready&&HasPacket(Kind::Transition)&&playerStorage.transitions.size()==2);}
        player_wire::Packet ack;ack.kind=Kind::TransitionApplied;ack.source=event.source;ack.target=event.target;ack.revision=2;ingress(ack);
        assert(playerStorage.rejected==rejected&&playerStorage.transitionAcked==2&&playerStorage.transitions.empty());
        playerStorage=savedStorage;testNow=savedNow;capturedTransitions.clear();packets.clear();
    }
    player_wire::Packet hp;hp.kind=Kind::Health;hp.source=eq.source;hp.target=eq.target;hp.revision=1;hp.health=0;hp.maximumHealth=1000;hp.healthCapturedMs=testNow;
    playerStorage.host=2;ingress(hp);assert(!healthReceipts);playerStorage.host=1;ingress(hp);assert(healthReceipts==1&&healthNative[1].pending);
    packets.clear();NativeAcknowledgments(testNow);assert(!HasPacket(Kind::HealthApplied));
    healthNative[1].pending=false;healthNative[1].appliedRevision=1;healthNative[1].deathRequested=true;NativeAcknowledgments(testNow);
    assert(Take(1,Kind::HealthApplied).bytes.size()==player_wire::HealthBytes);ingress(hp);assert(healthReceipts==1);
    // A native grab retires the queued ordinary release, then advertises a
    // concrete hold token. Cleanup crossing a reliable retirement packet may
    // retire it afterward, but cannot count it as consumed native input.
    native.transitionQueued=0;native.transitionRetired=2;native.pairedHeld=true;packets.clear();
    NativeAcknowledgments(testNow);auto held=Take(1,Kind::PairedHold);player_wire::Packet heldPacket;
    assert(player_wire::Decode(held.bytes.data(),unsigned(held.bytes.size()),heldPacket)&&heldPacket.pairedHeld);
    player_wire::Packet retire;retire.kind=Kind::TransitionRetireRequest;retire.source=eq.source;retire.target=eq.target;
    retire.revision=3;retire.holdRevision=heldPacket.revision;ingress(retire);
    assert(native.transitionRetired==3&&native.transitionApplied==1&&transitionReceipts==2);
    native.pairedHeld=false;NativeAcknowledgments(++testNow);retire.revision=4;ingress(retire);
    assert(native.transitionRetired==4&&native.transitionApplied==1);
    retire.revision=5;++retire.holdRevision;ingress(retire);assert(native.transitionRetired==4);
    --retire.holdRevision;testNow+=session_timeouts::kPeerSilenceMs+1;ingress(retire);assert(native.transitionRetired==4);
    // Scripted native animation has its own authenticated hold token. A paired
    // retirement token can never retire input on behalf of hiding, or vice versa.
    native.scriptedHeld=true;native.scriptedHold=11;packets.clear();NativeAcknowledgments(++testNow);
    auto scripted=Take(1,Kind::ScriptedHold);player_wire::Packet scriptedPacket;
    assert(player_wire::Decode(scripted.bytes.data(),unsigned(scripted.bytes.size()),scriptedPacket)&&scriptedPacket.pairedHeld);
    retire.kind=Kind::ScriptedRetireRequest;retire.revision=5;retire.holdRevision=scriptedPacket.revision;ingress(retire);
    assert(native.transitionRetired==5&&native.transitionApplied==1&&transitionReceipts==2);
    retire.kind=Kind::TransitionRetireRequest;retire.revision=6;ingress(retire);assert(native.transitionRetired==5);
    native.scriptedHeld=false;NativeAcknowledgments(++testNow);retire.kind=Kind::ScriptedRetireRequest;ingress(retire);
    assert(native.transitionRetired==6&&native.transitionApplied==1);
    testNow+=session_timeouts::kPeerSilenceMs+1;retire.revision=7;ingress(retire);assert(native.transitionRetired==6);
    // Native ordinary input may stop during a grab. Matched control heartbeats
    // keep the peer alive without refreshing the input clock or hold deadline.
    playerStorage={};playerStorage.ready=true;playerStorage.host=1;
    playerStorage.receiver.Begin(1,{72,9});ingress(ack);playerStorage.lastReceive=testNow;
    const auto lastState=playerStorage.lastReceive;
    auto hold=heldPacket;hold.source={31,3};hold.target={72,9};hold.revision=1;hold.pairedHeld=true;ingress(hold);
    const auto holdStart=playerStorage.peerHoldSince;const auto sourceClock=playerStorage.receiver.clockLocal;
    uint64_t admittedPeer=1;
    for(unsigned second=0;second<10;++second){
        testNow+=1000;ingress(ack);ingress(hold);PlayerChannelTick(&admittedPeer,1,true,1);
        assert(playerStorage.ready&&playerStorage.lastReceive==lastState&&playerStorage.lastAuthenticated==testNow);
        assert(playerStorage.peerHoldSince==holdStart&&playerStorage.receiver.clockLocal==sourceClock);
    }
    const auto authenticated=playerStorage.lastAuthenticated;
    player_wire::Packet hello;hello.source={999,3};testNow+=1;ingress(hello);
    auto wrongEcho=ack;wrongEcho.target.session++;ingress(wrongEcho);
    assert(playerStorage.lastAuthenticated==authenticated&&playerStorage.ready);
    // A hold whose end is lost: the peer says so once a second for three minutes. The link lives, and after kHoldReportMs our
    // presses go the ordinary way again. Until 0.10.19 the session was given up after 60 s.
    assert(PeerHolds(testNow));
    for(unsigned second=0;second<180;++second){testNow+=1000;ingress(ack);ingress(hold);PlayerChannelTick(&admittedPeer,1,true,1);
        assert(playerStorage.ready&&playerStorage.peerHeld);
        assert(PeerHolds(testNow)==(testNow-holdStart<=kHoldReportMs));}
    assert(playerStorage.holdsDoubted==1);
    {   // A press made then is sent as a press, and one asked back during the hold without an answer as well.
        playerStorage.transitions.clear();packets.clear();
        aimp::FullPlayerInputTransition event;event.revision=1;event.state.rootValid=true;event.state.input.sequence=1;event.state.input.generation=9;event.state.input.capturedMs=testNow;
        std::memset(event.state.input.actions,0x10,41);
        capturedTransitions={event};SendTransitions(testNow);assert(HasPacket(Kind::Transition)&&!HasPacket(Kind::TransitionRetireRequest));
        playerStorage.transitions.front().retireHold=1;playerStorage.transitions.front().firstSent=testNow;packets.clear();
        testNow+=kResendMs+1;SendTransitions(testNow);assert(HasPacket(Kind::Transition)&&!playerStorage.transitions.front().retireHold);
        // Nobody empties the journal: nothing more is taken out of it, and the link goes on.
        while(playerStorage.transitions.size()<kMaxTransitions-10)playerStorage.transitions.push_back(playerStorage.transitions.back());
        capturedTransitions={event};SendTransitions(testNow);assert(playerStorage.ready&&capturedTransitions.size()==1);
        capturedTransitions.clear();playerStorage.transitions.clear();packets.clear();
    }
    // A scripted hold that is not said again (its refresh was lost) ends by itself too.
    hold.revision=2;hold.pairedHeld=false;ingress(hold);assert(!playerStorage.peerHeld&&!PeerHolds(testNow)&&!playerStorage.holdDoubted);
    {auto hide=hold;hide.kind=Kind::ScriptedHold;hide.revision=1;hide.pairedHeld=true;ingress(hide);assert(PeerHolds(testNow));
     for(unsigned second=0;second<90;++second){testNow+=1000;ingress(ack);PlayerChannelTick(&admittedPeer,1,true,1);assert(playerStorage.ready);}
     assert(!PeerHolds(testNow));}
    // Death drains two explicitly final outcomes before barrier teardown. An
    // unacknowledged older positive outcome is superseded, never mistaken for
    // the final death acknowledgment. Native boundaries remain doubled.
    playerStorage={};playerStorage.ready=true;playerStorage.host=selfId=1;testGeneration=3;SteamTransport::Get().Init();
    playerStorage.receiver.Begin(2,{31,3});auto hostAck=ack;hostAck.source={72,9};hostAck.target={31,3};ingress(hostAck,2);
    native={};native.peerId=2;native.epoch=72;native.generation=3;native.bound=true;native.verified=1;
    native.constructionAttempted=native.restartRequired=true;std::strcpy(native.reason,"player_death_restart_required");
    playerStorage.health[0].packet.revision=1;healthCaptureAvailable=true;capturedHealth[0]=0;capturedHealth[1]=700;packets.clear();
    assert(PlayerChannelDrainTerminalHealth(1)&&playerStorage.terminal.active&&playerStorage.terminal.superseded[0]==1);
    player_wire::Packet finals[2];
    auto positive=Take(2,Kind::Health);assert(player_wire::Decode(positive.bytes.data(),unsigned(positive.bytes.size()),finals[1]));
    assert(finals[1].terminalHealth&&finals[1].healthLane==1&&finals[1].health==700&&!playerStorage.terminal.zeroArmed[0]);
    for(const auto& wire:packets)assert(wire.bytes[5]!=uint8_t(Kind::Health));
    // Slow native readback may exceed the ordinary250ms input lease; the zero
    // outcome has not been sent yet and needs an actual fresh HP0 capture.
    testNow+=500;auto positiveAck=finals[1];positiveAck.kind=Kind::HealthApplied;
    std::swap(positiveAck.source,positiveAck.target);ingress(positiveAck,2);
    assert(PlayerChannelDrainTerminalHealth(1));auto zero=Take(2,Kind::Health);
    assert(player_wire::Decode(zero.bytes.data(),unsigned(zero.bytes.size()),finals[0]));
    assert(finals[0].terminalHealth&&finals[0].health==0&&finals[0].revision==2&&finals[0].healthCapturedMs==testNow);
    auto zeroAck=finals[0];zeroAck.kind=Kind::HealthApplied;std::swap(zeroAck.source,zeroAck.target);ingress(zeroAck,2);
    assert(!PlayerChannelDrainTerminalHealth(1)&&playerStorage.terminal.complete&&!playerStorage.terminal.active);
    assert(Take(2,Kind::HealthDrainComplete).bytes.size()==player_wire::HeaderBytes);
    // No-ack terminal retirement stays bounded and cannot reopen ordinary input.
    playerStorage.terminal={};assert(PlayerChannelDrainTerminalHealth(1));const auto terminalStart=testNow;
    testNow+=4999;assert(PlayerChannelDrainTerminalHealth(1));testNow=terminalStart+5000;
    assert(!PlayerChannelDrainTerminalHealth(1)&&playerStorage.terminal.timedOut&&!playerStorage.terminal.complete);
    // Native damage during draining invalidates the frozen result instead of
    // sealing a stale surviving-player HP or sending a premature death lane.
    playerStorage.terminal={};assert(PlayerChannelDrainTerminalHealth(1));capturedHealth[1]=699;++testNow;
    assert(!PlayerChannelDrainTerminalHealth(1)&&playerStorage.terminal.failed&&!playerStorage.terminal.complete&&
           !std::strcmp(playerStorage.terminal.state,"terminal_source_health_changed")&&!playerStorage.terminal.zeroArmed[0]);
    // Ordinary producer samples both actors first: a new HP0 cannot race the
    // positive-before-zero terminal ordering, regardless of its lane index.
    for(unsigned deadLane=0;deadLane<2;++deadLane){
        playerStorage.health[0]=playerStorage.health[1]={};capturedHealth[0]=capturedHealth[1]=700;capturedHealth[deadLane]=0;packets.clear();
        SendHealth(testNow);assert(packets.empty()&&!playerStorage.health[0].packet.revision&&!playerStorage.health[1].packet.revision);
    }
    {   // The host's copy is constructed at full HP. Lane 1 starts from the client's own
        // Baseline HP: one native seed of the copy before the first outcome, then that value.
        const auto lanes=[&](){player_wire::Packet out[2];unsigned seen=0;
            for(const auto& wire:packets)if(wire.bytes[5]==uint8_t(Kind::Health)){player_wire::Packet q;
                assert(player_wire::Decode(wire.bytes.data(),unsigned(wire.bytes.size()),q));out[q.healthLane]=q;++seen;}
            assert(seen==2);packets.clear();return std::pair<player_wire::Packet,player_wire::Packet>(out[0],out[1]);};
        const auto fresh=[&](uint32_t peerHealth,uint32_t peerMaximum){
            playerStorage={};playerStorage.ready=true;playerStorage.host=selfId=1;SteamTransport::Get().Init();
            playerStorage.receiver.Begin(2,{31,3});ingress(hostAck,2);playerStorage.peerHealth=peerHealth;playerStorage.peerMaximum=peerMaximum;
            healthCaptureAvailable=true;capturedHealth[0]=776;capturedHealth[1]=1000;seedNative={};seedRequests=0;packets.clear();};
        fresh(640,1000);
        SendHealth(testNow);assert(!HasPacket(Kind::Health)&&seedRequests==1&&seedNative.queued&&seedNative.desired==640);
        SendHealth(testNow);assert(!HasPacket(Kind::Health)&&seedRequests==1);   // the copy's phase has not run it yet
        SeedPhaseDouble();SendHealth(testNow);assert(!HasPacket(Kind::Health)&&playerStorage.seed.done&&playerStorage.seed.applied);
        SendHealth(testNow);auto sent=lanes();assert(sent.first.health==776&&sent.second.health==640&&sent.second.revision==1);
        // Once: a later Baseline value never re-seeds; host outcomes follow the copy.
        playerStorage.peerHealth=500;auto ackLane=[&](const player_wire::Packet& p){auto a=p;a.kind=Kind::HealthApplied;std::swap(a.source,a.target);ingress(a,2);};
        ackLane(sent.first);ackLane(sent.second);capturedHealth[1]=539;++testNow;SendHealth(testNow);
        assert(seedRequests==1);for(const auto& wire:packets){player_wire::Packet q;assert(player_wire::Decode(wire.bytes.data(),unsigned(wire.bytes.size()),q));
            assert(q.kind==Kind::Health&&q.healthLane==1&&q.health==539&&q.revision==2);}packets.clear();
        // Already equal: no native call. A different maximum: no seed, lane 1 from the copy as before.
        fresh(1000,1000);SendHealth(testNow);assert(!seedRequests&&playerStorage.seed.done&&!HasPacket(Kind::Health));
        SendHealth(testNow);assert(lanes().second.health==1000);
        fresh(640,900);SendHealth(testNow);assert(!seedRequests&&!std::strcmp(playerStorage.seed.reason,"client_health_maximum_differs"));
        SendHealth(testNow);assert(lanes().second.health==1000);
        // A copy whose actor phase never runs the queued seed: bounded by the native lease, then the copy.
        fresh(640,1000);{const auto start=testNow;SendHealth(testNow);assert(seedNative.queued);
            testNow=start+session_timeouts::kNativeApplicationMs-1;SendHealth(testNow);assert(!playerStorage.seed.done);
            testNow=start+session_timeouts::kNativeApplicationMs;SendHealth(testNow);
            assert(!std::strcmp(playerStorage.seed.reason,"seed_copy_phase_never_ran")&&!seedNative.queued);
            SendHealth(testNow);assert(lanes().second.health==1000);testNow=start;}
        // A refused native seed is a reason, not a stall.
        fresh(640,1000);seedNative.queued=true;SendHealth(testNow);assert(!std::strcmp(playerStorage.seed.reason,"seed_already_queued"));
        seedNative={};SendHealth(testNow);assert(lanes().second.health==1000);
        // No reported HP (every Baseline carries it; one capture can fail): bounded wait, then the copy.
        fresh(0,0);const auto start=testNow;SendHealth(testNow);assert(!HasPacket(Kind::Health)&&!playerStorage.seed.done);
        testNow=start+session_timeouts::kPeerReceiptMs-1;SendHealth(testNow);assert(!playerStorage.seed.done);
        testNow=start+session_timeouts::kPeerReceiptMs;SendHealth(testNow);assert(!std::strcmp(playerStorage.seed.reason,"client_baseline_health_unreported"));
        SendHealth(testNow);assert(lanes().second.health==1000);testNow=start;
        playerStorage={};packets.clear();healthCaptureAvailable=false;
    }
    // Loaded peers must keep neutral baselines and equipment progressing while
    // native gameplay admission is closed. Opening the load barrier alone must
    // not arm ordinary transitions or the native remote action consumer.
    playerStorage={};native={};equipmentNative={};healthNative[0]=healthNative[1]={};
    selfId=1;testGeneration=3;testNow=100000;healthCaptureAvailable=false;captureTransitions=false;
    SteamTransport::Get().Init();playerStorage.ready=true;playerStorage.host=1;
    playerStorage.receiver.Begin(2,{31,3});ingress(hostAck,2);playerStorage.baselineAcked=true;
    native.active=native.bound=native.baseline=native.verified=true;
    native.peerId=2;native.epoch=72;native.generation=3;
    uint64_t setupPeer=2;packets.clear();PlayerChannelTick(&setupPeer,1,true,1,false);
    assert(!gameplayInputEnabled&&!captureTransitions&&!playerStorage.captureArmed);
    auto neutral=Take(2,Kind::State);player_wire::Packet neutralState;
    assert(player_wire::Decode(neutral.bytes.data(),unsigned(neutral.bytes.size()),neutralState));
    assert(!neutralState.input.enabled&&!neutralState.input.direction&&!neutralState.input.magnitude);
    for(auto action:neutralState.input.actions)assert(action==0x10);
    auto setupEquipment=Take(2,Kind::Equipment);player_wire::Packet equipmentAck;
    assert(player_wire::Decode(setupEquipment.bytes.data(),unsigned(setupEquipment.bytes.size()),equipmentAck));
    equipmentAck.kind=Kind::EquipmentApplied;std::swap(equipmentAck.source,equipmentAck.target);ingress(equipmentAck,2);
    assert(playerStorage.equipment.acked==1&&!captureTransitions);
    assert(!PlayerChannelGameplayOpen()&&!captureTransitions); // Receipt is not native readiness.
    equipmentNative.peer=2;equipmentNative.epoch=72;equipmentNative.generation=3;
    equipmentNative.revision=equipmentNative.appliedRevision=1;equipmentNative.pending=false;
    for(auto& lane:playerStorage.health){lane.packet.revision=1;lane.acked=1;}
    assert(PlayerChannelGameplayOpen()&&captureTransitions&&playerStorage.captureArmed);
    assert(!gameplayInputEnabled); // Journal preparation alone cannot release native input.
    testNow+=50;packets.clear();PlayerChannelTick(&setupPeer,1,true,1,true);
    assert(gameplayInputEnabled&&captureTransitions&&playerStorage.captureArmed);
    auto admittedState=Take(2,Kind::State);
    assert(player_wire::Decode(admittedState.bytes.data(),unsigned(admittedState.bytes.size()),neutralState)&&neutralState.input.enabled);
    // Reliable world requests use the existing player timeline without changing
    // its clock/lease. A delayed request cannot be refreshed by receipt time.
    playerStorage.receiver.baselineReceived=true;
    assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow)); // No admitted input clock.
    assert(playerStorage.receiver.MapAge(testNow,0,testNow));
    const auto requestClock=playerStorage.receiver;
    const auto requestAuthenticated=playerStorage.lastAuthenticated;
    assert(PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));
    assert(PlayerChannelAdmitInteraction(2,72,testNow,0,testNow+250));
    uint32_t admittedAge=0;assert(PlayerChannelAdmitInteraction(2,72,testNow,10,testNow+200,&admittedAge)&&admittedAge==200);
    assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow+251));
    assert(!PlayerChannelAdmitInteraction(2,72,testNow,251,testNow));
    assert(!PlayerChannelAdmitInteraction(3,72,testNow,0,testNow));
    assert(!PlayerChannelAdmitInteraction(2,73,testNow,0,testNow));
    // A forward source time must not move the baseline for a later stale request.
    assert(PlayerChannelAdmitInteraction(2,72,testNow+100,0,testNow));
    assert(!PlayerChannelAdmitInteraction(2,72,testNow+251,0,testNow));
    // These requests are reliable: over a measured 250 ms relay path one
    // retransmission is tolerated (frame_window::ReliableWindowMs: 250 -> 575
    // ms). The probe's round trip includes a frame of each end, which the
    // window subtracts. Unmeasured, the window is the 250 ms lease above.
    frame_window::PublishRtt(250+frame_window::LocalFrameMs()+frame_window::PeerFrameMs());
    assert(frame_window::NetRttMs()==250&&PlayerChannelInteractionWindowMs()==575);
    assert(PlayerChannelAdmitInteraction(2,72,testNow,0,testNow+575)&&!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow+576));
    assert(PlayerChannelAdmitScriptedState(2,72,testNow,0,testNow+575)&&!PlayerChannelAdmitScriptedState(2,72,testNow,0,testNow+576));
    assert(PlayerChannelClockRead().windowMs==575);
    frame_window::PublishRtt(0);assert(PlayerChannelInteractionWindowMs()==250);
    assert(playerStorage.receiver.clockSource==requestClock.clockSource&&
           playerStorage.receiver.clockLocal==requestClock.clockLocal&&
           playerStorage.lastAuthenticated==requestAuthenticated);
    native.pairedHeld=true;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));native.pairedHeld=false;
    // The peer's copy of OUR player is in a grab, a locker or a terminal: nothing to do with what the peer's player asks for.
    playerStorage.peerHeld=true;assert(PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));playerStorage.peerHeld=false;
    playerStorage.peerScripted=true;assert(PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));playerStorage.peerScripted=false;
    native.inputRevoked=true;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));native.inputRevoked=false;
    native.restartRequired=true;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));native.restartRequired=false;
    ++native.epoch;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));--native.epoch;
    ++testGeneration;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));--testGeneration;
    native.scriptedHeld=true;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));
    assert(PlayerChannelAdmitScriptedState(2,72,testNow,0,testNow));
    assert(!PlayerChannelAdmitScriptedState(2,72,testNow,0,testNow+251));
    native.pairedHeld=true;assert(!PlayerChannelAdmitScriptedState(2,72,testNow,0,testNow));native.pairedHeld=false;
    native.scriptedHeld=false;
    assert(playerStorage.receiver.clockSource==requestClock.clockSource&&playerStorage.receiver.clockLocal==requestClock.clockLocal);
    playerStorage.terminal.started=true;assert(!PlayerChannelAdmitInteraction(2,72,testNow,0,testNow));
    assert(!PlayerChannelAdmitScriptedState(2,72,testNow,0,testNow));
    playerStorage.terminal.started=false;native.scriptedHeld=true;native.scriptedHold=7;scriptedLeaseCurrent=false;
    // An expired hold frees the copy; the link stays (hiding restarts by itself).
    NativeAcknowledgments(testNow);assert(playerStorage.ready&&!native.scriptedHeld);
    // An explicit offline receiver proves its own physical/equipment baseline;
    // it has no second player to send Applied and must not arm observer input.
    // Exercise the real replay bootstrap decoder and LocalTick/RunAt boundary.
    playerReplay={};playerStorage={};native={};equipmentNative={};healthNative[0]=healthNative[1]={};medicalNative={};
    captureTransitions=false;scriptedLeaseCurrent=true;healthCaptureAvailable=false;packets.clear();testNow=200000;testGeneration=3;
    playerStorage.ready=true;playerStorage.host=ReplayPeer;playerStorage.receiver.Begin(ReplayPeer,{31,3});
    auto replayAck=ack;replayAck.source={72,1};replayAck.target={31,3};ingress(replayAck,ReplayPeer);
    auto& replay=playerReplay;replay.playing=replay.held=replay.coordinated=true;replay.generation=3;replay.started=testNow;replay.sourceStarted=5000;
    player_wire::Packet recordedState;recordedState.kind=Kind::State;recordedState.source={1,7};recordedState.target={2,7};
    recordedState.input.generation=7;recordedState.input.sequence=10;recordedState.input.capturedMs=5000;recordedState.input.enabled=1;
    recordedState.input.aim.valid=1;recordedState.input.aim.direction[2]=1;recordedState.input.aim.distance=100;recordedState.rootValid=true;recordedState.equipmentRevision=1;
    auto recordedEquipment=eq;recordedEquipment.source={1,7};recordedEquipment.target={2,7};recordedEquipment.equipment.capturedMs=5000;
    replay.rows={{0,recordedEquipment},{0,recordedState}};
    nativeContext={0x400000,0x10000,0x20000,0x30000,3,42,7};nativeContextAvailable=true;
    PlayerChannelLocalTick();assert(equipmentNative.pending&&!replay.baselineReady&&!PlayerChannelAdmissionRead().physical);
    equipmentNative.pending=false;equipmentNative.appliedRevision=1;
    PlayerChannelLocalTick();assert(!replay.baselineReady); // Native physical readback is still missing.
    native.actorId=42;native.verified=1;PlayerChannelLocalTick();
    auto replayAdmission=PlayerChannelAdmissionRead();
    assert(replay.baselineReady&&replayAdmission.replayPhysical&&replayAdmission.physical&&!replayAdmission.ready);
    assert(!playerStorage.baselineAcked&&!playerStorage.captureArmed&&!captureTransitions&&packets.empty());
    assert(!PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow)); // Preparation is not running gameplay.
    assert(!std::strcmp(PlayerChannelReplayRunAt(testNow),"replaying"));
    const auto replayClock=playerStorage.receiver;const auto replayAuthenticated=playerStorage.lastAuthenticated;
    assert(PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow));
    assert(PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow+250));
    assert(!PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow+251));
    assert(!PlayerChannelAdmitInteraction(ReplayPeer,73,testNow,0,testNow));
    assert(!PlayerChannelAdmitInteraction(12,72,testNow,0,testNow));
    assert(!playerStorage.baselineAcked&&!playerStorage.captureArmed&&!captureTransitions&&packets.empty());
    assert(playerStorage.receiver.clockLocal==replayClock.clockLocal&&playerStorage.receiver.clockSource==replayClock.clockSource&&
        playerStorage.lastAuthenticated==replayAuthenticated);
    equipmentNative.revision=2;equipmentNative.pending=true;
    assert(PlayerChannelAdmissionRead().replayPhysical&&PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow));
    // Later equipment work does not erase the completed baseline. Replacement,
    // failed ownership, stopped timeline, and native holds still refuse use.
    for(unsigned invalid=0;invalid<14;++invalid){
        const auto context=nativeContext;const auto beforeNative=native;const auto beforeEquipment=equipmentNative;
        if(invalid==0)++nativeContext.body;else if(invalid==1)++nativeContext.inventory;else if(invalid==2)++nativeContext.localId;
        else if(invalid==3)++native.actorId;else if(invalid==4)++native.epoch;else if(invalid==5)native.restartRequired=true;
        else if(invalid==6)native.inputRevoked=true;else if(invalid==7)equipmentNative.failed=true;else if(invalid==8)++equipmentNative.epoch;
        else if(invalid==9)++testGeneration;else if(invalid==10)nativeContextAvailable=false;
        else if(invalid==11)replay.finished=true;else if(invalid==12)native.pairedHeld=true;else native.scriptedHeld=true;
        assert(!PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow));
        nativeContext=context;native=beforeNative;equipmentNative=beforeEquipment;if(invalid==9)--testGeneration;
        nativeContextAvailable=true;replay.finished=false;
    }
    Config::Get().mode="client";assert(!PlayerChannelAdmissionRead().replayPhysical&&!PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow));Config::Get().mode="off";
    ++playerStorage.receiver.local.session;assert(!PlayerChannelAdmissionRead().replayPhysical);--playerStorage.receiver.local.session;
    ++playerStorage.receiver.remote.generation;assert(!PlayerChannelAdmissionRead().replayPhysical);--playerStorage.receiver.remote.generation;
    playerStorage.realPeers=1;assert(!PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow));playerStorage.realPeers=0;
    replay.playing=false;assert(!PlayerChannelAdmissionRead().physical&&!PlayerChannelAdmitInteraction(ReplayPeer,72,testNow,0,testNow));
    // The same native receiver outside the explicit replay still needs real
    // peer Applied/source-capture admission; no replay receipt mutates those.
    assert(!playerStorage.baselineAcked&&!playerStorage.captureArmed&&!captureTransitions);
    // Replay must include the recorded capture age, not only scheduler delay.
    // Run the actual LocalTick -> Inject -> decoder -> native boundary. These
    // are packet-timing checks; the doubled native endpoint proves no physics.
    const auto ageStorage=playerStorage;const auto ageNative=native;const auto ageEquipment=equipmentNative;
    struct ReplayAgeCase{Kind kind;uint16_t age;uint32_t delay;bool dropped,expired;};
    unsigned ageCase=0;
    for(const auto c:{ReplayAgeCase{Kind::State,16,94,true,false},
                     ReplayAgeCase{Kind::State,80,20,false,false},
                     ReplayAgeCase{Kind::State,80,21,true,false},
                     ReplayAgeCase{Kind::Transition,80,31,false,false},
                     ReplayAgeCase{Kind::Transition,125,125,false,false},
                     // 10-15 fps: an ordered edge past the old 250 ms bound is admitted.
                     ReplayAgeCase{Kind::Transition,125,126,false,false},
                     // Window boundary in the recorded age; the scheduler delay
                     // stays inside the harness's 1 s readback allowance.
                     ReplayAgeCase{Kind::Transition,2500,499,false,false},
                     ReplayAgeCase{Kind::Transition,2500,501,false,true}}){
        playerStorage=ageStorage;native=ageNative;equipmentNative=ageEquipment;
        equipmentNative.pending=false;equipmentNative.revision=equipmentNative.appliedRevision=1;
        testNow=201000+(++ageCase)*1000;
        auto packet=recordedState;packet.kind=c.kind;packet.ageMs=c.age;packet.input.sequence=100;
        packet.revision=c.kind==Kind::Transition?1:0;
        replay.playing=replay.settled=true;replay.finished=replay.hasPrevious=false;replay.error.clear();
        replay.started=testNow-1000-c.delay;replay.cursor=replay.dropped=0;
        replay.rows={{1000,packet}};
        const auto beforeApplies=applies,beforeTransitions=transitionReceipts,beforeReceived=playerStorage.received;
        PlayerChannelLocalTick();
        assert(replay.cursor==1&&replay.dropped==unsigned(c.dropped));
        if(c.expired){
            assert(!replay.playing&&replay.error=="replay_ordered_packet_expired"&&replay.failureCaptured);
        }else{
            assert(replay.playing&&replay.error.empty());
        }
        if(c.dropped||c.expired){
            assert(applies==beforeApplies&&transitionReceipts==beforeTransitions&&playerStorage.received==beforeReceived);
        }else{
            assert(applies==beforeApplies+unsigned(c.kind==Kind::State));
            assert(transitionReceipts==beforeTransitions+unsigned(c.kind==Kind::Transition));
            assert(lastNativeInputClock==testNow-c.delay-c.age&&lastNativeInputSequence==100+replay.sequenceOffset);
        }
    }
    // A recorded terminal HP0 is complete only after the matching native death
    // request/readback. Generic retirement and a different lifetime still fail.
    const auto terminalReplay=[&]{
        playerReplay={};playerStorage={};native={};equipmentNative={};healthNative[0]=healthNative[1]={};
        testGeneration=3;testNow=300000;healthCaptureAvailable=terminalNativeLease=true;capturedHealth[0]=700;
        playerStorage.ready=true;playerStorage.receiver.Begin(ReplayPeer,{31,3});
        playerStorage.receiver.remote={72,9};playerStorage.receiver.bound=true;playerStorage.healthReceived[0]=5;
        auto& r=playerReplay;r.playing=r.settled=r.coordinated=true;r.generation=3;r.terminalRevision=5;r.terminalMaximum=1000;
        r.rows.push_back({});r.cursor=1;
        native.bound=native.verified=native.restartRequired=true;native.peerId=ReplayPeer;native.epoch=72;native.generation=3;
        std::strcpy(native.reason,"player_death_restart_required");
        nativeContextAvailable=true;nativeContext={0x400000,0x1234,0x2345,0x3456,3,20,1};deathSeals=0;deathSealAccepted=true;
        auto& h=healthNative[1];h.active=h.remote=true;h.authority=ReplayPeer;h.epoch=72;h.generation=3;h.revision=h.appliedRevision=5;h.maximum=1000;
    };
    terminalReplay();PlayerChannelLocalTick();assert(playerReplay.playing&&!playerReplay.finished&&playerReplay.error.empty());
    healthNative[1].deathRequested=true;PlayerChannelLocalTick();assert(playerReplay.playing&&playerReplay.finished);
    assert(deathSeals==1&&lastDeathSeal.kind==FullPlayerDeathSealKind::OfflineNativeApplied&&lastDeathSeal.peer==ReplayPeer&&
        lastDeathSeal.epoch==72&&lastDeathSeal.generation==3&&lastDeathSeal.revision[0]==5&&!lastDeathSeal.revision[1]&&!lastDeathSeal.remoteLane);
    terminalReplay();healthNative[1].deathRequested=true;deathSealAccepted=false;PlayerChannelLocalTick();
    assert(!playerReplay.playing&&!playerReplay.finished&&playerReplay.error=="replay_terminal_dead_identity_seal_refused");
    terminalReplay();std::strcpy(native.reason,"native_actor_replaced_restart_required");PlayerChannelLocalTick();assert(!playerReplay.playing&&!playerReplay.error.empty());
    terminalReplay();++native.epoch;PlayerChannelLocalTick();assert(!playerReplay.playing&&!playerReplay.error.empty());
    terminalReplay();playerReplay.terminalRevision=0;PlayerChannelLocalTick();assert(!playerReplay.playing&&!playerReplay.error.empty());
    terminalReplay();PlayerChannelLocalTick();testNow+=5000;PlayerChannelLocalTick();assert(!playerReplay.playing&&!playerReplay.error.empty());
    // The production stop/retire boundary must retain the initiating native
    // refusal, including the exact pre-reset phase, before Clear overwrites it.
    terminalReplay();playerReplay.settled=false;playerReplay.terminalRevision=0;
    native.active=native.constructionAttempted=true;native.actorId=20;native.applied=native.verified=0;native.neutral=2;
    native.rootValid=native.physicsValid=true;native.root[1]=native.physical[1]=native.target[1]=12.7541f;
    std::strcpy(native.reason,"native_controller_replaced_restart_required");
    std::strcpy(native.firstFailureReason,"native_controller_replaced_restart_required");native.firstFailureAt=testNow-1;
    native.phase.atMs=testNow-1;native.phase.lease=2;native.phase.body=0x2CA38D00;
    native.phase.inputThread=native.phase.physicsThread=77740;native.phase.neutralSerial=2;native.phase.neutralObserved=1;
    native.phase.neutralLease=2;native.phase.pendingAt=testNow-30;native.phase.neutralPending=true;
    native.phase.controllerRead=native.phase.pinned=native.phase.fresh=true;
    native.phase.entry=native.phase.pinnedEntry=0x13381000;native.phase.wrapper=native.phase.pinnedWrapper=0x22001000;
    native.phase.physical=native.phase.pinnedPhysical=0x22002000;
    native.phase.shapeMask=7;native.phase.pinnedShapeMask=3;native.phase.shapeChangedMask=4;
    native.phase.moduleBase=0x370000;native.phase.shapes[2]=0x23001000;native.phase.shapeVtables[2]=0x1230000;
    native.phase.shapeVtableChangedMask=4;native.firstFailurePhase=native.phase;
    PlayerChannelLocalTick();
    assert(!playerReplay.playing&&playerReplay.error=="replay_unexpected_terminal_lifetime"&&playerReplay.failureCaptured);
    assert(!std::strcmp(native.reason,"peer_retired_restart_required"));
    const auto& refused=playerReplay.failedNative;
    assert(playerReplay.failureAt==testNow&&refused.firstFailureAt==testNow-1&&refused.active&&refused.bound&&refused.actorId==20);
    assert(refused.neutral==2&&!refused.applied&&!refused.corrections&&!refused.verified);
    assert(!std::strcmp(refused.reason,"native_controller_replaced_restart_required")&&
        !std::strcmp(refused.firstFailureReason,"native_controller_replaced_restart_required"));
    assert(refused.phase.body==0x2CA38D00&&refused.phase.inputThread==77740&&refused.phase.physicsThread==77740&&
        refused.firstFailurePhase.neutralSerial==2&&refused.firstFailurePhase.neutralObserved==1&&
        refused.firstFailurePhase.shapeChangedMask==4&&refused.firstFailurePhase.shapeVtableChangedMask==4&&
        refused.firstFailurePhase.shapes[2]==0x23001000&&!refused.firstFailurePhase.pinnedShapes[2]&&
        refused.firstFailurePhase.shapeVtables[2]==0x1230000&&refused.firstFailurePhase.moduleBase==0x370000);
    native={};++testNow;PlayerChannelReplayStop(); // Actual native cleanup cannot erase the retained receipt.
    assert(playerReplay.failureAt==testNow-1&&playerReplay.failedNative.phase.body==0x2CA38D00);
    const auto refusalJson=PlayerChannelJson();
    assert(refusalJson.find("\"replayFailure\":{\"captured\":true")!=std::string::npos&&
        refusalJson.find("\"reason\":\"native_controller_replaced_restart_required\"")!=std::string::npos&&
        refusalJson.find("\"shapeChangedMask\":4")!=std::string::npos);
    // A routine explicit stop and a proved native terminal outcome are not
    // failure receipts. They keep their existing retirement/seal behavior.
    terminalReplay();native.restartRequired=false;native.active=true;std::strcpy(native.reason,"native_input_following");
    PlayerChannelReplayStop();assert(!playerReplay.failureCaptured);
    terminalReplay();healthNative[1].deathRequested=true;PlayerChannelLocalTick();
    assert(playerReplay.finished&&playerReplay.error.empty());PlayerChannelReplayStop();assert(!playerReplay.failureCaptured);
    // Real host sealing retains BOTH exact ACK revisions; no seal occurs while
    // the positive or HP0 native readback is outstanding.
    playerReplay={};playerStorage={};native={};healthNative[0]=healthNative[1]={};packets.clear();selfId=1;SteamTransport::Get().Init();
    playerStorage.ready=true;playerStorage.host=1;playerStorage.receiver.Begin(2,{31,3});playerStorage.receiver.remote={72,9};playerStorage.receiver.bound=true;
    native.peerId=2;native.epoch=72;native.generation=3;native.bound=native.verified=native.restartRequired=true;
    std::strcpy(native.reason,"player_death_restart_required");capturedHealth[0]=700;capturedHealth[1]=0;deathSeals=0;deathSealAccepted=true;
    for(unsigned step=0;step<3;++step){
        const bool draining=PlayerChannelDrainTerminalHealth(1);
        if(step<2){assert(draining&&!deathSeals);auto wire=Take(2,Kind::Health);player_wire::Packet p;
            assert(player_wire::Decode(wire.bytes.data(),unsigned(wire.bytes.size()),p));p.kind=Kind::HealthApplied;
            std::swap(p.source,p.target);ingress(p,2);++testNow;}
        else assert(!draining&&playerStorage.terminal.complete);
    }
    assert(deathSeals==1&&lastDeathSeal.kind==FullPlayerDeathSealKind::HostAcknowledged&&lastDeathSeal.remoteLane==1&&
        lastDeathSeal.revision[0]==playerStorage.terminal.finalRevision[0]&&lastDeathSeal.revision[1]==playerStorage.terminal.finalRevision[1]);
    // Client requires the matched host seal plus both native applied lanes.
    playerStorage={};native={};selfId=2;SteamTransport::Get().Init();playerStorage.ready=true;playerStorage.host=1;
    playerStorage.receiver.Begin(1,{72,9});playerStorage.receiver.remote={31,3};playerStorage.receiver.bound=true;
    playerStorage.terminal.started=playerStorage.terminal.active=true;playerStorage.terminal.received[0]=7;playerStorage.terminal.received[1]=8;
    healthNative[1]={};healthNative[0]={};healthNative[1].appliedRevision=7;healthNative[0].appliedRevision=7;healthNative[0].current=700;
    deathSeals=0;auto completedSeal=ack;completedSeal.kind=Kind::HealthDrainComplete;completedSeal.source={31,3};completedSeal.target={72,9};
    completedSeal.revision=7;completedSeal.holdRevision=8;ingress(completedSeal);assert(!deathSeals&&!playerStorage.terminal.complete);
    healthNative[0].appliedRevision=8;ingress(completedSeal);
    assert(playerStorage.terminal.complete&&deathSeals==1&&lastDeathSeal.kind==FullPlayerDeathSealKind::ClientSealed&&
        lastDeathSeal.revision[0]==7&&lastDeathSeal.revision[1]==8&&!lastDeathSeal.remoteLane);
    // Medical receipt is distinct from actual native use/debit completion.
    playerReplay={};playerStorage={};native={};medicalNative={};packets.clear();selfId=1;SteamTransport::Get().Init();
    playerStorage.ready=true;playerStorage.host=1;playerStorage.receiver.Begin(2,{31,3});playerStorage.receiver.remote={72,9};
    playerStorage.receiver.bound=playerStorage.receiver.baselineReceived=true;assert(playerStorage.receiver.MapAge(testNow,0,testNow));
    native.active=native.bound=native.verified=native.baseline=true;native.peerId=2;native.epoch=72;native.generation=3;
    player_wire::Packet dose;dose.kind=Kind::Medical;dose.source={72,9};dose.target={31,3};dose.revision=1;
    dose.medical={1,testNow,700,6,1,0,2};medicalSubmits=0;ingress(dose,2);
    assert(medicalSubmits==1&&medicalAuthority&&medicalNative.pending);NativeAcknowledgments(testNow);
    for(const auto& row:packets)assert(row.bytes[5]!=uint8_t(Kind::MedicalApplied));
    ingress(dose,2);assert(medicalSubmits==1);medicalNative.pending=false;medicalNative.appliedRevision=1;NativeAcknowledgments(testNow+100);
    auto doseAck=Take(2,Kind::MedicalApplied);player_wire::Packet decodedDose;
    assert(player_wire::Decode(doseAck.bytes.data(),unsigned(doseAck.bytes.size()),decodedDose)&&FullPlayerHealSame(decodedDose.medical,dose.medical));
    ingress(dose,2);assert(medicalSubmits==1);
    auto changedDose=dose;--changedDose.medical.beforeCount;ingress(changedDose,2);assert(playerStorage.ready&&medicalSubmits==1); // Valid but conflicting identity cannot reapply.
    // The copy cannot take the next one (held, between baselines): asked for again, and passed over in the end. The link stays.
    auto untaken=dose;untaken.revision=untaken.medical.revision=2;medicalRefuse=true;packets.clear();ingress(untaken,2);
    assert(playerStorage.ready&&medicalSubmits==1&&!medicalPassed&&playerStorage.medicalReceived==2);
    NativeAcknowledgments(testNow+5000);assert(!medicalPassed);medicalRefuse=false;NativeAcknowledgments(testNow+6000);assert(medicalSubmits==2&&!medicalPassed);
    medicalNative.pending=false;medicalNative.appliedRevision=2;auto never=dose;never.revision=never.medical.revision=4;medicalRefuse=true;ingress(never,2);
    native.pairedHeld=true;NativeAcknowledgments(testNow+30000);assert(!medicalPassed);native.pairedHeld=false;
    packets.clear();NativeAcknowledgments(testNow+41000);assert(medicalPassed==1&&playerStorage.ready&&Take(2,Kind::MedicalApplied).bytes.size());medicalRefuse=false;
    // A health-only file must not be sealed as usable native input evidence.
    playerReplay={};playerReplay.recording=true;playerReplay.recorded=1;PlayerChannelRecordStop();
    assert(!playerReplay.recording&&playerReplay.error=="record_native_input_missing");
    playerReplay={};playerReplay.recording=true;playerReplay.recorded=1;playerReplay.recordedStates=1;PlayerChannelRecordStop();
    assert(playerReplay.error=="record_native_equipment_missing");
    playerReplay={};playerReplay.recording=true;playerReplay.error="source_transition_overflow";PlayerChannelRecordStop();
    assert(playerReplay.error=="source_transition_overflow"); // Preserve the original producer failure.
    playerReplay={};playerReplay.recording=true;playerReplay.recorded=2;playerReplay.recordedStates=playerReplay.equipmentRecorded=1;PlayerChannelRecordStop();
    assert(playerReplay.error.empty());
    // World collection may depend only on equipment actually retained after a
    // successful PPR write, not an arbitrary fresh native capture/revision.
    playerReplay={};playerReplay.recording=true;playerReplay.generation=testGeneration;
    FullPlayerEquipmentState captured;captured.revision=17;captured.reserveCount=1;captured.reserves[0]={41,51,2,9};
    assert(!PlayerChannelRecordedEquipmentItem(17,41,9));
    playerReplay.recordedEquipment.push_back(captured);
    assert(PlayerChannelRecordedEquipmentItem(17,41,9));
    assert(!PlayerChannelRecordedEquipmentItem(18,41,9)&&!PlayerChannelRecordedEquipmentItem(17,41,8)&&!PlayerChannelRecordedEquipmentItem(17,42,0));
    captured.revision=18;captured.reserves[0].count=3;playerReplay.recordedEquipment.push_back(captured);
    assert(PlayerChannelRecordedEquipmentItem(17,41,9)&&PlayerChannelRecordedEquipmentItem(18,41,3));
    ++testGeneration;assert(!PlayerChannelRecordedEquipmentItem(17,41,9));--testGeneration;
    playerReplay.recording=false;assert(!PlayerChannelRecordedEquipmentItem(17,41,9));
    // A delayed source transition remains valid at125ms; its coalesced state
    // is already past the independent100ms wire limit. Preserve the ordered
    // transition and health, never write a fresher age or abort the source.
    playerReplay={};playerStorage={};native={};medicalSourcePending=false;hooksInstalled=true;
    healthCaptureAvailable=true;capturedHealth[0]=776;testNow=10000;capturedStateAge=0;
    assert(!std::strcmp(PlayerChannelRecordStartAt(testNow),"recording_native_input"));
    testNow+=125;capturedStateAge=125;capturedTransitionRevision=1;FullPlayerInputTransition delayedTransition;
    delayedTransition.revision=1;assert(FullPlayerCaptureLocalState(delayedTransition.state,testNow));capturedTransitions.push_back(delayedTransition);
    PlayerChannelLocalTick();assert(playerReplay.recording&&playerReplay.error.empty()&&playerReplay.transitionRecorded==1);
    assert(playerReplay.recordedExpiredStates==1&&!playerReplay.recordedStates&&playerReplay.healthValue==776);
    PlayerChannelLocalTick();assert(playerReplay.recordedExpiredStates==1&&playerReplay.transitionRecorded==1);
    testNow+=25;capturedStateAge=0;PlayerChannelLocalTick();assert(playerReplay.recordedStates==1&&playerReplay.error.empty());
    const auto capturedPath=playerReplay.path;assert(!std::strcmp(PlayerChannelRecordStop(),"recording_stopped")&&playerReplay.error.empty());
    std::ifstream recorded(capturedPath,std::ios::binary);std::vector<player_replay::Record> capturedRows;
    assert(player_replay::Read(recorded,capturedRows));bool transitionKept=false;
    for(const auto& row:capturedRows)if(row.packet.kind==Kind::Transition){assert(row.packet.ageMs==125);transitionKept=true;}
    assert(transitionKept);
    playerReplay={};capturedStateAge=capturedTransitionRevision=0;
    assert(!std::strcmp(PlayerChannelRecordStartAt(testNow),"recording_native_input"));
    testNow+=session_timeouts::kOrderedEventMaxAgeMs+1;delayedTransition.state.input.capturedMs=testNow-(session_timeouts::kOrderedEventMaxAgeMs+1);delayedTransition.state.input.sequence=99999;
    capturedTransitions.push_back(delayedTransition);PlayerChannelLocalTick();
    assert(!playerReplay.recording&&playerReplay.error=="record_transition_or_medical_dependency_failed");
    // Actual channel dispatch; native consumers below remain explicit doubles.
    // Recorded client HP cannot own the local NPC host's health, including HP0.
    const auto hostExercise=[&]{
        playerReplay={};playerStorage={};native={};equipmentNative={};medicalNative={};
        healthNative[0]=healthNative[1]={};perceptionNative={};packets.clear();
        Config::Get().mode="off";Config::Get().multiplayerAlpha=Config::Get().lobbyEnabled=false;
        testGeneration=3;testNow=900000;healthCaptureAvailable=terminalNativeLease=perceptionAllowed=true;
        capturedHealth[0]=776;capturedHealth[1]=1000;nativeContextAvailable=true;deathSealAccepted=true;
        nativeContext={0x400000,0x10000,0x20000,0x30000,3,42,7};
        auto& x=playerStorage;x.ready=true;x.host=ReplayHost;x.receiver.Begin(ReplayPeer,{31,3});
        x.receiver.remote={72,1};x.receiver.bound=x.receiver.baselineReceived=x.receiver.clockReady=true;
        x.receiver.clockSource=x.receiver.clockLocal=testNow;
        native.active=native.bound=native.baseline=true;native.verified=1;native.actorId=42;
        native.peerId=ReplayPeer;native.epoch=72;native.generation=3;
        equipmentNative.peer=ReplayPeer;equipmentNative.epoch=72;equipmentNative.generation=3;
        equipmentNative.revision=equipmentNative.appliedRevision=1;
        auto& r=playerReplay;r.playing=r.settled=r.baselineReady=r.perceptionRequested=true;
        r.generation=3;r.started=testNow;r.nativeLocal=x.receiver.local;r.nativeRemote=x.receiver.remote;
        r.nativeOwner=nativeContext;r.nativeEquipmentBaseline=1;
        r.rows={{1000,recordedState}};
    };
    hostExercise();PlayerChannelLocalTick();
    assert(playerReplay.perceptionStarted&&playerReplay.hostHealthValid&&playerReplay.hostHealth[1]==1000);
    assert(perceptionNative.active&&perceptionNative.authority==ReplayHost&&!PlayerChannelAdmissionRead().ready);
    const auto healthBefore=healthReceipts;auto sourceHp=hp;sourceHp.health=0;
    Inject(sourceHp,testNow,false);assert(playerReplay.ignoredSourceHealth==1&&healthReceipts==healthBefore);
    sourceHp.source=playerStorage.receiver.remote;sourceHp.target=playerStorage.receiver.local;
    const auto rejectedBefore=playerStorage.rejected;ingress(sourceHp,ReplayPeer);
    assert(playerStorage.rejected==rejectedBefore+1&&healthReceipts==healthBefore&&!healthNative[1].active);
    capturedHealth[1]=840;assert(CaptureReplayHostHealth()&&playerReplay.hostRevision[1]==2&&playerReplay.hostHealth[1]==840);
    const auto hostOwner=nativeContext;++nativeContext.id;assert(!ReplayHostCurrent());nativeContext=hostOwner;
    healthNative[1].active=true;assert(!CaptureReplayHostHealth());healthNative[1]={};
    Config::Get().mode="host";assert(!ReplayHostCurrent());Config::Get().mode="off";
    auto useMedical=dose;useMedical.source=playerStorage.receiver.remote;useMedical.target=playerStorage.receiver.local;
    useMedical.revision=useMedical.medical.revision=1;useMedical.medical.sourceMs=testNow;
    useMedical.medical.afterTransitionRevision=0;useMedical.ageMs=0;medicalAuthority=false;
    ingress(useMedical,ReplayPeer);assert(medicalAuthority);
    // A native host HP0 has its own local seal, never a fabricated peer ACK.
    hostExercise();assert(CaptureReplayHostHealth());capturedHealth[1]=0;
    native.active=false;native.restartRequired=true;std::strcpy(native.reason,"player_death_restart_required");
    const auto sealsBefore=deathSeals;PlayerChannelLocalTick();
    assert(playerReplay.finished&&playerReplay.error.empty()&&playerReplay.hostHealthTerminal&&!playerReplay.playing);
    assert(deathSeals==sealsBefore+1&&lastDeathSeal.kind==FullPlayerDeathSealKind::OfflineHostCaptured&&
        lastDeathSeal.remoteLane==1&&lastDeathSeal.revision[0]==1&&lastDeathSeal.revision[1]==2);
    hostExercise();native.active=false;native.restartRequired=true;std::strcpy(native.reason,"native_actor_replaced_restart_required");
    PlayerChannelLocalTick();assert(!playerReplay.finished&&playerReplay.error=="host_npc_terminal_identity_or_outcome_failed");
    std::puts("player production channel: native ingress, authority, host NPC outcomes and retirement PASS (native boundary doubled)");
}
