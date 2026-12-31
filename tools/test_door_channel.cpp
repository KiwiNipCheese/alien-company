// Exercise the actual channel code with isolated endpoint storage and a fake
// transport/native boundary. Native behavior is separately tested in the game.
#include <windows.h>
DWORD TestDoorTick();
#define GetTickCount TestDoorTick
#include "../src/net/door_channel.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <vector>
#include <algorithm>
#include <sstream>
namespace {
struct Packet {uint64_t from,to;std::vector<uint8_t> bytes;};
std::vector<Packet> packets;uint64_t testSelf=0;uint32_t testGeneration=0,testFlags=0x40;
uint32_t testOtherFlags=0x40;bool multiDoor=false;
uint32_t testEntity=0x123400,testAllocation=0x234500;bool loadEnabled=false;
uint32_t clockMs=100;bool interactionEnabled=false,partnerFree=true;unsigned peerNativeCalls=0;uint64_t peerTransaction=0;uint32_t peerAge=0;bool peerReadback=false;
uint32_t interactionWindow=250; // the requester's movement lease (PlayerChannelInteractionWindowMs)
const char* peerResult="queued"; // the host's native open of a friend's request ("outside_distance_limit": its copy is not there yet)
bool retryEligible=true;unsigned retryEligibleCalls=0;
bool streamPlayer=false,terminalLease=false,referenceIdle=true;uintptr_t streamBody=0xabcdef;uint32_t streamActor=19,streamSource=100;
aimp::PlayerChannelReplayStatus streamPlayerStatus;
aimp::FullPlayerRemoteSnapshot streamNative;
aimp::tech_comms_scope::Digest archiveHash=aimp::tech_comms_scope::Manifest;
bool executableMatches=true;
unsigned nativeCalls=0;
bool available=true,completeImmediately=true;const char* nativeResult="queued";
bool animate=false; // an open/close starts the door's animation (0x10000/0x20000) instead of settling it
const char* nativeStatus="queued_open";unsigned cancels=0;
struct Endpoint {aimp::ChannelStorage state;uint64_t id;uint32_t gen,flags=0x40,otherFlags=0x40;uint64_t worldLease=0;uint32_t worldGeneration=0;};
void Use(Endpoint& e){aimp::storage=e.state;aimp::worldApplyLease.store(e.worldLease);aimp::worldApplyGeneration.store(e.worldGeneration);testSelf=e.id;testGeneration=e.gen;testFlags=e.flags;testOtherFlags=e.otherFlags;aimp::SteamTransport::Get().Init();}
void Save(Endpoint& e){e.state=aimp::storage;e.worldLease=aimp::worldApplyLease.load();e.worldGeneration=aimp::worldApplyGeneration.load();e.flags=testFlags;e.otherFlags=testOtherFlags;}
void Arm(Endpoint& e){Use(e);aimp::DoorChannelReset();aimp::ArmVerifiedScope();Save(e);}
void Tick(Endpoint& e){Use(e);uint64_t allowed[]={e.id==1?2ull:1ull};aimp::nextPoll=0;aimp::DoorChannelTick(1,allowed,1);Save(e);}
void Deliver(Endpoint& e,const Packet& p){assert(p.to==e.id);Use(e);assert(aimp::DoorChannelReceive(p.from,p.bytes.data(),unsigned(p.bytes.size())));Save(e);}
Packet Take(uint64_t to,uint32_t magic){for(auto it=packets.begin();it!=packets.end();++it)if(it->to==to&&aimp::door_wire::Get(it->bytes.data(),4)==magic){auto p=*it;packets.erase(it);return p;}assert(false);return {};}
}
DWORD TestDoorTick(){return clockMs;}
namespace aimp::level_scope {
bool MatchesInstalled(const std::string&){return tech_comms_scope::Verify([](const char* path,Digest& out){
    out=!strcmp(path,"AI.exe")?RetailExecutable:archiveHash;
    if(!strcmp(path,"AI.exe")&&!executableMatches)out[0]^=1;
    return true;
});}
}
namespace aimp {
Config& Config::Get(){static Config cfg;return cfg;}
LoadChannelSnapshot LoadChannelRead(){LoadChannelSnapshot s;s.enabled=loadEnabled||interactionEnabled;
    if(interactionEnabled){s.gameplayReady=true;s.host=1;s.hostNonce=101;s.clientNonce=202;s.sequence=3;s.generation=testGeneration;}return s;}
PlayerChannelAdmissionSnapshot PlayerChannelAdmissionRead(){PlayerChannelAdmissionSnapshot s;
    if(interactionEnabled){s.ready=s.bound=true;s.physical=partnerFree;s.generation=testGeneration;s.peerGeneration=testSelf==1?7:3;s.localEpoch=testSelf==1?111:222;s.peerEpoch=testSelf==1?222:111;}
    if(streamPlayer){s.peer=PlayerReplayPeer;s.bound=s.physical=true;s.generation=testGeneration;s.peerGeneration=1;s.localEpoch=51;s.peerEpoch=52;s.failed=streamNative.restartRequired;}return s;}
PlayerChannelReplayStatus PlayerChannelReplayRead(){return streamPlayerStatus;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return streamNative;}
bool FullPlayerCopyContext(FullPlayerNativeContext& c,bool){if(!streamPlayer)return false;c.body=streamBody;c.id=streamActor;c.generation=testGeneration;return true;}
bool NativePlayerHealthTerminalDrainActive(){return terminalLease;}
CheckpointSnapshot CheckpointRead(){CheckpointSnapshot c;c.valid=true;c.currentSlot=1;return c;}
uint32_t PlayerChannelInteractionWindowMs(){return interactionWindow;}
bool PlayerChannelAdmitInteraction(uint64_t peer,uint64_t sourceEpoch,uint32_t sourceMs,uint16_t declaredAge,uint32_t now,uint32_t* admittedAgeMs,uint32_t windowMs){
    if(!windowMs)windowMs=interactionWindow;
    peerAge=(std::max)(uint32_t(declaredAge),now-sourceMs);if(admittedAgeMs)*admittedAgeMs=peerAge;
    return interactionEnabled&&peer==2&&sourceEpoch==222&&peerAge<=windowMs;
}
const char* DoorApplyPeerRequest(uint32_t gen,uint64_t peer,uint64_t playerEpoch,uint64_t lease,uint64_t transaction,
    const entity_path::Path& path,bool close,uint32_t entity,uint32_t allocation,uint32_t flags,uint32_t sourceDeadline,bool force){
    assert(!force);
    assert(gen==testGeneration&&peer==2&&playerEpoch==222&&!close&&entity==testEntity&&allocation==testAllocation&&flags==testFlags);
    assert(DoorChannelPeerRequestActive(lease,gen)&&sourceDeadline==clockMs+interactionWindow-peerAge&&door_wire::SamePath(path,Target()));
    ++peerNativeCalls;peerTransaction=transaction;return peerResult;
}
// Client retry (net/door_retry.h): the friend at the door, the client's door shut.
bool DoorRetryEligible(uint32_t gen,const entity_path::Path& path,uint32_t* flags,float* distance){
    ++retryEligibleCalls;if(flags)*flags=testFlags;if(distance)*distance=retryEligible?1.3f:5.0f;assert(gen==testGeneration&&door_wire::SamePath(path,Target()));return retryEligible&&(testFlags&0x60)==0x40;
}
bool DoorCancelRequest(uint64_t){return true;}
bool ownInWay=false;bool DoorOwnPlayerInWay(uint32_t,const entity_path::Path& path){return ownInWay&&door_wire::SamePath(path,Target());}
float DoorDistanceTo(uint32_t entity,const float* point){assert(entity==testEntity);return point[0]<0?-1:point[0];}   // the friend's own place: x metres from the door
SteamTransport& SteamTransport::Get(){static SteamTransport t;return t;}
bool SteamTransport::Init(){m_selfId=testSelf;return true;}
void SteamTransport::AddPeer(uint64_t id){m_peers.push_back(id);}
void SteamTransport::Shutdown(){m_peers.clear();m_selfId=0;}
bool SteamTransport::Send(uint64_t to,const void* bytes,uint32_t size,P2PSend){const auto p=static_cast<const uint8_t*>(bytes);packets.push_back({testSelf,to,{p,p+size}});return true;}
void LogWrite(const char*,const char*,...){}
std::string ModuleDir(){return "";}
uint32_t CharacterSpawnGeneration(){return testGeneration;}
bool DoorPathFlags(const entity_path::Path& path,uint32_t& flags){
    if(door_wire::SamePath(path,Target())){flags=testFlags;return available;}
    if(multiDoor&&door_wire::SamePath(path,door_catalog::Paths()[0])){flags=testOtherFlags;return available;}
    return false;
}
bool DoorPathRead(const entity_path::Path& path,DoorPathSnapshot& out){
    uint32_t flags=0;out={};if(!DoorPathFlags(path,flags))return false;
    out={testGeneration,testEntity,testAllocation,flags};return true;
}
unsigned DoorObservedCount(uint32_t){return available?(multiDoor?2:1):0;}
bool DoorCancelPending(){++cancels;return true;}
void DoorRetireUseSources(){}
bool DoorNativeReferencesFailed(){return false;}
bool DoorNativeReferencesIdle(){return referenceIdle;}
const char* DoorApplyOperation(uint32_t gen,const entity_path::Path& path,DoorOperation operation,uint32_t expectedEntity,uint32_t expectedAllocation){
    assert(gen==testGeneration);uint32_t* flags=nullptr;
    if(expectedEntity||expectedAllocation){assert(expectedEntity==testEntity&&expectedAllocation==testAllocation);
        assert(operation!=DoorOperation::Lock&&operation!=DoorOperation::Unlock);}
    if(door_wire::SamePath(path,Target()))flags=&testFlags;
    else if(multiDoor&&door_wire::SamePath(path,door_catalog::Paths()[0]))flags=&testOtherFlags;
    assert(flags);++nativeCalls;
    if(completeImmediately&&!strcmp(nativeResult,"queued")){
        assert(DoorOperationNeeded(operation,*flags));
        if(operation==DoorOperation::Open)*flags=(*flags&~0x60)|(animate?0x10000:0x20);
        if(operation==DoorOperation::Close)*flags=(*flags&~0x60)|(animate?0x20000:0x40);
        if(operation==DoorOperation::Lock)*flags|=0x200;
        if(operation==DoorOperation::Unlock)*flags&=~0x200;
    }return nativeResult;
}
const char* DoorApplyAuthoritativeOperation(uint32_t gen,uint64_t lease,const entity_path::Path& path,DoorOperation operation,uint32_t entity,uint32_t allocation){
    assert(DoorChannelWorldApplyActive(lease,gen)&&entity==testEntity&&allocation==testAllocation);
    return DoorApplyOperation(gen,path,operation,0,0);
}
DoorOpenSnapshot DoorOpenRead(uint32_t){DoorOpenSnapshot s;s.state=nativeStatus;
    if(testSelf==1&&peerTransaction){s.transaction=peerTransaction;s.state=peerReadback?"native_open_requested":"queued_for_trigger_phase";s.result=peerReadback?1:0;}return s;}
}
void FaultCases(){
    using namespace aimp;
    // Each scenario starts from a real production handshake with fresh epochs.
    for(unsigned scenario=0;scenario<12;++scenario){
        clockMs=100;packets.clear();available=true;completeImmediately=true;nativeResult="queued";nativeStatus="queued_open";nativeCalls=cancels=0;
        Endpoint host{{},1,3},client{{},2,7};Arm(host);Arm(client);Tick(host);Tick(client);
        Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));
        Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);
        host.flags=0x20;Tick(host);auto open=Take(2,0x31524F44);
        if(scenario==0){ // Missing streamed object is never dereferenced/applied.
            Deliver(client,open);available=false;Tick(client);assert(client.state.consumer.Pending()&&nativeCalls==0);
            available=true;Tick(client);Tick(client);assert(nativeCalls==1&&client.flags==0x20);
        }else if(scenario==1){
            client.flags=0x240;Deliver(client,open);Tick(client);assert(client.state.consumer.Pending()&&nativeCalls==1&&client.flags==0x40);
            Tick(client);Tick(client);assert(nativeCalls==2&&client.flags==0x20&&!client.state.consumer.Pending());
        }else if(scenario==2){ // An existing animation must settle before dispatch.
            client.flags=0x20000;Deliver(client,open);Tick(client);assert(client.state.consumer.Pending()&&nativeCalls==0);
            client.flags=0x40;Tick(client);Tick(client);assert(nativeCalls==1&&client.flags==0x20);
        }else if(scenario==3){ // Busy/refused attempts preserve desired revision with a bounded backoff.
            nativeResult="open_already_pending";Deliver(client,open);Tick(client);assert(client.state.consumer.Pending());
            nativeResult="too_far";clockMs+=door_apply::Consumer::RetryMs;Tick(client);assert(client.state.consumer.Pending());
            auto calls=nativeCalls;Tick(client);assert(nativeCalls==calls);
            nativeResult="queued";clockMs+=door_apply::Consumer::RetryMs;Deliver(client,open);Tick(client);Tick(client);
            assert(nativeCalls==calls+1&&client.flags==0x20);
        }else if(scenario==4){
            Deliver(client,open);clockMs+=door_apply::Consumer::WindowMs;Tick(client);assert(!client.state.consumer.Pending()&&nativeCalls==0);
            // Fresh host retransmission recovers the same received-but-unapplied revision.
            Deliver(client,open);Tick(client);Tick(client);assert(nativeCalls==1&&client.flags==0x20);
            Deliver(client,open);Tick(client);assert(nativeCalls==1);
        }else if(scenario==5){ // Queued request does not imply successful native completion.
            completeImmediately=false;Deliver(client,open);Tick(client);Tick(client);assert(nativeCalls==1&&client.state.consumer.Pending());
            nativeStatus="outside_distance_limit";Tick(client);assert(client.state.consumer.Pending()&&client.flags==0x40&&cancels==1);
            completeImmediately=true;clockMs+=door_apply::Consumer::RetryMs;Deliver(client,open);Tick(client);Tick(client);
            assert(nativeCalls==2&&client.flags==0x20&&!client.state.consumer.Pending());
        }else if(scenario==6){ // New desired state cancels an older queued application.
            completeImmediately=false;Deliver(client,open);Tick(client);assert(nativeCalls==1);
            host.flags=0x40;Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);
            assert(cancels==1&&!client.state.consumer.Pending()&&client.flags==0x40);
        }else if(scenario==7){
            Deliver(client,open);Use(client);DoorChannelTick(99,nullptr,0);Save(client);
            assert(!client.state.consumer.Pending()&&!client.state.stats.host&&nativeCalls==0);
        }else if(scenario==8){
            open.from=99;Deliver(client,open);Tick(client);assert(!client.state.consumer.Pending()&&nativeCalls==0);
        }else if(scenario==9){
            open.bytes[32]^=1;Deliver(client,open);Tick(client);assert(!client.state.consumer.Pending()&&nativeCalls==0);
        }else if(scenario==10){ // Every truncated state frame must be inert.
            for(size_t n=4;n<open.bytes.size();++n){auto shortFrame=open;shortFrame.bytes.resize(n);Deliver(client,shortFrame);}
            Tick(client);assert(!client.state.consumer.Pending()&&nativeCalls==0);
        }else{
            completeImmediately=false;Deliver(client,open);Tick(client);client.gen++;Tick(client);
            assert(!client.state.stats.enabled&&!client.state.consumer.Pending()&&cancels==1);
        }
    }
    std::puts("door channel: 12 fault/lifecycle scenarios PASS (missing, locked, animation, busy/refusal, expiry, async failure, supersession, authority, sender, manifest, truncation, reload)");
}
void MultipleDoors(){
    using namespace aimp;
    clockMs=100;packets.clear();multiDoor=true;available=true;completeImmediately=true;
    nativeResult="queued";nativeStatus="queued_open";nativeCalls=cancels=0;
    Endpoint host{{},1,3},client{{},2,7};host.flags=0x220;host.otherFlags=0x240;
    client.flags=0x240;client.otherFlags=0x20;
    Arm(host);Arm(client);Tick(host);Tick(client);
    Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));
    assert(!DoorChannelAllowsNativeRequest(client.gen));
    assert(DoorChannelAllowsNativeRequest(client.gen+1));
    Tick(host);auto first=Take(2,0x31524F44),second=Take(2,0x31524F44);
    Deliver(client,first);Deliver(client,second);
    assert(client.state.consumer.PendingCount()==2);
    for(unsigned i=0;i<16&&client.state.consumer.Pending();++i)Tick(client);
    assert(client.flags==0x220&&client.otherFlags==0x240&&nativeCalls==5);
    assert(client.state.stats.applied==2);
    Deliver(client,first);Deliver(client,second);Tick(client);assert(nativeCalls==5);
    // A generic native/script auto-close can bypass request handlers. Fresh
    // host state detects actual drift; unchanged duplicates remain inert.
    client.flags=0x240;Deliver(client,second);Deliver(client,first);
    for(unsigned i=0;i<6;++i)Tick(client);
    assert(client.flags==0x220&&nativeCalls==8);
    // A validly encoded but unlisted path is not an engine object capability.
    door_wire::State state;assert(door_wire::Decode(first.bytes.data(),first.bytes.size(),state));
    state.path.ids[state.path.count-1]^=1;
    uint8_t bytes[door_wire::MaxBytes];const auto size=door_wire::Encode(state,bytes,sizeof(bytes));
    auto forged=first;forged.bytes.assign(bytes,bytes+size);const auto rejected=client.state.stats.rejected;
    Deliver(client,forged);assert(client.state.stats.rejected==rejected+1);
    // Host retransmission after bounded refusal eventually rearms the same revision.
    host.flags=0x20;Tick(host);auto unlock=Take(2,0x31524F44);Deliver(client,unlock);
    nativeResult="too_far";Tick(client);clockMs+=door_apply::Consumer::WindowMs;Tick(client);
    assert(!client.state.consumer.Pending()&&client.flags==0x220);
    Tick(host);Deliver(client,Take(2,0x31524F44));Deliver(client,Take(2,0x31524F44));
    nativeResult="queued";Tick(client);Tick(client);assert(client.flags==0x20&&!client.state.consumer.Pending());
    Use(client);DoorChannelReset();assert(DoorChannelAllowsNativeRequest(client.gen));
    multiDoor=false;packets.clear();
    std::puts("door channel: simultaneous authored doors, native operation ordering, lock readback, manifest rejection, refresh recovery and request authority PASS");
}
// A door still animating after its native request ran must not hold the one native slot: the
// next door's host change is dispatched in the next tick (TECH_HUB package doors animate ~6.2 s;
// door 26 followed 5-6 s late behind one).
void AnimatingDoors(){
    using namespace aimp;
    clockMs=100;packets.clear();multiDoor=true;available=true;completeImmediately=true;animate=false;
    nativeResult="queued";nativeStatus="native_open_requested";nativeCalls=cancels=0;
    Endpoint host{{},1,3},client{{},2,7};
    Arm(host);Arm(client);Tick(host);Tick(client);
    Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));
    Tick(host);Deliver(client,Take(2,0x31524F44));Deliver(client,Take(2,0x31524F44));
    for(unsigned i=0;i<4;++i)Tick(client);
    assert(!client.state.consumer.Pending()&&nativeCalls==0&&client.state.stats.applied==2);
    animate=true;host.flags=host.otherFlags=0x20;clockMs+=100;Tick(host);
    Deliver(client,Take(2,0x31524F44));Deliver(client,Take(2,0x31524F44));
    Tick(client);assert(nativeCalls==1);
    const bool firstOther=(client.otherFlags&0x10000)!=0;assert(firstOther!=((client.flags&0x10000)!=0));
    // The first door animates; its request has run (not queued): the second is dispatched now.
    clockMs+=33;Tick(client);
    assert(nativeCalls==2&&(client.flags&0x10000)&&(client.otherFlags&0x10000)&&client.state.consumer.Released()==1);
    // Moving doors are never resubmitted; each settles into its own readback.
    for(unsigned i=0;i<4;++i){clockMs+=33;Tick(client);}assert(nativeCalls==2&&client.state.consumer.PendingCount()==2);
    client.flags=client.otherFlags=0x20;
    for(unsigned i=0;i<4;++i){clockMs+=33;Tick(client);}
    assert(nativeCalls==2&&!client.state.consumer.Pending()&&client.state.stats.applied==4);
    // Still queued for the trigger phase: the slot is held (one native request at a time).
    host.flags=host.otherFlags=0x40;clockMs+=100;Tick(host);
    Deliver(client,Take(2,0x31524F44));Deliver(client,Take(2,0x31524F44));
    nativeStatus="queued_for_trigger_phase";Tick(client);assert(nativeCalls==1+2);
    clockMs+=33;Tick(client);assert(nativeCalls==3);
    // (released: both opens, then the first close)
    nativeStatus="native_close_requested";clockMs+=33;Tick(client);assert(nativeCalls==4&&client.state.consumer.Released()==3);
    client.flags=client.otherFlags=0x40;for(unsigned i=0;i<4;++i){clockMs+=33;Tick(client);}
    assert(nativeCalls==4&&!client.state.consumer.Pending());
    animate=false;Use(client);DoorChannelReset();multiDoor=false;packets.clear();nativeStatus="queued_open";
    std::puts("door channel: an animating door releases the native slot once its request ran; the next door follows in one tick PASS");
}
void LocalReplay(){
    using namespace aimp;
    auto prepare=[](){
        DoorChannelReset();SteamTransport::Get().Shutdown();Config::Get().mode="off";Config::Get().lobbyEnabled=Config::Get().multiplayerAlpha=false;
        testSelf=0;testGeneration=7;testFlags=0x40;testEntity=0x123400;testAllocation=0x234500;clockMs=100;
        available=completeImmediately=executableMatches=true;multiDoor=loadEnabled=false;nativeResult="queued";nativeStatus="idle";
        archiveHash=tech_comms_scope::Manifest;nativeCalls=cancels=0;packets.clear();SteamTransport::Get().Init();
    };
    prepare();
    // A network-off runtime has no Steam self id. The real Receive handshake
    // still establishes a nonzero authority/epoch before accepting state.
    assert(!strcmp(DoorChannelReplayStart(),"started"));
    assert(stats.host==ReplayAuthority&&remoteEpoch.Valid()&&!challenge&&consumer.ReceivedRevision()==1);
    assert(!DoorChannelAllowsNativeRequest(testGeneration)&&packets.empty());
    assert(!strcmp(DoorChannelReplayStart(),"already_running"));
    const auto received=stats.received,rejected=stats.rejected;
    door_wire::State impostor;impostor.epoch=remoteEpoch;impostor.path=Target();impostor.revision=99;impostor.open=true;
    uint8_t wire[door_wire::MaxBytes];const auto n=door_wire::Encode(impostor,wire,sizeof(wire));
    assert(DoorChannelReceive(ReplayAuthority,wire,unsigned(n))&&stats.received==received&&stats.rejected==rejected+1);
    DoorChannelLocalTick();DoorChannelLocalTick();assert(stats.replayOppositeObserved&&testFlags==0x20&&nativeCalls==1);
    clockMs+=1000;DoorChannelLocalTick();assert(!strcmp(stats.replayState,"restoring_original"));
    DoorChannelLocalTick();DoorChannelLocalTick();
    auto report=DoorChannelRead();assert(!report.replayActive&&report.replayRestored&&report.replayOppositeObserved&&nativeCalls==2&&testFlags==0x40);
    assert(!strcmp(report.replayState,"complete_restored")&&DoorChannelAllowsNativeRequest(testGeneration)&&packets.empty());
    // Opposite direction: the original open aperture is restored as open.
    prepare();testFlags=0x20;assert(!strcmp(DoorChannelReplayStart(),"started"));
    DoorChannelLocalTick();DoorChannelLocalTick();assert(stats.replayOppositeObserved&&testFlags==0x40);
    assert(!strcmp(DoorChannelReplayStop(),"restoring_original"));DoorChannelLocalTick();DoorChannelLocalTick();
    assert(stats.replayRestored&&testFlags==0x20&&nativeCalls==2&&packets.empty());
    // Stop during a queued native request supersedes it with the original
    // revision and waits for cancellation/readback, not merely packet receipt.
    prepare();completeImmediately=false;nativeStatus="idle";assert(!strcmp(DoorChannelReplayStart(),"started"));
    nativeStatus="queued_open";DoorChannelLocalTick();const auto oldCancels=cancels;
    assert(!strcmp(DoorChannelReplayStop(),"restoring_original")&&cancels==oldCancels);
    DoorChannelLocalTick();assert(cancels>oldCancels&&stats.replayRestored&&!stats.replayOppositeObserved&&!replay.active&&nativeCalls==1);
    assert(!strcmp(stats.replayState,"restored_without_opposite"));
    // A refused opposite operation still performs the original-state readback.
    prepare();nativeResult="too_far";assert(!strcmp(DoorChannelReplayStart(),"started"));DoorChannelLocalTick();
    clockMs+=ReplayOppositeWindowMs;DoorChannelLocalTick();
    assert(!replay.active&&stats.replayRestored&&!stats.replayOppositeObserved&&testFlags==0x40&&packets.empty());
    // Refusal while restoring has an honest finite failure, never success.
    prepare();assert(!strcmp(DoorChannelReplayStart(),"started"));DoorChannelLocalTick();DoorChannelLocalTick();
    nativeResult="too_far";DoorChannelReplayStop();DoorChannelLocalTick();clockMs+=ReplayWindowMs;DoorChannelLocalTick();
    assert(!replay.active&&!stats.replayRestored&&stats.replayOppositeObserved&&testFlags==0x20);
    assert(!strcmp(stats.replayState,"deadline_restore_unconfirmed"));
    for(unsigned scenario=0;scenario<6;++scenario){
        prepare();assert(!strcmp(DoorChannelReplayStart(),"started"));DoorChannelLocalTick();DoorChannelLocalTick();
        const auto calls=nativeCalls;
        if(scenario==0)++testGeneration;
        if(scenario==1)++testEntity;
        if(scenario==2)++testAllocation;
        if(scenario==3)testFlags|=0x200;
        if(scenario==4)Config::Get().mode="host";
        if(scenario==5)SteamTransport::Get().AddPeer(123);
        DoorChannelLocalTick();assert(!replay.active&&!stats.replayRestored&&nativeCalls==calls&&packets.empty());
    }
    // Admission refusals leave the door unmodified and never arm authority.
    for(unsigned scenario=0;scenario<9;++scenario){
        prepare();
        if(scenario==0)testFlags|=0x200;
        if(scenario==1)testFlags=0x10000;
        if(scenario==2)testFlags=0x60;
        if(scenario==3)available=false;
        if(scenario==4)loadEnabled=true;
        if(scenario==5)Config::Get().multiplayerAlpha=true;
        if(scenario==6)Config::Get().lobbyEnabled=true;
        if(scenario==7)nativeStatus="queued_open";
        if(scenario==8)executableMatches=false;
        assert(strcmp(DoorChannelReplayStart(),"started")&&!replay.active&&!nativeCalls&&packets.empty());
    }
    prepare();assert(!strcmp(DoorChannelReplayStart(),"started"));DoorChannelTick(1,nullptr,0);
    assert(!replay.active&&!strcmp(stats.replayState,"aborted_network_tick")&&!nativeCalls&&packets.empty());
    prepare();assert(!strcmp(DoorChannelReplayStart(),"started"));DoorChannelReset();DoorChannelLocalTick();
    assert(!replay.active&&!strcmp(stats.replayState,"aborted_channel_reset")&&!nativeCalls&&packets.empty());
    std::puts("door local replay: production admission/consumer, zero-Steam-id, bidirectional readback/restore, stop, finite refusal, locked/replaced/reload/offline guards PASS (native boundary simulated)");
}
void ClientUseRequests(){
    using namespace aimp;
    for(unsigned scenario=0;scenario<8;++scenario){
        clockMs=100;packets.clear();available=completeImmediately=true;multiDoor=false;interactionEnabled=true;
        nativeResult="queued";nativeStatus="queued_open";peerNativeCalls=0;peerTransaction=0;peerReadback=false;
        // 6-7: the requester runs at 5 fps; its movement lease (frame_window::Lease) is 500 ms.
        interactionWindow=scenario>=6?500:250;
        Endpoint host{{},1,3},client{{},2,7};Arm(host);Arm(client);Tick(host);Tick(client);
        Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);
        Use(client);assert(DoorChannelCaptureRequest(7,Target(),false,clockMs));Save(client);Tick(client);
        auto request=Take(1,door_request::Magic);
        if(scenario==1)request.bytes[48]^=1; // Wrong committed load nonce.
        if(scenario==2)clockMs+=251; // Declared age cannot hide transport age.
        if(scenario==3)host.flags|=0x200; // Unlock is never granted for a request.
        if(scenario==6)clockMs+=400; // A frame-old request from a slow peer is admitted inside its lease,
        if(scenario==7)clockMs+=501; // never past it.
        Deliver(host,request);
        if((scenario>=1&&scenario<=3)||scenario==7){assert(!peerNativeCalls);continue;}
        assert(peerNativeCalls==1&&host.state.stats.requestPending);
        Deliver(host,request);assert(peerNativeCalls==1); // Retained intent never repeats native open.
        Tick(host);assert(host.state.stats.requestPending&&!host.state.stats.requestsApplied); // Native queue alone is not completion.
        if(scenario==4){++testEntity;Tick(host);assert(!host.state.stats.requestPending&&!host.state.stats.requestsApplied);--testEntity;continue;}
        if(scenario==5){clockMs+=5000;Tick(host);assert(!host.state.stats.requestPending&&!host.state.stats.requestsApplied);continue;}
        peerReadback=true;host.flags=0x20;Tick(host);assert(host.state.stats.requestsApplied==1);
        Deliver(client,Take(2,door_request::Magic));assert(client.state.stats.requestPending&&!client.state.stats.requestsApplied);
        Deliver(client,Take(2,0x31524F44));Tick(client);Tick(client);
        assert(client.flags==0x20&&client.state.stats.requestsApplied==1&&!client.state.stats.requestPending);
    }
    interactionWindow=250;interactionEnabled=false;DoorChannelReset();DoorChannelBootstrapBegin(77,true);
    assert(!DoorChannelAllowsNativeRequest(77)&&DoorChannelAllowsNativeRequest(78));DoorChannelReset();
    assert(!DoorChannelAllowsNativeRequest(77));DoorChannelBootstrapClear();assert(DoorChannelAllowsNativeRequest(77));
    packets.clear();std::puts("door client use: load/player admission, deduplication, stale/locked/replaced/timeout refusal and both native readbacks PASS (boundaries simulated)");
}
// Every request of the friend is served or answered with the reason; what only the copy cannot back opens by the friend's own place.
void HeldRequests(){
    using namespace aimp;using door_request::Reason;
    for(unsigned scenario=0;scenario<7;++scenario){
        clockMs=100;packets.clear();available=completeImmediately=true;multiDoor=false;interactionEnabled=true;interactionWindow=250;
        nativeResult="queued";nativeStatus="queued_open";nativeCalls=peerNativeCalls=0;peerTransaction=0;peerReadback=false;peerResult="queued";streamNative={};
        Endpoint host{{},1,3},client{{},2,7};Arm(host);Arm(client);Tick(host);Tick(client);
        Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);packets.clear();
        assert(!host.state.stats.requestsWaited);
        Use(client);assert(!DoorChannelHostWantsOpen(7,unsigned(door_catalog::Index(Target()))));
        assert(DoorChannelCaptureRequest(7,Target(),false,clockMs));Save(client);Tick(client);const auto request=Take(1,door_request::Magic);
        auto stands=[&](float metres){streamNative.bound=true;streamNative.peerId=2;streamNative.generation=3;streamNative.pairedHeld=true;streamNative.target[0]=metres;};
        auto answer=[&]{door_request::Packet p;const auto raw=Take(2,door_request::Magic);assert(door_request::Decode(raw.bytes.data(),unsigned(raw.bytes.size()),p));Deliver(client,raw);return p;};
        if(scenario==0||scenario==1){            // a latency peak or a held copy: 400 ms late
            stands(scenario?9.0f:1.8f);clockMs+=400;Deliver(host,request);
            assert(!peerNativeCalls&&nativeCalls==(scenario?0u:1u)&&!host.state.stats.requestsDenied);
            if(!scenario){assert(host.flags==0x20&&host.state.stats.requestsByPosition==1);
                Tick(host);assert(answer().result==door_request::Result::Applied&&host.state.stats.requestsApplied==1);}
            else{assert(!nativeCalls);clockMs+=RequestHoldMs;Tick(host);const auto p=answer();   // not at the door: told so, in time
                assert(p.result==door_request::Result::Denied&&p.reason==Reason::CopyBusy&&!client.state.stats.requestPending&&!nativeCalls);}
        }else if(scenario==2){                   // locked by the story: answered at once
            host.flags=0x240;Deliver(host,request);Tick(host);const auto p=answer();
            assert(p.result==door_request::Result::Denied&&p.reason==Reason::Locked&&!strcmp(client.state.stats.lastReason,door_request::ReasonName(Reason::Locked)));
        }else if(scenario==3){                   // it is just closing: opened when it is shut
            host.flags=0x20000;Deliver(host,request);assert(!peerNativeCalls&&!host.state.stats.requestsDenied);
            clockMs+=200;host.flags=0x40;Tick(host);assert(peerNativeCalls==1);
        }else if(scenario==4){                   // open already
            host.flags=0x220;Deliver(host,request);Tick(host);
            while(!packets.empty()){const auto p=packets.front();packets.erase(packets.begin());Deliver(client,p);}
            assert(!strcmp(client.state.stats.lastReason,door_request::ReasonName(Reason::AlreadyOpen)));
            Use(client);assert(DoorChannelHostWantsOpen(7,unsigned(door_catalog::Index(Target())))&&!DoorChannelHostWantsOpen(8,unsigned(door_catalog::Index(Target()))));
            DoorChannelReset();assert(!DoorChannelHostWantsOpen(7,unsigned(door_catalog::Index(Target()))));Save(client);
        }else{                                   // the native look at the copy says too far; the friend itself stands there (5) or not (6)
            stands(scenario==5?1.0f:20.0f);peerResult="outside_distance_limit";Deliver(host,request);
            assert(peerNativeCalls==1&&nativeCalls==(scenario==5?1u:0u)&&host.state.stats.requestsByPosition==(scenario==5?1u:0u));
            if(scenario==6){Tick(host);assert(answer().reason==Reason::TooFar);}
        }
        Use(client);DoorChannelReset();Use(host);DoorChannelReset();packets.clear();
    }
    streamNative={};peerResult="queued";interactionEnabled=false;clockMs=100;
    std::puts("door requests: late, held copy, closing door, locked, open and far requests are served or answered with the reason PASS");
}
// The friend's own open of an unlocked door starts at once; the host follows, or the door goes back.
void PredictedOpens(){
    using namespace aimp;const auto door=unsigned(door_catalog::Index(Target()));
    for(unsigned scenario=0;scenario<5;++scenario){
        clockMs=100;packets.clear();available=completeImmediately=true;multiDoor=false;interactionEnabled=true;interactionWindow=250;animate=false;
        nativeResult="queued";nativeStatus="queued_open";nativeCalls=peerNativeCalls=0;peerTransaction=0;peerReadback=false;peerResult="queued";streamNative={};
        Endpoint host{{},1,3},client{{},2,7};Arm(host);Arm(client);Tick(host);Tick(client);assert(!DoorChannelMayPredict(7,door));   // nothing heard yet
        Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);packets.clear();
        assert(DoorChannelMayPredict(7,door)&&!DoorChannelMayPredict(8,door));
        Config::Get().doorPredict=false;assert(!DoorChannelMayPredict(7,door));Config::Get().doorPredict=true;
        Use(client);assert(DoorChannelCaptureRequest(7,Target(),false,clockMs,false,false,true));Save(client);client.flags=0x10000;
        if(scenario==1)peerResult="outside_distance_limit";
        partnerFree=scenario!=3;   // each machine's copy of the other player is held (a terminal, a grab): no reason to ask or serve less
        auto round=[&]{Tick(client);for(auto it=packets.begin();it!=packets.end();)if(it->to==1){const auto p=*it;it=packets.erase(it);
                if(scenario!=2||door_wire::Get(p.bytes.data(),4)!=door_request::Magic)Deliver(host,p);it=packets.begin();}else ++it;
            Tick(host);if(peerTransaction&&!peerReadback&&host.state.stats.requestPending){peerReadback=true;host.flags=0x10000;}
            for(auto it=packets.begin();it!=packets.end();)if(it->to==2){const auto p=*it;it=packets.erase(it);Deliver(client,p);it=packets.begin();}else ++it;};
        if(scenario==4){host.flags=0x240;}   // locked in the same moment
        uint32_t shutAt=0;const auto t0=clockMs;
        for(;clockMs-t0<9000;clockMs+=50){
            if(clockMs-t0==1500&&client.flags==0x10000)client.flags=0x20;
            if(scenario==1&&clockMs-t0==1200)peerResult="queued";   // the copy arrives: one of the repeated requests opens it
            round();if(clockMs-t0==3000&&host.flags==0x10000)host.flags=0x20;
            if(!shutAt&&(client.flags&0x40))shutAt=clockMs-t0;}
        if(scenario==0||scenario==1||scenario==3)assert(!shutAt&&client.flags==0x20&&host.flags==0x20&&!nativeCalls&&!client.state.stats.predictionsLost&&client.state.stats.predicted==1&&host.state.stats.requestsApplied==1);
        if(scenario==1)assert(client.state.stats.requestRetries>=1&&client.state.stats.requestRetries<=3);
        if(scenario==2)assert(shutAt>=PredictMs&&shutAt<=PredictMs+2300&&client.state.stats.predictionsLost==1&&host.flags==0x40);   // the host never heard of it
        if(scenario==4)assert(shutAt&&shutAt<=1700&&(client.flags&0x240)==0x240&&client.state.stats.predictionsLost==1);   // back as soon as its animation allows
        Use(client);DoorChannelReset();assert(!DoorChannelMayPredict(7,door));Use(host);DoorChannelReset();packets.clear();
    }
    interactionEnabled=false;partnerFree=true;peerResult="queued";clockMs=100;
    std::puts("door prediction: the friend's door opens at once and stays, repeated requests, back to a host that never opens or locks PASS");
}
// The host shuts an iris while the friend is in it: it stays open here and the host is asked; 0 the host opens again, 1 it never does, 2 it locks.
void OwnIris(){
    using namespace aimp;const auto door=unsigned(door_catalog::Index(Target()));
    for(unsigned scenario=0;scenario<4;++scenario){
        clockMs=100;packets.clear();available=completeImmediately=true;multiDoor=false;interactionEnabled=true;interactionWindow=250;animate=false;ownInWay=scenario!=3;
        nativeResult="queued";nativeStatus="queued_open";nativeCalls=peerNativeCalls=0;peerTransaction=0;peerReadback=false;peerResult="queued";streamNative={};
        Endpoint host{{},1,3},client{{},2,7};host.flags=client.flags=0x20;Arm(host);Arm(client);Tick(host);Tick(client);
        Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);packets.clear();
        assert(client.flags==0x20&&!client.state.stats.keptOpen);
        host.flags=scenario==2?0x240:0x40;uint32_t shutAt=0;const auto t0=clockMs;
        for(;clockMs-t0<9000;clockMs+=50){
            for(auto it=packets.begin();it!=packets.end();)if(it->to==1){const auto p=*it;it=packets.erase(it);
                if(scenario!=1||door_wire::Get(p.bytes.data(),4)!=door_request::Magic)Deliver(host,p);it=packets.begin();}else ++it;
            Tick(host);if(scenario==0&&peerTransaction&&!peerReadback&&host.state.stats.requestPending){peerReadback=true;host.flags=0x20;}
            for(auto it=packets.begin();it!=packets.end();)if(it->to==2){const auto p=*it;it=packets.erase(it);Deliver(client,p);it=packets.begin();}else ++it;
            Tick(client);if(!shutAt&&(client.flags&0x40))shutAt=clockMs-t0+1;}
        if(scenario==0)assert(!shutAt&&client.state.stats.keptOpen==1&&peerNativeCalls==1&&host.state.stats.requestsApplied==1&&!client.state.stats.predictionsLost);
        if(scenario==1)assert(shutAt>PredictMs&&shutAt<PredictMs+2300&&client.state.stats.keptOpen==1&&client.state.stats.predictionsLost==1);
        if(scenario==2)assert(shutAt&&shutAt<300&&(client.flags&0x240)==0x240&&!client.state.stats.keptOpen);      // the story's lock is not argued with
        if(scenario==3)assert(shutAt&&shutAt<300&&!client.state.stats.keptOpen&&!peerNativeCalls);                 // nobody there: it follows at once
        assert(door<door_catalog::Capacity);Use(client);DoorChannelReset();Use(host);DoorChannelReset();packets.clear();
    }
    ownInWay=interactionEnabled=false;clockMs=100;
    std::puts("door iris: not shut on the friend in it, the host asked again, back after 6 s without the host, a lock at once PASS");
}
void RetryPolicy(){
    using namespace aimp::door_retry;
    for(const uint32_t start:{1000u,0xfffffe00u}){ // also across the tick-count wrap
        Slot s;Inputs in;in.inReach=true;
        assert(Tick(s,start,in)==Step::Idle);
        assert(Arm(s,start)&&!Arm(s,start+100)&&s.armedAt==start); // a native re-fire never extends the bound
        assert(Tick(s,start+IntervalMs-1,in)==Step::Wait);
        in.busy=true;assert(Tick(s,start+IntervalMs,in)==Step::Wait);in.busy=false;
        unsigned retries=0;uint32_t last=0;bool done=false;
        for(uint32_t t=start+IntervalMs;t-start<WindowMs+2000;t+=50){const auto step=Tick(s,t,in);
            if(step==Step::Retry){assert(!retries||t-last>=IntervalMs);last=t;++retries;}
            if(step==Step::Done){done=true;break;}}
        assert(done&&!s.active&&retries==MaxAttempts&&(MaxAttempts-1)*IntervalMs<WindowMs);
        // Each condition ends the arming at once.
        for(unsigned c=0;c<3;++c){Slot x;Inputs y;y.inReach=c!=0;y.hostOpen=c==1;y.hostLocked=c==2;Arm(x,start);
            assert(Tick(x,start+IntervalMs,y)==Step::Done&&!x.active&&Arm(x,start+IntervalMs));}
        Slot late;Arm(late,start);assert(Tick(late,start+WindowMs,in)==Step::Done);
    }
    // The host's close of a friend-opened occupant-less door: stamped now|1 in the tick it opened.
    for(const uint32_t now:{1000u,1001u,0xfffffffeu}){const auto stamp=now|1;
        assert(!aimp::FriendDoorDue(now,stamp)&&!aimp::FriendDoorDue(stamp+aimp::FriendDoorCloseMs-1,stamp)&&aimp::FriendDoorDue(stamp+aimp::FriendDoorCloseMs,stamp));}
    std::puts("door retry policy: armed once per approach, interval, attempt cap, window, busy wait, leave/open/lock disarm, clock wrap; "
              "friend door close never due in its opening tick PASS");
}
void ClientRetry(){
    using namespace aimp;
    // Deliver every queued packet to its endpoint: client -> host, the host's tick (outcomes, door state), host -> client.
    // Returns the client open requests the host received.
    auto take=[](uint64_t to){std::vector<Packet> out;
        for(auto it=packets.begin();it!=packets.end();){if(it->to==to){out.push_back(*it);it=packets.erase(it);}else ++it;}return out;};
    // A pending request is retransmitted with its own id until the outcome arrives; count new ids only.
    static uint64_t lastId=0;lastId=0;
    auto exchange=[&take](Endpoint& host,Endpoint& client){unsigned requests=0;
        for(const auto& p:take(1)){door_request::Packet decoded;
            if(door_wire::Get(p.bytes.data(),4)==door_request::Magic&&door_request::Decode(p.bytes.data(),unsigned(p.bytes.size()),decoded)&&decoded.id>lastId){lastId=decoded.id;++requests;}
            Deliver(host,p);}
        Tick(host);
        for(const auto& p:take(2))Deliver(client,p);
        return requests;};
    for(unsigned scenario=0;scenario<6;++scenario){
        clockMs=100;packets.clear();available=completeImmediately=true;multiDoor=false;interactionEnabled=true;interactionWindow=250;lastId=0;
        nativeResult="queued";nativeStatus="queued_open";peerNativeCalls=0;peerTransaction=0;peerReadback=false;retryEligible=true;
        peerResult=scenario==0||scenario>=2?"outside_distance_limit":"queued";
        DoorChannelTwinRefusals(scenario==1?1:0);
        Endpoint host{{},1,3},client{{},2,7};Arm(host);Arm(client);Tick(host);Tick(client);
        Deliver(host,Take(1,ReadyMagic));Deliver(client,Take(2,AckMagic));Tick(host);Deliver(client,Take(2,0x31524F44));Tick(client);
        packets.clear();
        // The friend's own sensor open of an occupant-less door (retry armed), except in scenario 4 (a use, no retry).
        Use(client);assert(DoorChannelCaptureRequest(7,Target(),false,clockMs,false,scenario!=4));Save(client);Tick(client);
        assert(client.state.stats.retriesArmed==(scenario!=4?1u:0u));
        unsigned requests=exchange(host,client);assert(requests==1);
        // Refused: by the host's native range check (its copy is not there yet), or by the twin fault (no native call).
        assert(host.state.stats.requestsDenied==1&&!client.state.stats.requestPending&&client.state.stats.requestsDenied==1);
        assert(peerNativeCalls==(scenario==1?0u:1u)&&host.state.stats.twinRefused==(scenario==1?1u:0u));
        if(scenario==0)peerResult="queued"; // the copy arrives
        if(scenario==3)retryEligible=false; // the friend walks away
        if(scenario==5){host.flags=0x20;}   // the host's door opens by itself (its own player)
        std::vector<uint32_t> sentAt;uint32_t openedAt=0;const auto t0=clockMs;
        for(;clockMs-t0<20000;clockMs+=50){Tick(client);const auto n=exchange(host,client);for(unsigned k=0;k<n;++k)sentAt.push_back(clockMs-t0);
            if(!strcmp(peerResult,"queued")&&peerTransaction&&!peerReadback&&host.state.stats.requestPending){peerReadback=true;host.flags=0x20;}
            if(!openedAt&&client.flags==0x20)openedAt=clockMs-t0;}
        const auto retries=client.state.stats.requestRetries;
        for(size_t k=1;k<sentAt.size();++k)assert(sentAt[k]-sentAt[k-1]>=door_retry::IntervalMs); // never a flood
        if(scenario<=1){ // one retry after the interval, then the host opens it and the client's door follows
            assert(retries==1&&sentAt.size()==1&&sentAt[0]>=door_retry::IntervalMs-50&&sentAt[0]<=door_retry::IntervalMs+100);
            assert(host.state.stats.requestsApplied==1&&client.state.stats.requestsApplied==1&&openedAt&&openedAt<door_retry::IntervalMs+500);
        }else if(scenario==2){ // the copy never arrives: bounded attempts, then nothing more
            assert(retries==door_retry::MaxAttempts&&sentAt.size()==door_retry::MaxAttempts&&sentAt.back()<door_retry::WindowMs&&!openedAt);
            assert(host.state.stats.requestsDenied==1+door_retry::MaxAttempts&&!host.state.stats.requestsApplied);
        }else if(scenario==5){ // the host's state reaches the client: no retry for an open door
            assert(!retries&&sentAt.empty()&&openedAt);
        }else{ // left the door / not armed
            assert(!retries&&sentAt.empty()&&!openedAt);
        }
        assert(!client.state.retry[door_catalog::Index(Target())].active);
        Use(client);DoorChannelReset();Use(host);DoorChannelReset();packets.clear();
    }
    DoorChannelTwinRefusals(0);peerResult="queued";interactionEnabled=false;retryEligible=true;clockMs=100;
    std::puts("door client retry: refused sensor open re-sent until the host opens (copy late, twin fault), bounded when the copy "
              "never arrives, none after leaving, for a use, or for a door the host opened PASS");
}
void HostChangeAtClockWrap(){
    using namespace aimp;
    const auto tickHost=[](Endpoint& endpoint,uint64_t host){
        Use(endpoint);const uint64_t admitted=endpoint.id==host?2:host;
        DoorChannelTick(host,&admitted,1);Save(endpoint);
    };
    for(const auto start:{0x80000010u,0xffffff00u}){
        clockMs=start;packets.clear();interactionEnabled=false;nativeCalls=0;
        Endpoint first{{},1,3},client{{},2,7},replacement{{},3,13};
        Arm(first);Arm(client);Arm(replacement);
        // The first admitted host must be contacted immediately even when
        // unsigned uptime is beyond LONG_MAX; zero is not a due deadline.
        tickHost(first,1);tickHost(client,1);
        const auto ready=Take(1,ReadyMagic);
        Deliver(first,ready);const auto oldAck=Take(2,AckMagic);Deliver(client,oldAck);
        assert(client.state.stats.host==1&&client.state.remoteEpoch.Valid()&&client.state.remoteEpoch.load==3);
        clockMs=start+999;tickHost(client,1);assert(packets.empty());
        clockMs=start+1000;tickHost(client,1);
        const auto retry=Take(1,ReadyMagic);assert(retry.from==2);
        assert(client.state.nextHello==clockMs+1000); // Also crosses UINT32_MAX.
        // Host replacement bypasses the old host's not-yet-due retry without
        // accepting its old ACK or epoch. Exercise the production handshake.
        ++clockMs;tickHost(replacement,3);tickHost(client,3);
        const auto newReady=Take(3,ReadyMagic);
        assert(client.state.stats.host==3&&!client.state.remoteEpoch.Valid());
        const auto rejected=client.state.stats.rejected;Deliver(client,oldAck);
        assert(client.state.stats.rejected==rejected+1&&!client.state.remoteEpoch.Valid());
        Deliver(replacement,newReady);Deliver(client,Take(2,AckMagic));
        assert(client.state.remoteEpoch.Valid()&&client.state.remoteEpoch.load==13&&!nativeCalls&&packets.empty());
        Use(client);DoorChannelReset();
    }
    clockMs=100;packets.clear();
    std::puts("door channel: long-uptime first/new host handshake, wrapped retry deadline and old-host ACK rejection PASS");
}
aimp::door_recording::Source RecordedDoors(){
    using namespace aimp;door_recording::Source source;source.process=GetCurrentProcessId();source.generation=6;source.start=100;source.duration=200;source.baseline=source.paths=2;
    auto add=[&](const entity_path::Path& path,uint32_t at,uint64_t revision,bool open,bool baseline){door_recording::Row row;
        row.at=at;row.flags=open?0x20:0x40;row.baseline=baseline;row.state={{71,6,Manifest()},revision,path,open,false};source.rows.push_back(row);};
    add(Target(),0,1,false,true);add(door_catalog::Paths()[0],0,2,false,true);
    add(door_catalog::Paths()[0],100,3,true,false);add(Target(),200,1,false,false);add(door_catalog::Paths()[0],200,3,true,false);return source;
}
std::string DoorRecordingBytes(const aimp::door_recording::Source& source,bool seal=true){
    using namespace aimp;uint8_t h[door_recording::HeaderBytes];door_recording::Header(h,source,seal);std::string bytes(reinterpret_cast<char*>(h),sizeof(h));
    for(const auto& row:source.rows){uint8_t p[door_recording::PrefixBytes]{},wire[door_wire::MaxBytes];const auto size=door_wire::Encode(row.state,wire,sizeof(wire));assert(size);
        door_wire::Put(p,row.at,4);door_wire::Put(p+4,row.flags,4);door_wire::Put(p+8,size,2);p[10]=row.baseline?1:0;
        bytes.append(reinterpret_cast<char*>(p),sizeof(p));bytes.append(reinterpret_cast<char*>(wire),size);}return bytes;
}
void CapturedDoorStream(){
    using namespace aimp;const auto source=RecordedDoors();const auto valid=DoorRecordingBytes(source);
    auto read=[&](const std::string& bytes,uint32_t process=GetCurrentProcessId(),uint32_t gen=7){std::istringstream input(bytes,std::ios::binary);door_recording::Source out;return door_recording::Read(input,process,gen,out);};
    assert(read(valid)&&read(valid,GetCurrentProcessId(),6));assert(!read(valid,GetCurrentProcessId()+1)&&!read(valid,GetCurrentProcessId(),8));
    auto historical=valid;historical[4]=1;assert(read(historical));
    auto phaseSource=source;phaseSource.rows[2].flags=0x10000;
    assert(read(DoorRecordingBytes(phaseSource)));
    auto invalidPhaseVersion=DoorRecordingBytes(phaseSource);invalidPhaseVersion[4]=1;assert(!read(invalidPhaseVersion));
    phaseSource.rows.back().flags=0x10000;assert(!read(DoorRecordingBytes(phaseSource))); // Final readback must still settle.
    assert(!read(DoorRecordingBytes(source,false))&&!read(valid+"x"));
    for(size_t i=0;i<valid.size();++i)assert(!read(valid.substr(0,i)));
    for(unsigned at:{4u,5u,20u,40u,72u}){auto bad=valid;bad[at]^=1;assert(!read(bad));}
    auto changed=source;changed.rows[2].flags=0x10020;assert(!read(DoorRecordingBytes(changed)));
    changed=source;changed.rows[2].state.epoch.session++;assert(!read(DoorRecordingBytes(changed)));
    changed=source;changed.rows[2].state.revision=2;assert(!read(DoorRecordingBytes(changed))); // Conflicting immutable refresh.
    changed=source;changed.rows[2].state.path.ids[1]^=1;assert(!read(DoorRecordingBytes(changed)));
    changed=source;changed.duration=1000;assert(!read(DoorRecordingBytes(changed))); // No fresh final receipt.
    changed=source;changed.rows[1].baseline=false;assert(!read(DoorRecordingBytes(changed)));
    auto arm=[&](){
        DoorChannelReset();stream={};packets.clear();multiDoor=true;available=true;testSelf=0;testGeneration=7;
        testFlags=testOtherFlags=0x40;testEntity=0x123400;testAllocation=0x234500;streamBody=0xabcdef;streamActor=19;
        nativeResult="queued";nativeStatus="idle";completeImmediately=true;referenceIdle=true;loadEnabled=interactionEnabled=false;
        Config::Get().mode="off";Config::Get().lobbyEnabled=Config::Get().multiplayerAlpha=false;SteamTransport::Get().Shutdown();
        clockMs=0xfffffff0u;streamPlayer=true;streamPlayerStatus={};streamPlayerStatus.prepared=streamPlayerStatus.baselineReady=true;streamPlayerStatus.sourceStartMs=source.start;
        streamNative={};streamNative.active=streamNative.bound=streamNative.baseline=true;streamNative.verified=1;streamNative.peerId=PlayerReplayPeer;streamNative.epoch=52;streamNative.generation=7;streamNative.actorId=19;
        stream.source=source;stream.generation=7;stream.peer=PlayerReplayPeer;stream.peerEpoch=52;stream.localEpoch=51;stream.peerGeneration=1;stream.body=streamBody;stream.actor=19;
        stream.status.prepared=true;stream.status.sourceStartMs=source.start;stream.status.durationMs=source.duration;stream.status.paths=2;stream.preparedAt=clockMs;
        for(const auto& row:source.rows){const auto i=door_catalog::Index(row.state.path);assert(DoorPathRead(row.state.path,stream.identities[i]));}
        ArmVerifiedScope();stats.host=ReplayAuthority;challenge=Nonce();uint8_t ack[HandshakeBytes];MakeHandshake(ack,AckMagic,challenge,localNonce,91,6);assert(InjectReplay(ack,sizeof(ack))&&!challenge);
        for(unsigned i=0;i<source.baseline;++i)assert(InjectStream(source.rows[i]));stream.cursor=source.baseline;
        DoorChannelLocalTick();assert(stream.status.baselineReady&&!stream.status.failed&&stream.status.applied==2);
        const auto& receipt=stream.receipts[0];
        assert(receipt.state.revision==2&&!receipt.state.open&&receipt.sourceAt==0&&receipt.observedAt==clockMs);
        assert(receipt.native.entity==stream.identities[0].entity&&receipt.native.allocation==stream.identities[0].allocation&&receipt.native.generation==7);
        assert(stream.status.nativeReceipts.find("\"revision\":2")!=std::string::npos);
    };
    arm();const auto before=nativeCalls;assert(!strcmp(DoorChannelReplayRunAt(clockMs),"replaying"));
    streamPlayerStatus.prepared=false;streamPlayerStatus.replaying=true;streamPlayerStatus.startedMs=clockMs;
    uint8_t frame[door_wire::MaxBytes];auto forged=source.rows[2].state;forged.epoch=remoteEpoch;const auto length=door_wire::Encode(forged,frame,sizeof(frame));
    const auto rejected=stats.rejected;DoorChannelReceive(ReplayAuthority,frame,unsigned(length));assert(stats.rejected==rejected+1&&nativeCalls==before);
    clockMs+=100;DoorChannelLocalTick();assert(nativeCalls==before+1&&testOtherFlags==0x20&&!stream.status.finished);
    clockMs+=100;DoorChannelLocalTick();assert(stream.status.finished&&stream.status.applied==2&&packets.empty());
    assert(stream.receipts[0].state.revision==3&&stream.receipts[0].state.open&&stream.receipts[0].native.flags==0x20);
    assert(stream.receipts[0].sourceAt==100&&stream.receipts[0].observedAt==clockMs);
    const auto receiptJson=stream.status.nativeReceipts;RetainStreamReceipts();assert(stream.status.nativeReceipts==receiptJson);
    assert(!DoorChannelReplayRetireReady());const auto lease=worldApplyLease.load();assert(DoorChannelWorldApplyActive(lease,7));
    assert(!strcmp(DoorChannelReplayStop(),"stopped")&&!DoorChannelWorldApplyActive(lease,7));assert(DoorChannelReplayRetireReady());
    assert(!stream.status.prepared&&!stream.status.replaying&&!stream.status.baselineReady&&!strcmp(stream.status.reason,"stopped"));
    // Original open completes exactly when close becomes due. The pre-ingress
    // readback must retain open before Accept replaces it. Both completions
    // survive even when no external status poll occurs between them.
    arm();stream.source.rows.back().state.open=false;stream.source.rows.back().state.revision=4;
    stream.source.rows.back().flags=0x40;
    assert(!strcmp(DoorChannelReplayRunAt(clockMs),"replaying"));completeImmediately=false;
    clockMs+=100;DoorChannelLocalTick();assert(stream.receipts[0].state.revision==2);
    testOtherFlags=0x20;completeImmediately=true;clockMs+=100;DoorChannelLocalTick();
    assert(stream.receipts[0].state.revision==3&&stream.receipts[0].sourceAt==100);
    clockMs+=1;DoorChannelLocalTick();assert(stream.status.finished&&stream.receipts[0].state.revision==4);
    std::vector<uint64_t> revisions;for(const auto& r:stream.receiptHistory)
        if(door_wire::SamePath(r.state.path,door_catalog::Paths()[0]))revisions.push_back(r.state.revision);
    assert((revisions==std::vector<uint64_t>{2,3,4}));
    // The next intent arrives before native open settles, not just before its
    // readback poll. Preserve the original operation across that replacement.
    arm();stream.source.rows.back().state.open=false;stream.source.rows.back().state.revision=4;
    stream.source.rows.back().flags=0x40;
    assert(!strcmp(DoorChannelReplayRunAt(clockMs),"replaying"));completeImmediately=false;
    clockMs+=100;DoorChannelLocalTick();testOtherFlags=0x10000;
    clockMs+=100;DoorChannelLocalTick();assert(stream.receipts[0].state.revision==2);
    testOtherFlags=0x20;completeImmediately=true;clockMs+=50;DoorChannelLocalTick();
    assert(stream.receipts[0].state.revision==3&&stream.receipts[0].sourceAt==100);
    clockMs+=1;DoorChannelLocalTick();assert(stream.status.finished&&stream.receipts[0].state.revision==4);
    // A queued native operation is not a receipt, and reference cleanup must
    // complete before the coordinator is allowed to destroy the pinned player.
    arm();assert(!strcmp(DoorChannelReplayRunAt(clockMs),"replaying"));completeImmediately=false;clockMs+=100;DoorChannelLocalTick();
    assert(stream.receipts[0].state.revision==2&&!stream.receipts[0].state.open);
    ++testAllocation;RetainStreamReceipts();assert(stream.receipts[0].state.revision==2);--testAllocation;
    assert(!stream.status.finished);referenceIdle=false;DoorChannelReplayStop();assert(!DoorChannelReplayRetireReady());referenceIdle=true;assert(DoorChannelReplayRetireReady());
    // Fail closed for body replacement, epoch replacement, load replacement,
    // unsynchronised player timeline and generic native retirement.
    for(unsigned kind=0;kind<5;++kind){arm();const auto calls=nativeCalls;
        if(kind==0)++streamBody;if(kind==1)++stream.peerEpoch;if(kind==2)++testGeneration;
        if(kind==3){assert(!strcmp(DoorChannelReplayRunAt(clockMs),"replaying"));streamPlayerStatus.prepared=false;streamPlayerStatus.replaying=true;streamPlayerStatus.startedMs=clockMs+1;}
        if(kind==4){streamNative.restartRequired=true;strcpy_s(streamNative.reason,"foreign_restart");}
        DoorChannelLocalTick();assert(stream.status.failed&&!stream.status.prepared&&nativeCalls==calls&&!worldApplyLease.load());
    }
    arm();streamNative.restartRequired=true;streamNative.active=false;strcpy_s(streamNative.reason,"player_death_restart_required");terminalLease=true;
    DoorChannelLocalTick();assert(!stream.status.failed);terminalLease=false;DoorChannelLocalTick();assert(stream.status.failed);
    streamPlayer=false;streamPlayerStatus={};streamNative={};stream={};multiDoor=false;clockMs=100;completeImmediately=true;
    std::puts("door captured stream: complete sealed decode, source/lifetime/clock fences, production ingress/native receipt separation and retirement PASS (native boundary simulated)");
}
void OutcomeAtClockWrap(){
    using namespace aimp;DoorChannelReset();clockMs=0xfffffff0u;testSelf=1;packets.clear();auto& peer=peers[0];peer.id=2;
    auto& request=peer.lastRequest;request.epoch={11,3,Manifest()};request.id=1;request.expectedRevision=2;request.playerEpoch=3;
    request.hostLoadNonce=4;request.clientLoadNonce=5;request.loadSequence=6;request.sourceGeneration=7;request.capturedMs=clockMs;request.path=Target();
    Outcome(peer,door_request::Result::Denied);assert(peer.nextOutcome==clockMs);
    TickRequests(clockMs,true);assert(packets.size()==1);TickRequests(clockMs,true);assert(packets.size()==1);
    clockMs+=250;TickRequests(clockMs,true);assert(packets.size()==2);clockMs+=4750;TickRequests(clockMs,true);assert(packets.size()==2);
    DoorChannelReset();packets.clear();clockMs=100;
}
int main(){
    using namespace aimp;
    Endpoint scope{{},2,7};Use(scope);
    archiveHash=tech_comms_scope::TaylorArchive;assert(!strcmp(DoorChannelEnable(true),"armed"));
    assert(Manifest()==tech_comms_scope::Manifest); // Taylor retains canonical wire identity.
    archiveHash[31]^=1;assert(!strcmp(DoorChannelEnable(true),"door_manifest_mismatch"));
    archiveHash=tech_comms_scope::Manifest;executableMatches=false;
    assert(!strcmp(DoorChannelEnable(true),"door_manifest_mismatch"));executableMatches=true;
    Endpoint host{{},1,3},client{{},2,7};Arm(host);Arm(client);Tick(host);Tick(client);
    const auto ready=Take(1,ReadyMagic);
    auto foreign=ready;foreign.from=99;Deliver(host,foreign);assert(host.state.stats.rejected==1);
    Deliver(host,ready);auto ack=Take(2,AckMagic);
    auto wrong=ack;wrong.bytes[8]^=1;Deliver(client,wrong);assert(client.state.stats.rejected==1);
    Deliver(client,ack);assert(client.state.remoteEpoch.load==3); // Local gen7 is independent.
    Tick(host);auto initial=Take(2,0x31524F44);Deliver(client,initial);Tick(client);assert(nativeCalls==0);
    host.flags=0x10000;Tick(host);auto opened=Take(2,0x31524F44);Deliver(client,opened);
    completeImmediately=false;Tick(client);Tick(client);
    assert(nativeCalls==1&&client.flags==0x40&&client.state.stats.applied==1);
    client.flags=0x20;Tick(client);completeImmediately=true;
    assert(nativeCalls==1&&client.flags==0x20&&client.state.stats.applied==2);
    host.flags=0x20;Tick(host);assert(packets.empty()); // Completion retains the same authoritative desired revision.
    Deliver(client,opened);Tick(client);assert(nativeCalls==1); // Duplicate state never invokes native twice.
    Deliver(client,initial);Tick(client);assert(nativeCalls==1&&client.flags==0x20); // Stale close.
    host.flags=0x40;Tick(host);auto closed=Take(2,0x31524F44);Deliver(client,closed);Tick(client);Tick(client);
    assert(nativeCalls==2&&client.flags==0x40);
    // A changed client load disables the adapter; old frames/acks cannot arm it.
    client.gen++;Tick(client);assert(!client.state.stats.enabled);Deliver(client,opened);assert(!client.state.consumer.Pending());
    Arm(client);Tick(client);auto newReady=Take(1,ReadyMagic);
    Deliver(client,ack);assert(!client.state.remoteEpoch.Valid());
    Deliver(host,newReady);auto newAck=Take(2,AckMagic);Deliver(client,newAck);Tick(host);
    auto latest=Take(2,0x31524F44);Deliver(client,opened);assert(!client.state.consumer.Pending());
    Deliver(client,latest);Tick(client);assert(nativeCalls==2);
    // Host reload revokes its old authority until explicit re-arm/handshake.
    host.gen++;Tick(host);assert(!host.state.stats.enabled);
    std::puts("door channel: actual host/client handshake, initial state, open/close, duplicate/stale suppression and reload isolation PASS (native/transport simulated)");
    FaultCases();
    MultipleDoors();
    AnimatingDoors();
    LocalReplay();
    ClientUseRequests();HeldRequests();PredictedOpens();OwnIris();
    RetryPolicy();
    ClientRetry();
    HostChangeAtClockWrap();
    CapturedDoorStream();
    OutcomeAtClockWrap();
}
