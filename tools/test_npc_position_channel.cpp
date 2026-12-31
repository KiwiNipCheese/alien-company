// Actual production channel, two isolated endpoint stores, simulated Steam and
// read-only native capture. This establishes transport policy, not live physics.
#include <windows.h>
DWORD TestNpcTick();
BOOL TestNpcCreateDirectoryA(LPCSTR,LPSECURITY_ATTRIBUTES);
BOOL TestNpcMoveFileExA(LPCSTR,LPCSTR,DWORD);
#define GetTickCount TestNpcTick
#define CreateDirectoryA TestNpcCreateDirectoryA
#define MoveFileExA TestNpcMoveFileExA
#include "../src/net/npc_position_channel.cpp"
#undef GetTickCount
#undef CreateDirectoryA
#undef MoveFileExA
#include "npc_replica_test_stubs.h"
#include "hiding_kill_native_test_stubs.h"
#include <cassert>
#include <crtdbg.h>
#include <cstdlib>
#include <cstdio>
#include <limits>
#include <filesystem>
#include <vector>

namespace {
namespace np=aimp::npc_position;
uint32_t clockMs=100,captureAdvanceMs=0;uint64_t self=0;uint32_t generation=0;
bool scope=true,sendWorks=true;unsigned captureCount=0;
aimp::NpcPositionActor nativeActors[18];
struct Packet {uint64_t from=0,to=0;std::vector<uint8_t> bytes;aimp::P2PSend mode;};
std::vector<Packet> packets;
struct Endpoint {
    // Two complete endpoint snapshots exceed the default x86 fixture stack.
    // Keep the real production storage/copy operations, with heap ownership.
    std::unique_ptr<aimp::PositionStorage> storage=std::make_unique<aimp::PositionStorage>();
    aimp::PositionStorage& state=*storage;uint64_t id;uint32_t gen;
    bool scopeMatches=true;unsigned count=1;aimp::NpcPositionActor actors[18];
    Endpoint(uint64_t peer,uint32_t epoch):id(peer),gen(epoch){}
};
// The shared identity of an actor: its script pair. Fixtures derive it from
// the authored path, so both endpoints agree for the same path.
void Pair(aimp::NpcPositionActor& a){a.leaf=a.path.ids[a.path.count-1];uint32_t h=2166136261u;
    for(unsigned i=0;i<a.path.count;++i)h=(h^a.path.ids[i])*16777619u;a.parent=h|1;}
aimp::NpcPositionActor Actor(uint32_t gen,uint32_t id){
    aimp::NpcPositionActor a;a.generation=gen;a.id=id;a.health=6400;a.kind=2;
    a.path.count=6;a.path.ids={0x4AF05BFE,0x7560F209,0x6B437243,0xCBB09D48,0x1571CE30,0xB360341C};
    a.body=0xABCD0000+id;a.entry=0x12340000+id;a.physical=0x55550000+id;Pair(a);return a;
}
void Use(Endpoint& e){aimp::positionStorage=e.state;self=e.id;generation=e.gen;scope=e.scopeMatches;captureCount=e.count;
    for(unsigned i=0;i<18;++i)nativeActors[i]=e.actors[i];aimp::SteamTransport::Get().Init();}
void Save(Endpoint& e){e.state=aimp::positionStorage;}
void Tick(Endpoint& e,uint64_t host=1,const uint64_t* allowed=nullptr,unsigned allowedCount=999,bool capture=true){
    Use(e);uint64_t standard[]={e.id==1?2ull:1ull};if(allowedCount==999){allowed=standard;allowedCount=1;}
    aimp::positionStorage.nextReport=clockMs+100000;
    aimp::positionStorage.nextCapture=capture?clockMs:clockMs+100000;
    aimp::NpcPositionChannelTick(host,allowed,allowedCount);Save(e);
}
bool Deliver(Endpoint& e,const Packet& p){assert(p.to==e.id);Use(e);const bool handled=aimp::NpcPositionChannelReceive(p.from,p.bytes.data(),unsigned(p.bytes.size()));Save(e);return handled;}
Packet Take(uint64_t to,uint32_t magic){for(auto it=packets.begin();it!=packets.end();++it)if(it->to==to&&it->bytes.size()>=4&&np::Get(it->bytes.data(),4)==magic){auto p=*it;packets.erase(it);return p;}assert(!"expected packet missing");return {};}
bool Has(uint64_t to,uint32_t magic){for(const auto& p:packets)if(p.to==to&&p.bytes.size()>=4&&np::Get(p.bytes.data(),4)==magic)return true;return false;}
bool Bound(const Endpoint& e){for(const auto& p:e.state.peers)if(p.id&&p.bound)return true;return false;}
bool Read(Endpoint& e,np::State& out){Use(e);auto* p=aimp::PositionFindPeer(e.id==1?2:1);return p&&p->receiver.Read(e.actors[0].path,clockMs,out);}
Packet EncodeState(uint64_t from,uint64_t to,bool feedback,const np::State& s){Packet p{from,to,{},aimp::P2PSend::UnreliableNoDelay};p.bytes.resize(np::MaxBytes);const auto n=np::Encode(feedback,s,p.bytes.data(),p.bytes.size());assert(n);p.bytes.resize(n);return p;}
// One ANP2 pose of the fixture rig (a single root bone) for this movement row.
Packet EncodePose(uint64_t from,uint64_t to,const np::State& motion,uint32_t hostTick,uint32_t periodMs=50){
    auto pose=std::make_unique<aimp::npc_snapshot::Frame>();pose->binding=aimp::npc_pose_wire::Binding(motion,aimp::npc_pose_test::RigKey());
    pose->hostTick=hostTick;pose->maxHealth=pose->presentation.health=6400;
    pose->presentation.bones.sequence=motion.sequence;pose->presentation.bones.count=1;pose->presentation.bones.hash[0]=1;
    static aimp::bones::Trs scratch[aimp::bones::MaxBones];Packet p{from,to,{},aimp::P2PSend::UnreliableNoDelay};p.bytes.resize(aimp::npc_pose_wire::MaxPacket);
    const auto n=aimp::npc_pose_wire::Encode(motion.epoch,*pose,aimp::npc_pose_test::FixtureRig(),periodMs,scratch,p.bytes.data(),p.bytes.size());
    assert(n);p.bytes.resize(n);return p;
}
struct Fixture {
    Endpoint host{1,3},client{2,7};Packet ready,ack;
    Fixture(){clockMs=100;packets.clear();sendWorks=true;host.actors[0]=Actor(3,3);client.actors[0]=Actor(7,12);Handshake();}
    void Handshake(){packets.clear();host.state.nextHello=client.state.nextHello=0;Tick(host);Tick(client);
        ready=Take(1,np::ReadyMagic);assert(ready.mode==aimp::P2PSend::Reliable);assert(Deliver(host,ready));
        ack=Take(2,np::AckMagic);assert(ack.mode==aimp::P2PSend::Reliable);assert(Deliver(client,ack));assert(Bound(host)&&Bound(client));packets.clear();}
    Packet HostRow(){packets.clear();Tick(host);return Take(2,np::StateMagic);}
    Packet ClientRow(){packets.clear();Tick(client);return Take(1,np::FeedbackMagic);}
};
void BasicAndTelemetry(){
    Fixture f;np::Handshake h;assert(np::DecodeHandshake(true,f.ack.bytes.data(),f.ack.bytes.size(),h));
    assert(h.epoch.hostGeneration==3&&h.epoch.clientGeneration==7&&h.epoch.hostNonce&&h.epoch.clientNonce);
    f.client.actors[0].root[0]=3;f.client.actors[0].root[1]=12;f.client.actors[0].root[2]=4;
    std::copy(f.client.actors[0].root,f.client.actors[0].root+3,f.client.actors[0].physics);
    f.client.actors[0].physics[1]+=2;f.client.actors[0].health=6320;f.client.actors[0].paired=true;
    auto state=f.HostRow();assert(state.mode==aimp::P2PSend::Reliable);assert(Deliver(f.client,state));
    auto feedback=f.ClientRow();assert(feedback.mode==aimp::P2PSend::UnreliableNoDelay);assert(Deliver(f.host,feedback));
    Tick(f.host,1,nullptr,999,false);Tick(f.client,1,nullptr,999,false);
    for(const auto* e:{&f.host,&f.client}){assert(e->state.stats.matched==1&&e->state.stats.drifting==1&&e->state.stats.stale==0);
        assert(e->state.stats.maxDistance==13&&e->state.stats.rmsDistance==13&&e->state.stats.maxRootPhysicsError==2);
        assert(!e->state.stats.correctionAvailable&&!e->state.stats.corrected);assert(!strcmp(e->state.stats.state,"drift_detected"));}
    np::State remote;assert(Read(f.host,remote)&&remote.health==6320&&remote.paired&&remote.incarnation==12);
    assert(Read(f.client,remote)&&remote.health==6400&&!remote.paired&&remote.incarnation==3);
    np::Drift d;assert(np::Measure(remote,f.client.actors[0].root,f.client.actors[0].physics,d)&&d.horizontal==5&&d.vertical==12);
    // Receiver measurements never mutate either endpoint's native positions,
    // health, pairing, pointers, or sender-local IDs.
    assert(f.host.actors[0].root[0]==0&&f.host.actors[0].health==6400&&f.client.actors[0].root[0]==3);
    assert(f.host.actors[0].id==3&&f.client.actors[0].id==12);
    ++clockMs;f.host.actors[0].health=0;state=f.HostRow();assert(Deliver(f.client,state));assert(Read(f.client,remote)&&remote.health==0);
}
void Rejections(){
    Fixture f;const auto original=f.HostRow();np::State decoded;assert(np::Decode(false,original.bytes.data(),original.bytes.size(),decoded));
    auto Reject=[&](Packet p,bool handled=true){const auto received=f.client.state.stats.received,rejected=f.client.state.stats.rejected;
        assert(Deliver(f.client,p)==handled);assert(f.client.state.stats.received==received);if(handled)assert(f.client.state.stats.rejected==rejected+1);};
    auto p=original;p.from=99;Reject(p);
    for(unsigned offset:{4u,6u,7u,40u,71u}){p=original;p.bytes[offset]^=2;Reject(p);}
    for(size_t n=0;n<original.bytes.size();++n){p=original;p.bytes.resize(n);Reject(p,n>=4);}
    p=original;p.bytes.push_back(0);Reject(p);p=original;p.bytes[0]^=1;Reject(p,false);
    p=original;np::Put(p.bytes.data(),np::FeedbackMagic,4);Reject(p);
    for(unsigned offset:{8u,16u,24u,28u}){p=original;p.bytes[offset]^=1;Reject(p);}
    auto unknown=decoded;++unknown.path.ids[3];const auto unknownBefore=f.client.state.stats.unknownActors;
    Reject(EncodeState(1,2,false,unknown));assert(f.client.state.stats.unknownActors==unknownBefore+1);
    auto invalid=decoded;invalid.sequence++;invalid.root[0]=std::numeric_limits<float>::quiet_NaN();
    p=original;np::PutFloat(p.bytes.data()+72,invalid.root[0]);Reject(p);
    assert(Deliver(f.client,original));Reject(original);
    auto next=decoded;next.sequence+=2;assert(Deliver(f.client,EncodeState(1,2,false,next)));
    ++decoded.sequence;Reject(EncodeState(1,2,false,decoded));
    // Client cannot inject authoritative-state frames into the host.
    auto feedback=f.ClientRow();np::Put(feedback.bytes.data(),np::StateMagic,4);
    const auto hostRejected=f.host.state.stats.rejected;assert(Deliver(f.host,feedback));assert(f.host.state.stats.rejected==hostRejected+1);
}
void HandshakeRejections(){
    Fixture f;const auto saved=std::make_unique<aimp::PositionStorage>(f.client.state);
    // A fresh client challenge is required; replaying an accepted ACK cannot
    // clear the receiver or refresh handshake ownership.
    auto rejectAck=[&](Packet p){auto received=f.client.state.stats.received;assert(Deliver(f.client,p));assert(f.client.state.stats.received==received);};
    rejectAck(f.ack);auto p=f.ack;p.from=99;rejectAck(p);
    f.client.state.challenge=123;for(unsigned offset:{8u,16u,24u,32u,36u,40u,71u}){p=f.ack;p.bytes[offset]^=1;rejectAck(p);}
    f.client.state=*saved;
    // Same live READY is idempotent, including receiver freshness/sequence.
    assert(Deliver(f.client,f.HostRow()));auto feedback=f.ClientRow();assert(Deliver(f.host,feedback));np::State before;assert(Read(f.host,before));
    assert(Deliver(f.host,f.ready));np::State after;assert(Read(f.host,after)&&after.sequence==before.sequence);
    auto bad=f.ready;bad.bytes[40]^=1;const auto received=f.host.state.stats.received;assert(Deliver(f.host,bad));assert(f.host.state.stats.received==received);
}
void Freshness(){
    Fixture f;const auto state=f.HostRow();assert(Deliver(f.client,state));const auto receivedAt=clockMs;
    clockMs=receivedAt+499;assert(Deliver(f.client,state));Tick(f.client,1,nullptr,999,false);
    assert(f.client.state.stats.matched==1);np::State out;assert(Read(f.client,out));
    clockMs=receivedAt+500;Tick(f.client,1,nullptr,999,false);assert(f.client.state.stats.matched==0&&f.client.state.stats.stale==1&&!Read(f.client,out));
    // A fresh packet recovers telemetry immediately; older sender time is not
    // used, and packets do not carry a remote clock.
    auto fresh=f.HostRow();assert(Deliver(f.client,fresh));Tick(f.client,1,nullptr,999,false);assert(f.client.state.stats.matched==1);
    clockMs+=aimp::session_timeouts::kPeerSilenceMs+1;Tick(f.client);assert(!Bound(f.client)&&f.client.state.stats.matched==0);
}
void TimeoutRebindPreservesTombstones(){
    Fixture f;const auto oldState=f.HostRow();assert(Deliver(f.client,oldState));
    const auto oldFeedback=f.ClientRow();assert(Deliver(f.host,oldFeedback));
    packets.clear();clockMs+=aimp::session_timeouts::kPeerSilenceMs+1;Tick(f.client);assert(!Bound(f.client));
    const auto ready=Take(1,np::ReadyMagic);assert(Deliver(f.host,ready));
    const auto ack=Take(2,np::AckMagic);assert(Deliver(f.client,ack)&&Bound(f.client));
    const auto before=f.client.state.stats.received;assert(Deliver(f.client,oldState));
    assert(f.client.state.stats.received==before);np::State out;assert(!Read(f.client,out));
    const auto hostBefore=f.host.state.stats.received;assert(Deliver(f.host,oldFeedback));assert(f.host.state.stats.received==hostBefore);
    auto fresh=f.HostRow();assert(Deliver(f.client,fresh)&&Read(f.client,out));
}
void ReloadsAndReplay(){
    Fixture f;auto oldState=f.HostRow();assert(Deliver(f.client,oldState));
    auto oldFeedback=f.ClientRow();const auto oldReady=f.ready,oldAck=f.ack;assert(Deliver(f.host,oldFeedback));
    ++f.client.gen;f.client.actors[0].generation=f.client.gen;clockMs+=100;Tick(f.client);assert(!Bound(f.client));
    assert(Deliver(f.client,oldAck)&&!Bound(f.client));assert(Deliver(f.client,oldState)&&!Bound(f.client));
    f.Handshake();np::Handshake h;assert(np::DecodeHandshake(true,f.ack.bytes.data(),f.ack.bytes.size(),h)&&h.epoch.clientGeneration==8);
    const auto received=f.host.state.stats.received;assert(Deliver(f.host,oldReady));assert(f.host.state.stats.received==received);
    assert(Deliver(f.host,oldFeedback));np::State out;assert(!Read(f.host,out));
    auto latest=f.HostRow();assert(Deliver(f.client,latest)&&Read(f.client,out));
    ++f.host.gen;f.host.actors[0].generation=f.host.gen;clockMs+=100;Tick(f.host);assert(!Bound(f.host));
    f.Handshake();assert(np::DecodeHandshake(true,f.ack.bytes.data(),f.ack.bytes.size(),h)&&h.epoch.hostGeneration==4&&h.epoch.clientGeneration==8);
    assert(Deliver(f.client,latest));assert(!Read(f.client,out));
    latest=f.HostRow();assert(Deliver(f.client,latest)&&Read(f.client,out));
}
void ControlsAndAuthority(){
    Fixture f;auto old=f.HostRow();assert(Deliver(f.client,old));
    Use(f.client);assert(!strcmp(aimp::NpcPositionChannelEnable(false),"stopped"));Save(f.client);Tick(f.client);
    assert(!Bound(f.client)&&!f.client.state.stats.enabled&&!strcmp(f.client.state.stats.state,"disabled"));assert(Deliver(f.client,old));
    Use(f.client);assert(!strcmp(aimp::NpcPositionChannelEnable(true),"armed"));Save(f.client);f.Handshake();
    np::State out;assert(Deliver(f.client,old)&&!Read(f.client,out));
    Tick(f.client,0,nullptr,0);assert(!f.client.state.stats.host&&!Bound(f.client));
    assert(Deliver(f.client,f.HostRow())&&!Read(f.client,out));
    f.Handshake();assert(Deliver(f.client,f.HostRow()));Tick(f.host,1,nullptr,0);assert(!Bound(f.host)&&f.host.state.stats.peers==0);
    auto feedback=f.ClientRow();assert(Deliver(f.host,feedback)&&!Read(f.host,out));
    f.Handshake();Use(f.client);aimp::NpcPositionChannelRemove(1);Save(f.client);assert(!Bound(f.client));
    assert(Deliver(f.client,f.HostRow())&&!Read(f.client,out));
    f.Handshake();Tick(f.client,99,nullptr,0);assert(!f.client.state.stats.host&&!Bound(f.client));
    // Transport failure increments neither sent nor received and never implies
    // peer proof, despite a READY send having been attempted.
    Use(f.client);aimp::NpcPositionChannelReset();Save(f.client);sendWorks=false;packets.clear();Tick(f.client);
    assert(!Bound(f.client)&&f.client.state.stats.sent==0&&packets.empty());sendWorks=true;
}
void ScopeAndIncarnations(){
    // One actor whose lifetime changed unseen is that actor's affair: a client gives its replica up and binds what is there now, the
    // host keeps it out of the stream until it is known to be gone. The channel stays up.
    for(unsigned kind=0;kind<5;++kind){Fixture f;const auto oldState=f.HostRow();assert(Deliver(f.client,oldState));
        auto& changed=kind==4?f.host:f.client;
        if(kind==0)changed.count=0;if(kind==1||kind==4)++changed.actors[0].id;
        if(kind==2)changed.actors[0].generation=999;if(kind==3)changed.count=19;
        const auto forgotten=aimp::npc_lifecycle_test::forgotten;
        clockMs+=100;Tick(changed);assert(!changed.state.stats.failed&&changed.state.stats.enabled&&Bound(changed));
        assert(aimp::npc_lifecycle_test::forgotten==forgotten+(kind==4?0:1));
        if(kind!=4){changed.count=1;changed.actors[0]=Actor(changed.gen,12);clockMs+=100;Tick(changed);
            assert(!changed.state.stats.failed&&Bound(changed)&&changed.state.count==1&&!changed.state.absent[0]&&!changed.state.remote[0]&&changed.state.actors[0].id==12);}
    }
    Fixture bad;Use(bad.client);aimp::NpcPositionChannelReset();Save(bad.client);bad.client.scopeMatches=false;Tick(bad.client);
    assert(!bad.client.state.stats.scopeReady&&!Bound(bad.client));
    // New level generation retries archive validation after a failed proof.
    bad.client.scopeMatches=true;++bad.client.gen;bad.client.actors[0].generation=bad.client.gen;Tick(bad.client);assert(bad.client.state.stats.scopeReady);
}
}
DWORD TestNpcTick(){return clockMs;}
BOOL TestNpcCreateDirectoryA(LPCSTR,LPSECURITY_ATTRIBUTES){return FALSE;}
BOOL TestNpcMoveFileExA(LPCSTR,LPCSTR,DWORD){return FALSE;}
namespace aimp {
NpcReplicaBootstrapKey testBootstrapKey;
NpcReplicaBootstrapSnapshot testBootstrap;
NpcReplicaGateSnapshot testBootstrapGates;
bool NpcReplicaBootstrapBegin(const NpcReplicaBootstrapKey& key){
    if(testBootstrap.active)return testBootstrapKey==key&&!testBootstrap.failed;
    testBootstrapKey=key;testBootstrap={};testBootstrap.active=true;testBootstrap.generation=key.generation;return true;
}
NpcReplicaBootstrapSnapshot NpcReplicaBootstrapRead(){return testBootstrap;}
NpcReplicaGateSnapshot NpcReplicaGateRead(uintptr_t){return testBootstrapGates;}
bool NpcReplicaBootstrapMatches(const NpcReplicaBootstrapKey& key){return testBootstrap.active&&testBootstrapKey==key;}
bool NpcReplicaBootstrapWorldReady(const NpcReplicaBootstrapKey& key){
    if(!NpcReplicaBootstrapMatches(key)||testBootstrap.failed||key.generation!=generation)return false;
    testBootstrap.worldReady=true;return true;
}
bool NpcReplicaBootstrapCommit(const NpcReplicaBootstrapKey& key){
    if(!NpcReplicaBootstrapMatches(key)||!testBootstrap.worldReady||testBootstrap.failed||testBootstrap.held!=8||testBootstrap.adopted!=8)return false;
    testBootstrap.committed=true;return true;
}
bool NpcReplicaBootstrapCancel(const NpcReplicaBootstrapKey& key){
    if(testBootstrap.active&&!(testBootstrapKey==key))return false;
    testBootstrap={};testBootstrapGates={};return true;
}
unsigned testBootstrapReleases=0;bool testChannelClient=false;
bool NpcReplicaBootstrapRelease(const entity_path::Path&){++testBootstrapReleases;return true;}
void NpcDeathWatch(uintptr_t,uint32_t,uint32_t,uint32_t,uint32_t,uint32_t,const float*){}
std::string NpcDeathFallJson(){return "{}";}
bool NpcDeathHeldForTest(uintptr_t){return false;}
bool NpcOwnershipPassiveEnabled(){return true;}
void NpcOwnershipSetChannelClient(bool client){testChannelClient=client;}
NpcOwnershipBody NpcOwnershipBodyRead(uintptr_t){return {};}
// The timed [spawn] alien gate: the host hold it arms, and no readable player roots here.
uint32_t testHostHoldLeaf=0,testHostHoldParent=0;
void NpcOwnershipSetHostHold(uint32_t leaf,uint32_t parent){testHostHoldLeaf=leaf;testHostHoldParent=parent;}
bool NpcOwnershipHeld(uintptr_t){return false;}
uint32_t testAiPhases=0;bool testWorldRuns=true;uint32_t NpcOwnershipAiPhases(){testAiPhases+=testWorldRuns;return testAiPhases;}
uint32_t testExpected[18][2]{};unsigned testExpectedCount=0,testTakeOvers=0;bool testActivity=false,testTakeOverActivity=false;
void NpcReplicaGateExpect(const uint32_t (*pairs)[2],unsigned count){testExpectedCount=count;if(count)memcpy(testExpected,pairs,count*sizeof(testExpected[0]));}
void NpcReplicaGateTakeOver(const NpcPositionActor&,bool activity){++testTakeOvers;testTakeOverActivity=activity;}
bool NpcReplicaGateDescribe(uintptr_t,char* text,size_t capacity){if(capacity)text[0]=0;return testActivity;}
bool NpcCutsceneActor(uintptr_t){return false;}
// The client player's copy on the host (pose cadence by distance); none by default.
FullPlayerRemoteSnapshot testRemote;
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return testRemote;}
SteamTransport& SteamTransport::Get(){static SteamTransport transport;return transport;}
bool SteamTransport::Init(){m_selfId=self;return true;}
bool SteamTransport::Send(uint64_t to,const void* bytes,uint32_t size,P2PSend mode){if(!sendWorks)return false;const auto* p=static_cast<const uint8_t*>(bytes);packets.push_back({self,to,{p,p+size},mode});return true;}
std::string ModuleDir(){return "Z:\\AIMP_TEST_NO_SUCH_VOLUME\\missing\\no_reports";}
Config& Config::Get(){static Config config;return config;}
void LogWrite(const char*,const char*,...){}
uint32_t CharacterSpawnGeneration(){return generation;}
bool SecondAlienMayReturn(){return false;}
bool NpcPositionScopeMatches(){return scope;}
unsigned NpcPositionCapture(NpcPositionActor* out,unsigned capacity){clockMs+=captureAdvanceMs;captureAdvanceMs=0;for(unsigned i=0;i<(std::min)(captureCount,capacity);++i)out[i]=nativeActors[i];return captureCount;}
}

void NativeDispatchAndReplay(){
    using namespace aimp;
    {Fixture f;const unsigned before=npc_replica_test::submissions;
        const auto packet=f.HostRow();assert(Deliver(f.client,packet));
        assert(npc_replica_test::submissions==before+1&&npc_replica_test::actor.id==12&&npc_replica_test::frame.incarnation==3);
        assert(Deliver(f.client,packet)&&npc_replica_test::submissions==before+1);
        assert(Deliver(f.host,f.ClientRow())&&npc_replica_test::submissions==before+1); // Feedback never drives host AI.
    }
    Fixture f;Use(f.client);NpcPositionChannelReset();
    NpcPositionChannelTick(2,nullptr,0);Save(f.client);
    Use(f.client);localReplay={};localReplay.replaying=true;localReplay.started=clockMs;
    localReplay.authorityNonce=991;localReplay.durationMs=1000;positionStorage.nextCapture=clockMs;
    for(unsigned i=0;i<3;++i){np::State s;s.epoch={1,2,1,1};s.path=f.client.actors[0].path;s.sequence=i+1;s.incarnation=3;s.health=6400;s.root[0]=s.physics[0]=float(i);
        auto packet=EncodeState(ReplayHost,2,false,s);localReplay.records.push_back({i*100,packet.bytes});}
    const auto before=npc_replica_test::submissions;packets.clear();
    NpcPositionChannelTick(2,nullptr,0);Save(f.client);
    assert(npc_replica_test::submissions==before+1&&localReplay.framesAccepted==1&&packets.empty());
    // Skip obsolete samples after a hitch, applying only newest due input.
    clockMs+=210;Tick(f.client,2,nullptr,0);assert(localReplay.framesDecoded==3&&localReplay.framesAccepted==2);
    assert(localReplay.framesCoalesced==1&&!localReplay.framesExpired&&!localReplay.framesRefused&&!localReplay.framesRetired);
    assert(npc_replica_test::submissions==before+2&&npc_replica_test::frame.root[0]==2&&packets.empty());
    const auto resets=npc_replica_test::resets;uint64_t actualPeer=1;Tick(f.client,1,&actualPeer,1);
    assert(!localReplay.replaying&&localReplay.error=="real_peer_joined_during_replay"&&npc_replica_test::resets>resets);
    localReplay={};
    std::puts("NPC native routing/replay: authority-only submit, identity mapping, duplicate rejection, timed replay/hitch skip and real-peer exclusion PASS (native boundary doubled)");
}


void NativeFaultIngress(){
    using namespace aimp;
    Fixture f;Use(f.client);NpcPositionChannelReset();NpcPositionChannelTick(2,nullptr,0);
    localReplay={};localReplay.replaying=true;localReplay.faults=true;localReplay.started=clockMs;
    localReplay.authorityNonce=1191;localReplay.durationMs=23000;positionStorage.nextCapture=clockMs;
    const unsigned times[]={350,650,1000,20100,22150};
    for(unsigned i=0;i<5;++i){np::State s;s.epoch={1,2,1,1};s.path=f.client.actors[0].path;s.sequence=i+1;s.incarnation=3;s.health=6400;s.sampleTimeMs=times[i];s.root[0]=s.physics[0]=float(i);
        auto packet=EncodeState(ReplayHost,2,false,s);localReplay.records.push_back({times[i],packet.bytes});}
    const auto start=clockMs,before=npc_replica_test::submissions;packets.clear();
    NpcPositionChannelTick(2,nullptr,0);Save(f.client);
    clockMs=start+350;Tick(f.client,2,nullptr,0);
    assert(npc_replica_test::submissions==before+1&&localReplay.faultDuplicates==1);
    clockMs=start+650;Tick(f.client,2,nullptr,0);
    assert(npc_replica_test::submissions==before+2&&localReplay.faultOldPackets==1);
    clockMs=start+1000;Tick(f.client,2,nullptr,0);
    assert(npc_replica_test::submissions==before+2&&localReplay.faultDropped==1);
    clockMs=start+20100;Tick(f.client,2,nullptr,0);
    assert(npc_replica_test::submissions==before+2&&localReplay.outageFrames==1);
    clockMs=start+22150;Tick(f.client,2,nullptr,0);
    assert(npc_replica_test::submissions==before+3&&localReplay.framesAccepted==3&&packets.empty());
    assert(f.client.state.stats.rejected>=2);Use(f.client);NpcPositionReplayStop();localReplay={};
    std::puts("NPC fault ingress: duplicates/old states cannot reach native adapter; loss/outage suppress delivery; newest state resumes through production receiver PASS");
}

void OfflineReplayWithoutSteam(){
    using namespace aimp;
    Endpoint offline{0,7};offline.actors[0]=Actor(7,12);Use(offline);NpcPositionChannelReset();NpcPositionChannelTick(0,nullptr,0);
    localReplay={};localReplay.replaying=true;localReplay.started=clockMs;localReplay.authorityNonce=2191;localReplay.durationMs=1000;positionStorage.nextCapture=clockMs;
    np::State s;s.epoch={1,2,1,1};s.path=offline.actors[0].path;s.sequence=1;s.incarnation=3;s.health=6400;
    auto packet=EncodeState(ReplayHost,0,false,s);localReplay.records.push_back({0,packet.bytes});packets.clear();
    const auto before=npc_replica_test::submissions;NpcPositionChannelTick(0,nullptr,0);
    assert(positionStorage.stats.self==ReplayHost-1&&positionStorage.stats.host==ReplayHost&&positionStorage.stats.boundPeers==1);
    assert(npc_replica_test::submissions==before+1&&localReplay.framesAccepted==1&&packets.empty());
    NpcPositionReplayStop();localReplay={};NpcPositionChannelTick(0,nullptr,0);assert(positionStorage.stats.host==0);
}
void ReentrantHandshakeClock(){
    using namespace aimp;
    for(uint32_t start:{100u,0xfffffff8u}){
        clockMs=start;Endpoint offline{0,7};offline.actors[0]=Actor(7,12);Use(offline);
        NpcPositionChannelReset();NpcPositionChannelTick(0,nullptr,0);
        localReplay={};localReplay.prepared=true;localReplay.authorityNonce=2193;
        positionStorage.nextCapture=positionStorage.nextHello=clockMs;
        // Host selection revokes the old lifetime before capture. Its Hello
        // deadline must remain immediately due even in DWORD's upper half.
        captureAdvanceMs=16;NpcPositionChannelTick(0,nullptr,0);
        auto* peer=PositionFindPeer(ReplayHost);assert(peer&&peer->bound&&peer->handshakeAt==clockMs);
        assert(positionStorage.stats.boundPeers==1);const auto ackAt=peer->handshakeAt;
        // Preserve the real peer-silence expiry (kPeerSilenceMs; previously
        // 5 s), including DWORD tick wrap.
        clockMs=ackAt+aimp::session_timeouts::kPeerSilenceMs;positionStorage.nextHello=clockMs+100000;positionStorage.nextCapture=clockMs;
        NpcPositionChannelTick(0,nullptr,0);assert(peer->bound);
        ++clockMs;positionStorage.nextCapture=clockMs;NpcPositionChannelTick(0,nullptr,0);assert(!peer->bound);
        NpcPositionReplayStop();localReplay={};
    }
}
void PoseReadinessAcrossCadence(){
    using namespace aimp;
    Endpoint host{1,3};host.count=8;clockMs=1000;
    for(unsigned i=0;i<8;++i){host.actors[i]=Actor(3,100+i);host.actors[i].path.ids[3]+=i;}
    npc_pose_test::capture=[](const NpcPositionActor& actor,avatar::Frame& frame,uint64_t& rig,uint32_t& sampled,float* physics){
        frame={};frame.health=actor.health;rig=1;sampled=1000;
        frame.bones.count=frame.bones.sequence=frame.bones.hash[0]=1;
        std::copy(actor.root,actor.root+3,frame.root);if(physics)std::copy(actor.physics,actor.physics+3,physics);return true;
    };
    Tick(host);assert(host.state.stats.poseSources==8);
    for(auto& peer:host.state.peers)if(peer.id)peer.bound=true;
    clockMs+=50;Tick(host);assert(host.state.stats.poseSources==8);
    for(unsigned i=0;i<8;++i)assert(!host.state.poses[i].valid); // Already sampled, no duplicate emission.
    Use(host);npc_replica_test::available=true;assert(NpcPositionChannelBootstrapReady(1,3));
    npc_pose_test::capture=nullptr;clockMs+=250;Tick(host);Use(host);
    assert(!host.state.stats.poseSources&&!NpcPositionChannelBootstrapReady(1,3));
    npc_replica_test::available=false;
}
aimp::NpcReplicaNativeSnapshot bootstrapNative;
aimp::NativeHealthSyncSnapshot bootstrapHealth;
bool bootstrapQueryFresh=false;uint32_t bootstrapQueryCalls=0,bootstrapQueryExcludedId=0;
void ClientGameplayQueryReadiness(){
    using namespace aimp;
    Fixture f;Use(f.client);auto& x=positionStorage;auto* peer=PositionFindPeer(1);assert(peer&&peer->bound);
    x.count=x.stats.localActors=8;x.stats.boundPeers=1;x.stats.scopeReady=true;
    bootstrapNative={};bootstrapHealth={};bootstrapNative.headingAvailable=bootstrapNative.movingHeadingAvailable=true;
    // The host roster names every NPC it streams by script pair and species.
    peer->hostRoster={};peer->hostRoster.epoch=peer->epoch;peer->hostRoster.revision=1;peer->hostRoster.count=8;peer->haveRoster=true;
    for(unsigned i=0;i<8;++i){
        x.actors[i]=Actor(f.client.gen,12+i);x.actors[i].path.ids[3]+=i;
        x.actors[i].kind=2;x.actors[i].leaf=0xB360341C;x.actors[i].parent=0x100+i;peer->hostRoster.entries[i]={0xB360341C,0x100+i,3+i,2};
        auto& n=bootstrapNative.rows[i];n.path=x.actors[i].path;n.id=x.actors[i].id;n.generation=f.client.gen;
        n.active=n.owned=true;n.appliedSamples=1;
        auto& h=bootstrapHealth.rows[i];h.path=n.path;h.id=n.id;h.generation=n.generation;h.active=true;
        h.authority=1;h.epoch=peer->epoch;h.appliedRevision=1;
    }
    npc_replica_test::read=[](){return bootstrapNative;};native_health_test::read=[](){return bootstrapHealth;};
    npc_pose_test::gameplayReady=[](const NpcPositionActor& actor,const npc_snapshot::Binding& binding){
        ++bootstrapQueryCalls;return bootstrapQueryFresh&&actor.id!=bootstrapQueryExcludedId&&binding.object==npc_pose_wire::PathKey(actor.path);
    };
    bootstrapQueryFresh=true;bootstrapQueryCalls=bootstrapQueryExcludedId=0;
    assert(!NpcPositionChannelBootstrapReady(1,f.client.gen)&&!bootstrapQueryCalls); // No admitted pose lifetime.
    for(unsigned i=0;i<8;++i){np::State s;s.epoch=peer->epoch;s.path=x.actors[i].path;s.incarnation=3+i;
        peer->poses[i].binding=npc_pose_wire::Binding(s,1);peer->poses[i].receiver=std::make_unique<npc_pose_wire::Receiver>();}
    bootstrapQueryFresh=false;assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
    bootstrapQueryFresh=true;bootstrapQueryExcludedId=15;assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
    bootstrapQueryExcludedId=0;bootstrapQueryCalls=0;assert(NpcPositionChannelBootstrapReady(1,f.client.gen)&&bootstrapQueryCalls==8);
    const auto original=peer->poses[0].binding;peer->poses[0].binding.session++;
    bootstrapQueryCalls=0;assert(!NpcPositionChannelBootstrapReady(1,f.client.gen)&&bootstrapQueryCalls==7);   // the others are still asked
    peer->poses[0].binding=original;peer->poses[0].binding.object++;
    assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
    peer->poses[0].binding=original;
    // One actor that never becomes ready: asked for StragglerWaitMs, then the friend is admitted without it. With nobody
    // ready it takes twice as long, and an interruption starts the wait over. Bodies are not waited for at all.
    bootstrapQueryExcludedId=15;stragglers={};const auto began=clockMs;
    for(clockMs=began;clockMs<began+StragglerWaitMs;clockMs+=500)assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
    assert(NpcPositionChannelBootstrapReady(1,f.client.gen));
    clockMs+=2500;assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
    bootstrapQueryFresh=false;stragglers={};{const auto from=clockMs;
        for(;clockMs<from+2*StragglerWaitMs;clockMs+=500)assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
        assert(NpcPositionChannelBootstrapReady(1,f.client.gen));}
    {uint32_t alive[8];stragglers={};for(unsigned i=0;i<8;++i){alive[i]=x.actors[i].health;x.actors[i].health=0;}
        assert(NpcPositionChannelBootstrapReady(1,f.client.gen));
        x.actors[0].health=alive[0];assert(!NpcPositionChannelBootstrapReady(1,f.client.gen));
        for(unsigned i=0;i<8;++i)x.actors[i].health=alive[i];}
    bootstrapQueryFresh=true;bootstrapQueryExcludedId=0;stragglers={};assert(NpcPositionChannelBootstrapReady(1,f.client.gen));
    npc_replica_test::read=nullptr;native_health_test::read=nullptr;npc_pose_test::gameplayReady=nullptr;
}
uint32_t capturedPoseTick=0;
void PosePublicationAfterPoll(){
    using namespace aimp;
    Fixture f;f.host.actors[0].maxHealth=6400;f.host.actors[0].root[0]=f.host.actors[0].physics[0]=7;
    clockMs=2000;const auto first=f.HostRow();assert(Deliver(f.client,first));
    assert(f.host.state.poses[0].lastMotionMs==2000&&!f.host.state.poses[0].lastPoseMs);
    // The native worker publishes after this poll but GetTickCount has not
    // advanced. It is a new evaluated sample, despite equal movement time.
    capturedPoseTick=2000;
    npc_pose_test::capture=[](const NpcPositionActor& actor,avatar::Frame& frame,uint64_t& rig,uint32_t& sampled,float* physics){
        frame={};frame.health=actor.health;rig=1;sampled=capturedPoseTick;
        frame.bones.count=frame.bones.sequence=frame.bones.hash[0]=1;
        frame.root[0]=1;if(physics){physics[0]=1;physics[1]=physics[2]=0;}return true;
    };
    clockMs=2050;auto packet=f.HostRow();np::State movement;assert(np::Decode(false,packet.bytes.data(),packet.bytes.size(),movement));
    assert(movement.sampleTimeMs==2050&&movement.root[0]==7&&Deliver(f.client,packet));
    assert(f.host.state.poses[0].valid&&!f.host.state.poses[0].motionFromPose&&f.host.state.poses[0].lastPoseMs==2000);
    Use(f.host);npc_snapshot::Frame pose;assert(PositionPoseFrame(0,movement,pose)&&pose.hostTick==2000&&pose.presentation.root[0]==1);
    clockMs=2100;packet=f.HostRow();assert(Deliver(f.client,packet));assert(!f.host.state.poses[0].valid);
    // A newly observed native pose older than the most recent movement still
    // travels at its actual timestamp; it cannot rewind movement/root state.
    capturedPoseTick=2075;clockMs=2150;packet=f.HostRow();assert(np::Decode(false,packet.bytes.data(),packet.bytes.size(),movement));
    assert(movement.sampleTimeMs==2150&&movement.root[0]==7&&Deliver(f.client,packet));
    Use(f.host);assert(PositionPoseFrame(0,movement,pose)&&pose.hostTick==2075&&pose.presentation.root[0]==1);
    assert(!positionStorage.poses[0].motionFromPose&&positionStorage.poses[0].lastPoseMs==2075);
    npc_pose_test::capture=nullptr;
}
void ReplayPoseIndependentOfMovement(){
    using namespace aimp;
    clockMs=100;Endpoint endpoint{0,7};endpoint.actors[0]=Actor(7,12);Use(endpoint);NpcPositionChannelReset();NpcPositionChannelTick(0,nullptr,0);
    // The native lifetime is what refuses a body to another incarnation while its first life has not ended (npc_lifecycle_native.cpp
    // Enroll, test_npc_lifecycle_native.cpp); the wire receiver alone takes a later one since script pairs can live again.
    static uint32_t bodyLife;bodyLife=0;
    npc_lifecycle_test::enroll=[](uint64_t,uint64_t,const np::Epoch&,const NpcPositionActor&,uint32_t incarnation){
        if(!bodyLife)bodyLife=incarnation;return bodyLife==incarnation;};
    localReplay={};localReplay.replaying=true;localReplay.started=clockMs;localReplay.authorityNonce=3191;localReplay.durationMs=2000;
    const auto row=[&](uint32_t at,uint32_t sequence,uint32_t incarnation,bool withPose,uint32_t poseTick=0){
        np::State s;s.epoch={1,2,1,1};s.path=endpoint.actors[0].path;s.sequence=sequence;s.incarnation=incarnation;
        s.health=6400;s.sampleTimeMs=at;s.root[0]=s.physics[0]=float(sequence);
        npc_replay::Record r;r.at=at;r.bytes=EncodeState(ReplayHost,0,false,s).bytes;
        if(withPose){npc_snapshot::Frame frame;frame.binding=npc_pose_wire::Binding(s,npc_pose_test::RigKey());frame.hostTick=poseTick?poseTick:at;frame.maxHealth=6400;
            frame.presentation.health=6400;frame.presentation.root[0]=float(sequence);frame.presentation.bones.count=frame.presentation.bones.hash[0]=1;
            frame.presentation.bones.sequence=sequence;r.pose.resize(npc_snapshot::MaxBytes);
            const auto n=npc_snapshot::Encode(frame,r.pose.data(),r.pose.size());assert(n);r.pose.resize(n);}
        return r;
    };
    localReplay.records.push_back(row(100,1,3,true));localReplay.records.push_back(row(150,2,3,false));
    NpcPositionChannelTick(0,nullptr,0);clockMs=280;NpcPositionChannelTick(0,nullptr,0);
    auto* peer=PositionFindPeer(ReplayHost);assert(peer&&peer->bound);np::State movement;
    assert(peer->receiver.Read(endpoint.actors[0].path,clockMs,movement)&&movement.sequence==2&&movement.sampleTimeMs==150);
    npc_snapshot::Frame pose;assert(peer->poses[0].receiver&&peer->poses[0].receiver->Read(clockMs,pose));
    assert(pose.hostTick==100&&pose.presentation.bones.sequence==1&&pose.presentation.root[0]==1);
    // Production fragment reassembly received the retained source frame. The
    // absent native pose double returns false: this does not claim application.
    assert(positionStorage.stats.poseReceived>0&&positionStorage.stats.poseQueued==0);
    const auto received=positionStorage.stats.poseReceived;
    localReplay.records.push_back(row(250,3,3,true));localReplay.records.push_back(row(600,4,3,false));
    clockMs=800;NpcPositionChannelTick(0,nullptr,0);assert(positionStorage.stats.poseReceived==received); // Old due pose expires.
    localReplay.records.push_back(row(750,5,3,true));localReplay.records.push_back(row(800,6,4,false));
    clockMs=950;NpcPositionChannelTick(0,nullptr,0);assert(positionStorage.stats.poseReceived==received); // Never relabel incarnation3 as4.
    assert(peer->receiver.Read(endpoint.actors[0].path,clockMs,movement)&&movement.incarnation==3); // Explicit enrollment does not inherit incarnation4.
    localReplay.records.push_back(row(900,7,4,true,700));localReplay.records.push_back(row(950,8,4,false));
    clockMs=1150;NpcPositionChannelTick(0,nullptr,0);assert(positionStorage.stats.poseReceived==received);
    // A pose200ms old when recorded plus150ms replay delay is stale, even
    // though its enclosing row and its delta from newest motion are <=250ms.
    auto staleMotion=row(1400,9,4,false);np::Put(staleMotion.bytes.data()+104,1100,4);
    localReplay.records.push_back(std::move(staleMotion));const auto accepted=localReplay.framesAccepted;
    clockMs=1600;NpcPositionChannelTick(0,nullptr,0);assert(localReplay.framesAccepted==accepted);
    // Fresh delivery cannot renew a movement sample already old at capture.
    NpcPositionReplayStop();localReplay={};npc_lifecycle_test::enroll=nullptr;
}
// Host captures of the fixture rig: one root bone turning by streamAngle.
uint32_t streamSampled=0;float streamAngle=0;
bool StreamCapture(const aimp::NpcPositionActor& actor,aimp::avatar::Frame& frame,uint64_t& rig,uint32_t& sampled,float* physics){
    frame={};frame.health=actor.health;rig=aimp::npc_pose_test::RigKey();sampled=streamSampled;
    frame.bones.count=frame.bones.sequence=frame.bones.hash[0]=1;
    frame.bones.model[0].q[1]=std::sin(streamAngle*.5f);frame.bones.model[0].q[3]=std::cos(streamAngle*.5f);
    std::copy(actor.root,actor.root+3,frame.root);if(physics)std::copy(actor.physics,actor.physics+3,physics);return true;
}
void PoseStreamHostToClient(){
    using namespace aimp;
    Fixture f;Config::Get().npcPoseRate=true;testRemote={};npc_pose_test::capture=StreamCapture;npc_pose_test::submitted=0;
    f.host.actors[0].maxHealth=6400;
    clockMs=3000;streamSampled=clockMs;streamAngle=0;packets.clear();Tick(f.host);
    auto state=Take(2,np::StateMagic);auto pose=Take(2,npc_pose_wire::Magic);
    // One self-contained unreliable datagram per pose, whatever the rig size.
    assert(pose.mode==P2PSend::UnreliableNoDelay&&pose.bytes.size()<=1200&&!Has(2,npc_pose_wire::Magic));
    assert(f.host.state.stats.poseSent==1&&f.host.state.stats.poseBytes==pose.bytes.size()&&f.host.state.stats.poseLastBytes==pose.bytes.size());
    npc_pose_wire::Header h;assert(npc_pose_wire::Peek(pose.bytes.data(),pose.bytes.size(),h)&&h.periodMs==50&&h.count==1&&h.incarnation==3);
    // A pose before its movement row has no admitted lifetime to join.
    const auto early=f.client.state.stats.poseRejected;assert(Deliver(f.client,pose)&&f.client.state.stats.poseRejected==early+1);
    assert(Deliver(f.client,state)&&Deliver(f.client,pose));
    assert(npc_pose_test::submitted==1&&npc_pose_test::lastSubmitPeriodMs==50&&f.client.state.stats.poseReceived==1);
    assert(f.client.state.stats.poseBytesReceived==pose.bytes.size());
    // The same datagram again is stale: never accepted twice.
    const auto rejected=f.client.state.stats.poseRejected;
    assert(Deliver(f.client,pose)&&f.client.state.stats.poseRejected==rejected+1&&npc_pose_test::submitted==1);
    // Corruption anywhere is refused by the checksum, before the receiver.
    for(size_t at:{size_t(8),size_t(40),size_t(60),pose.bytes.size()-1}){auto bad=pose;bad.bytes[at]^=4;
        const auto before=f.client.state.stats.poseRejected;assert(Deliver(f.client,bad)&&f.client.state.stats.poseRejected==before+1);}
    assert(npc_pose_test::submitted==1);
    // A client without this rig under the host's key refuses before decoding.
    clockMs+=50;streamSampled=clockMs;packets.clear();Tick(f.host);state=Take(2,np::StateMagic);pose=Take(2,npc_pose_wire::Magic);
    npc_pose_test::rigAvailable=false;Use(f.client);positionStorage.poseRigs.clear();positionStorage.poseRigUse.clear();Save(f.client);
    assert(Deliver(f.client,state)&&Deliver(f.client,pose)&&f.client.state.stats.poseNoRig==1&&npc_pose_test::submitted==1);
    npc_pose_test::rigAvailable=true;assert(Deliver(f.client,pose)&&npc_pose_test::submitted==2); // the rig is pinned now
    // The host never sends without its own rig under the capture's key.
    clockMs+=200;streamSampled=clockMs;npc_pose_test::rigAvailable=false;
    Use(f.host);positionStorage.poseRigs.clear();positionStorage.poseRigUse.clear();Save(f.host);
    packets.clear();Tick(f.host);assert(!Has(2,npc_pose_wire::Magic)&&f.host.state.stats.poseNoRig==1);
    npc_pose_test::rigAvailable=true;npc_pose_test::capture=nullptr;
}
void PoseCadence(){
    using namespace aimp;
    Fixture f;Config::Get().npcPoseRate=true;npc_pose_test::capture=StreamCapture;streamAngle=0;npc_pose_test::submitted=0;
    f.host.actors[0].maxHealth=6400;
    testRemote={};testRemote.active=testRemote.rootValid=true;testRemote.root[0]=50; // the client player 50 m away
    const auto run=[&](unsigned ticks,float spin){std::vector<uint32_t> periods;
        for(unsigned t=0;t<ticks;++t){clockMs+=50;streamSampled=clockMs;streamAngle+=spin;packets.clear();Tick(f.host);
            const auto sent=packets;
            for(const auto& p:sent){if(p.to!=2)continue;
                if(np::Get(p.bytes.data(),4)==npc_pose_wire::Magic){npc_pose_wire::Header h;assert(npc_pose_wire::Peek(p.bytes.data(),p.bytes.size(),h));
                    periods.push_back(h.periodMs);const auto before=npc_pose_test::submitted;
                    assert(Deliver(f.client,p)&&npc_pose_test::submitted==before+1&&npc_pose_test::lastSubmitPeriodMs==h.periodMs);}
                else Deliver(f.client,p);}}
        return periods;};
    clockMs=5000;
    // Far and idle: the first pose at once (fresh binding), then 2.5 Hz.
    auto periods=run(40,0);assert(periods.size()>=5&&periods.size()<=7&&periods.front()==50);
    for(size_t i=1;i<periods.size();++i)assert(periods[i]==400);
    assert(f.host.state.stats.poseSkipped>=30);
    // Far and moving (2.9 deg per capture): 5 Hz.
    periods=run(40,.05f);assert(periods.size()>=9&&periods.size()<=11);for(auto p:periods)assert(p==200);
    // Near and moving: every capture (20 Hz); near and idle: 5 Hz.
    testRemote.root[0]=5;periods=run(20,.05f);assert(periods.size()==20);for(auto p:periods)assert(p==50);
    periods=run(40,0);assert(periods.size()>=9&&periods.size()<=11&&periods.back()==200);
    // Hidden backstage: the far idle rate even next to the player.
    Use(f.host);positionStorage.actors[0].hidden=true;Save(f.host);f.host.actors[0].hidden=true;
    periods=run(40,0);assert(periods.size()>=4&&periods.size()<=7&&periods.back()==400);
    f.host.actors[0].hidden=false;
    // A new client epoch gets the next capture at once.
    Use(f.host);for(auto& source:positionStorage.poses)source.sentOnce=false;Save(f.host);
    periods=run(1,0);assert(periods.size()==1&&periods[0]==50);
    // [net] npc_pose_rate=0: every capture at 20 Hz, as before.
    Config::Get().npcPoseRate=false;periods=run(20,0);assert(periods.size()==20);for(auto p:periods)assert(p==50);
    Config::Get().npcPoseRate=true;npc_pose_test::capture=nullptr;testRemote={};
}
void ReplayBootstrapIdentity(){
    using namespace aimp;
    generation=6;replayBootstrap={};testBootstrap={};testBootstrapGates={};
    const NpcReplicaBootstrapKey key{ReplayHost,41,42,1,6,true};
    assert(NpcReplicaBootstrapBegin(key));
    replayBootstrap={key,GetCurrentProcessId(),100,true,false};
    assert(NpcPositionReplayBootstrapActive()&&!NpcPositionReplayBootstrapFailed());
    assert(!NpcPositionReplayBootstrapIdle()&&!NpcPositionReplayBootstrapCommit());
    testBootstrap.expected=testBootstrap.held=8;testBootstrapGates.actors=8;
    assert(!NpcPositionReplayBootstrapIdle());
    --generation;assert(!NpcPositionReplayBootstrapWorldReady()&&!testBootstrap.worldReady);++generation;
    const auto process=replayBootstrap.process;++replayBootstrap.process;
    assert(!NpcPositionReplayBootstrapWorldReady()&&!testBootstrap.worldReady);replayBootstrap.process=process;
    assert(NpcPositionReplayBootstrapWorldReady()&&testBootstrap.worldReady);
    assert(NpcPositionReplayBootstrapIdle());
    testBootstrap.adopted=7;assert(!NpcPositionReplayBootstrapIdle()&&!NpcPositionReplayBootstrapCommit());
    testBootstrap.adopted=8;assert(NpcPositionReplayBootstrapCommit());
    assert(replayBootstrap.committed&&!NpcPositionReplayBootstrapIdle());
    ++testBootstrapKey.hostNonce;
    assert(NpcPositionReplayBootstrapFailed()&&!NpcPositionReplayBootstrapCancel()&&replayBootstrap.active);
    testBootstrapKey=key;assert(NpcPositionReplayBootstrapCancel()&&!replayBootstrap.active);
    assert(!NpcPositionReplayPrimeLoad(100,generation));
}
void FailedSourceRetainsExactRosterDifference(){
    using namespace aimp;
    for(unsigned kind=0;kind<3;++kind){
        localReplay={};Fixture f;
        const auto before=f.host.actors[0];
        localReplay.recording=true;localReplay.sourceStartMs=clockMs;localReplay.generation=f.host.gen;
        if(kind==0)f.host.count=0;
        if(kind==1)++f.host.actors[0].physical;
        // An unadmitted path alone is now left native-local (below); the
        // order diagnostic stays for a capture that is still inconsistent
        // (the admitted path appears twice).
        if(kind==2){f.host.count=3;f.host.actors[1]=f.host.actors[2]=f.host.actors[0];f.host.actors[0]=Actor(3,99);++f.host.actors[0].path.ids[3];}
        ++clockMs;Tick(f.host);
        const auto receipt=localReplay.bindingFailure;
        assert(!localReplay.recording&&NpcPositionReplayRead().failed&&NpcPositionReplayRead().reason=="recording_actor_binding_changed");
        assert(receipt.retained&&receipt.atMs==clockMs&&receipt.previousCount==1&&receipt.currentCount==f.host.count&&receipt.index==0);
        assert(PositionSameBinding(receipt.expected,before)&&receipt.expected.health==6400);
        assert(receipt.observed==(kind!=0));
        if(kind==0)assert(!std::strcmp(receipt.kind,"missing_from_complete_capture")&&!receipt.actual.body);
        if(kind==1)assert(!std::strcmp(receipt.kind,"native_binding_changed")&&receipt.actual.physical==before.physical+1);
        if(kind==2)assert(!std::strcmp(receipt.kind,"capture_order_changed")&&PositionSameBinding(receipt.actual,before));
        std::ostringstream original;PositionBindingFailureJson(original);
        // Later successful capture/stop cannot rewrite the evidence or resume
        // a failed recording; no replacement actor is used for cleanup.
        f.host.count=1;f.host.actors[0]=before;++clockMs;Tick(f.host);NpcPositionRecordStop();
        std::ostringstream after;PositionBindingFailureJson(after);assert(after.str()==original.str()&&!localReplay.recording);
    }
    // An NPC that streams in during recording (a new script pair) takes a new
    // slot without disturbing the admitted ones; it is not a binding failure.
    {localReplay={};Fixture f;const auto before=f.host.actors[0];
        localReplay.recording=true;localReplay.sourceStartMs=clockMs;localReplay.generation=f.host.gen;
        f.host.count=2;f.host.actors[1]=before;f.host.actors[0]=Actor(3,99);++f.host.actors[0].path.ids[3];
        const auto late=f.host.actors[0];++clockMs;Tick(f.host);
        assert(!localReplay.bindingFailure.retained&&localReplay.error!="recording_actor_binding_changed"&&
               f.host.state.stats.untrackedActors==0&&f.host.state.count==2&&PositionSameBinding(f.host.state.actors[0],before)&&
               PositionSameBinding(f.host.state.actors[1],late));
        NpcPositionRecordStop();}
    localReplay={};
}
namespace {
namespace nl=aimp::npc_lifecycle;
struct LifecycleBoundary {
    aimp::NpcLifecycleSourceReceipt source{};
    aimp::NpcLifecycleNativeSnapshot rows[18]{};
    bool haveSource=false,allowSubmit=true;
    unsigned submits=0,queued=0,sourceReads=0,nativeReads=0;
    uint32_t readAdvanceMs=0;
} lifecycle;
void ResetLifecycleBoundary(){
    using namespace aimp; lifecycle={};npc_lifecycle_test::available=npc_lifecycle_test::quiescent=true;
    npc_lifecycle_test::sourceRead=nullptr;npc_lifecycle_test::read=nullptr;npc_lifecycle_test::enroll=nullptr;npc_lifecycle_test::submit=nullptr;
}
void InstallLifecycleBoundary(){
    using namespace aimp;ResetLifecycleBoundary();
    npc_lifecycle_test::sourceRead=[](const NpcPositionActor& actor,NpcLifecycleSourceReceipt& out){
        ++lifecycle.sourceReads;clockMs+=lifecycle.readAdvanceMs;
        if(!lifecycle.haveSource||!np::SamePath(actor.path,lifecycle.source.actor.path))return false;
        out=lifecycle.source;return true;
    };
    npc_lifecycle_test::enroll=[](uint64_t authority,uint64_t observer,const np::Epoch& epoch,const NpcPositionActor& actor,uint32_t incarnation){
        if(!authority||!observer||authority==observer||!epoch.Valid()||!incarnation)return false;
        for(auto& row:lifecycle.rows)if(row.enrolled&&np::SamePath(row.actor.path,actor.path))
            return row.authority==authority&&row.self==observer&&row.epoch==epoch&&row.incarnation==incarnation&&PositionSameBinding(row.actor,actor);
        for(auto& row:lifecycle.rows)if(!row.enrolled){row.actor=actor;row.authority=authority;row.self=observer;row.epoch=epoch;row.incarnation=incarnation;row.enrolled=true;return true;}
        return false;
    };
    npc_lifecycle_test::submit=[](uint64_t authority,const np::Epoch& epoch,const entity_path::Path& path,uint32_t incarnation,uint64_t revision,uint32_t sourceMs){
        ++lifecycle.submits;if(!lifecycle.allowSubmit)return false;
        for(auto& row:lifecycle.rows)if(row.enrolled&&np::SamePath(row.actor.path,path)){
            if(row.authority!=authority||row.epoch!=epoch||row.incarnation!=incarnation||!revision)return false;
            if(row.requestedRevision)return row.requestedRevision==revision&&row.sourceMs==sourceMs&&!row.failed;
            row.requestedRevision=revision;row.sourceMs=sourceMs;row.queuedAt=clockMs;row.pending=true;++lifecycle.queued;return true;
        }return false;
    };
    npc_lifecycle_test::read=[](const entity_path::Path& path,NpcLifecycleNativeSnapshot& out){
        ++lifecycle.nativeReads;clockMs+=lifecycle.readAdvanceMs;
        for(const auto& row:lifecycle.rows)if(row.actor.body&&self!=row.authority&&np::SamePath(row.actor.path,path)){out=row;return true;}return false;
    };
}
Packet EncodeLifecycle(uint64_t from,uint64_t to,const nl::Packet& event){
    Packet packet{from,to,{},aimp::P2PSend::Reliable};packet.bytes.resize(nl::MaxBytes);
    const auto size=nl::Encode(event,packet.bytes.data(),packet.bytes.size());assert(size);packet.bytes.resize(size);return packet;
}
void Omit(Endpoint& endpoint,unsigned index){assert(index<endpoint.count);for(unsigned i=index+1;i<endpoint.count;++i)endpoint.actors[i-1]=endpoint.actors[i];--endpoint.count;}
struct EightLifecycleFixture {
    Endpoint host{1,3},client{2,7};
    np::State sourceRows[8]{};
    EightLifecycleFixture(){
        using namespace aimp;localReplay={};clockMs=100;packets.clear();sendWorks=true;native_health_test::queueAccepted=true;InstallLifecycleBoundary();
        constexpr uint32_t parents[]={0x03B98110,0x096D32DA,0x1D1C6D44,0x399F51C0,0x4A1A783D,0xA401A2F7,0xCBB09D48,0xFA736757};
        host.count=client.count=8;
        for(unsigned i=0;i<8;++i){host.actors[i]=Actor(3,30+i);client.actors[i]=Actor(7,70+i);
            host.actors[i].path.ids[3]=client.actors[i].path.ids[3]=parents[i];host.actors[i].maxHealth=client.actors[i].maxHealth=6400;
            Pair(host.actors[i]);Pair(client.actors[i]);}
        Tick(host);Tick(client);auto ready=Take(1,np::ReadyMagic);assert(Deliver(host,ready));auto ack=Take(2,np::AckMagic);assert(Deliver(client,ack));
        packets.clear();Tick(host);
        for(unsigned i=0;i<8;++i){auto packet=Take(2,np::StateMagic);np::State row;assert(np::Decode(false,packet.bytes.data(),packet.bytes.size(),row));
            for(unsigned j=0;j<8;++j)if(np::SamePath(row.path,host.actors[j].path))sourceRows[j]=row;
            assert(Deliver(client,packet));}
        assert(client.state.stats.nativeQueued==8&&Bound(host)&&Bound(client));packets.clear();
    }
    ~EightLifecycleFixture(){ResetLifecycleBoundary();aimp::localReplay={};}
    Packet Despawn(unsigned index=1){
        using namespace aimp;auto& source=lifecycle.source;source={};source.actor=host.actors[index];
        source.observed=source.completed=source.despawnReturned=source.releaseReturned=source.bodyReturned=true;
        source.revision=91;source.beganMs=clockMs;source.sourceMs=clockMs+50;lifecycle.haveSource=true;
        Omit(host,index);clockMs+=50;packets.clear();Tick(host);
        assert(!host.state.stats.failed&&host.state.count==8&&host.state.stats.localActors==7&&host.state.absent[index]&&Bound(host));
        assert(PositionSameBinding(host.state.actors[index],source.actor));return Take(2,nl::Magic);
    }
};
aimp::NpcLifecycleNativeSnapshot& NativeLifecycle(const aimp::entity_path::Path& path){
    for(auto& row:lifecycle.rows)if(row.enrolled&&np::SamePath(row.actor.path,path))return row;assert(false);return lifecycle.rows[0];
}
void NativeComplete(aimp::NpcLifecycleNativeSnapshot& row){
    row.pending=false;row.absent=row.nativeQueued=row.despawnReturned=row.releaseReturned=row.bodyReturned=true;
    row.pinCalled=row.pinReturned=row.referencesReleased=true;
    row.appliedRevision=row.requestedRevision;row.returnedAt=clockMs;row.queueCalls=1;
}
void LifecycleEightPathTransport(){
    using namespace aimp;EightLifecycleFixture f;const auto original=f.client.actors[1];
    const auto packet=f.Despawn();nl::Packet event;assert(nl::Decode(packet.bytes.data(),packet.bytes.size(),event)&&packet.mode==P2PSend::Reliable);
    assert(event.event.incarnation==31&&event.event.revision==91&&np::SamePath(event.event.path,original.path));
    const auto queued=npc_replica_test::submissions;
    for(unsigned i=0;i<7;++i)assert(Deliver(f.client,Take(2,np::StateMagic)));
    assert(npc_replica_test::submissions==queued+7);packets.clear();
    // A refused native submission must not publish the protocol tombstone.
    lifecycle.allowSubmit=false;const auto received=f.client.state.stats.received;
    assert(Deliver(f.client,packet)&&f.client.state.stats.received==received&&!lifecycle.queued);
    Use(f.client);nl::Event terminal;assert(!PositionFindPeer(1)->lifecycle.Read({event.event.path,event.event.incarnation},terminal));
    lifecycle.allowSubmit=true;assert(Deliver(f.client,packet)&&lifecycle.queued==1);auto& native=NativeLifecycle(original.path);
    const auto firstQueuedAt=native.queuedAt;
    Tick(f.client,1,nullptr,999,false);assert(!Has(1,nl::Magic)); // Receipt/pending is not an Applied ACK.
    clockMs+=100;assert(Deliver(f.client,packet)&&lifecycle.queued==1&&native.queuedAt==firstQueuedAt);
    Tick(f.client,1,nullptr,999,false);assert(!Has(1,nl::Magic));
    const auto nativeSubmits=lifecycle.submits;
    auto reject=[&](const Packet& bad){const auto before=f.client.state.stats.received,rejected=f.client.state.stats.rejected;
        assert(Deliver(f.client,bad)&&f.client.state.stats.received==before&&f.client.state.stats.rejected==rejected+1);};
    auto wrong=event;++wrong.event.revision;reject(EncodeLifecycle(1,2,wrong));
    wrong=event;++wrong.event.sourceMs;reject(EncodeLifecycle(1,2,wrong));
    wrong=event;++wrong.epoch.hostNonce;reject(EncodeLifecycle(1,2,wrong));
    wrong=event;++wrong.event.incarnation;reject(EncodeLifecycle(1,2,wrong));
    wrong=event;++wrong.event.path.ids[2];reject(EncodeLifecycle(1,2,wrong));
    assert(lifecycle.submits==nativeSubmits&&native.queuedAt==firstQueuedAt);
    auto motion=f.sourceRows[1];motion.sequence+=100;motion.sampleTimeMs=clockMs;
    reject(EncodeState(1,2,false,motion));++motion.incarnation;reject(EncodeState(1,2,false,motion));--motion.incarnation;
    const auto poseBefore=f.client.state.stats.poseReceived;reject(EncodePose(1,2,motion,clockMs));assert(f.client.state.stats.poseReceived==poseBefore);
    npc_paired::Packet pair;pair.epoch=event.epoch;pair.event.path=event.event.path;pair.event.incarnation=event.event.incarnation;
    pair.event.eventSequence=1;pair.event.actionRevision=1;pair.event.sampleTimeMs=clockMs;pair.event.descriptorKey=1;pair.event.kindMask=1;
    Packet paired{1,2,{},P2PSend::Reliable};paired.bytes.resize(npc_paired::MaxBytes);
    const auto pairSize=npc_paired::Encode(pair,paired.bytes.data(),paired.bytes.size());assert(pairSize);paired.bytes.resize(pairSize);reject(paired);
    // Original-return/absence proof is conjunctive. No partial native result
    // may acknowledge or reconcile the missing receiver actor.
    for(unsigned missing=0;missing<7;++missing){native.actor=original;NativeComplete(native);
        if(missing==0)native.despawnReturned=false;if(missing==1)native.releaseReturned=false;if(missing==2)native.bodyReturned=false;
        if(missing==3)native.absent=false;if(missing==4)native.queueCalls=0;
        if(missing==5)native.pending=true;if(missing==6)++native.actor.body;
        packets.clear();Tick(f.client,1,nullptr,999,false);assert(!Has(1,nl::Magic));}
    native.actor=original;NativeComplete(native);Omit(f.client,1);packets.clear();Tick(f.client);
    assert(f.client.state.count==8&&f.client.state.stats.localActors==7&&f.client.state.absent[1]&&Bound(f.client));
    assert(PositionSameBinding(f.client.state.actors[1],original));const auto applied=Take(1,nl::Magic);
    nl::Packet ack;assert(nl::Decode(applied.bytes.data(),applied.bytes.size(),ack)&&ack.kind==nl::Kind::Applied&&nl::SameEvent(ack.event,event.event));
    auto wrongAck=ack;++wrongAck.event.revision;const auto hostReceived=f.host.state.stats.received;
    assert(Deliver(f.host,EncodeLifecycle(2,1,wrongAck))&&f.host.state.stats.received==hostReceived);
    assert(Deliver(f.host,applied));Use(f.host);assert(PositionFindPeer(2)->lifecycleAcknowledged[1]==event.event.revision);
    packets.clear();clockMs+=100;Tick(f.host);assert(!Has(2,nl::Magic));const auto continued=npc_replica_test::submissions;
    for(unsigned i=0;i<7;++i)assert(Deliver(f.client,Take(2,np::StateMagic)));
    assert(npc_replica_test::submissions==continued+7&&f.client.state.count==8&&!f.client.state.stats.failed);
}
void LifecycleSourceProofAndReplacement(){
    using namespace aimp;
    for(unsigned failure=0;failure<9;++failure){EightLifecycleFixture f;const auto original=f.host.actors[1];
        lifecycle.haveSource=failure!=0;auto& source=lifecycle.source;source.actor=original;source.revision=91;source.sourceMs=clockMs;
        source.observed=source.completed=source.despawnReturned=source.releaseReturned=source.bodyReturned=true;
        if(failure==1)source.despawnReturned=false;if(failure==2)source.releaseReturned=false;if(failure==3)source.bodyReturned=false;
        if(failure==4)source.pending=true;if(failure==5)source.failed=true;if(failure==6)++source.actor.body;if(failure==7)source.completed=false;
        if(failure==8)++f.host.actors[1].body;else Omit(f.host,1);
        // Recording failure occurs before any write, so an unopened file is
        // deliberate: no successful capture is replaced by a synthetic file.
        localReplay.recording=true;localReplay.started=localReplay.sourceStartMs=clockMs;localReplay.generation=f.host.gen;
        ++clockMs;Tick(f.host);assert(!localReplay.recording&&localReplay.error=="recording_actor_binding_changed");
        assert(localReplay.bindingFailure.retained&&PositionSameBinding(localReplay.bindingFailure.expected,original));
        assert(!Has(2,nl::Magic));
    }
    // Even with a completed despawn receipt, replacement of another retained
    // actor cannot be treated as the ordinary seven-survivor compact capture.
    EightLifecycleFixture f;const auto original=f.host.actors[1];lifecycle.haveSource=true;lifecycle.source.actor=original;
    lifecycle.source.revision=91;lifecycle.source.observed=lifecycle.source.completed=lifecycle.source.despawnReturned=lifecycle.source.releaseReturned=lifecycle.source.bodyReturned=true;
    Omit(f.host,1);++f.host.actors[2].physical;localReplay.recording=true;localReplay.generation=f.host.gen;
    ++clockMs;Tick(f.host);assert(localReplay.error=="recording_actor_binding_changed"&&!Has(2,nl::Magic));
}
void LifecyclePendingRemovalRetainsOriginalSlots(){using namespace aimp;
    {EightLifecycleFixture f;Use(f.host);assert(PositionSourceRosterCanReload());f.Despawn();Use(f.host);
        assert(positionStorage.count==8&&captureCount==7&&PositionSourceRosterCanReload());
        lifecycle.source.bodyReturned=false;assert(!PositionSourceRosterCanReload());lifecycle.source.bodyReturned=true;
        lifecycle.source.failed=true;assert(!PositionSourceRosterCanReload());lifecycle.source.failed=false;
        ++nativeActors[0].physical;assert(!PositionSourceRosterCanReload());}
    {EightLifecycleFixture f;const auto original=f.host.actors[1];auto& source=lifecycle.source;
        lifecycle.haveSource=true;source.actor=original;source.observed=source.pending=source.despawnReturned=true;
        source.revision=91;source.beganMs=clockMs;Omit(f.host,1);packets.clear();++clockMs;Tick(f.host);
        assert(f.host.state.count==8&&f.host.state.stats.localActors==7&&f.host.state.unavailable[1]&&!f.host.state.absent[1]);
        assert(!Has(2,nl::Magic)&&PositionSameBinding(f.host.state.actors[1],original));
        unsigned survivorPackets=0;while(Has(2,np::StateMagic)){Take(2,np::StateMagic);++survivorPackets;}assert(survivorPackets==7);
        clockMs+=100;packets.clear();Tick(f.host);assert(f.host.state.unavailable[1]&&!Has(2,nl::Magic));
        source.pending=false;source.completed=source.releaseReturned=source.bodyReturned=true;source.sourceMs=clockMs;
        ++clockMs;Tick(f.host);assert(f.host.state.absent[1]&&!f.host.state.unavailable[1]&&Has(2,nl::Magic));}
    {EightLifecycleFixture f;const auto packet=f.Despawn();const auto original=f.client.actors[1];
        assert(Deliver(f.client,packet));auto& native=NativeLifecycle(original.path);native.startedAt=clockMs;
        native.nativeQueued=native.despawnReturned=true;native.queueCalls=1;Omit(f.client,1);
        clockMs+=50;packets.clear();Tick(f.client);assert(f.client.state.unavailable[1]&&!f.client.state.absent[1]&&!Has(1,nl::Magic));
        NativeComplete(native);clockMs+=50;Tick(f.client);assert(f.client.state.absent[1]&&!f.client.state.unavailable[1]&&Has(1,nl::Magic));}
    {EightLifecycleFixture f;const auto original=f.host.actors[1];auto& source=lifecycle.source;
        lifecycle.haveSource=true;source.actor=original;source.observed=source.pending=source.despawnReturned=true;
        source.revision=91;source.beganMs=clockMs;Omit(f.host,1);clockMs+=aimp::session_timeouts::kNativeApplicationMs+1;Use(f.host);
        assert(!PositionReconcileRoster(f.host.actors,f.host.count,true));}
    for(unsigned fault=0;fault<3;++fault){EightLifecycleFixture f;const auto original=f.host.actors[1];auto& source=lifecycle.source;
        lifecycle.haveSource=true;source.actor=original;source.observed=source.pending=source.despawnReturned=true;
        source.revision=91;source.beganMs=clockMs;source.reason="retained_native_reason";
        if(fault==0)source.despawnReturned=false;if(fault==1)source.failed=true;if(fault==2)++source.actor.body;
        Omit(f.host,1);localReplay.recording=true;localReplay.generation=f.host.gen;++clockMs;Tick(f.host);
        assert(localReplay.error=="recording_actor_binding_changed"&&localReplay.bindingFailure.retained&&!Has(2,nl::Magic));
        assert(localReplay.bindingFailure.source.reason==source.reason);
        assert(localReplay.bindingFailure.source.failed==source.failed&&localReplay.bindingFailure.source.despawnReturned==source.despawnReturned);
        std::ostringstream json;PositionBindingFailureJson(json);assert(json.str().find("retained_native_reason")!=std::string::npos);}
    for(unsigned fault=0;fault<4;++fault){EightLifecycleFixture f;const auto packet=f.Despawn();const auto original=f.client.actors[1];
        assert(Deliver(f.client,packet));auto& native=NativeLifecycle(original.path);native.startedAt=clockMs;
        native.nativeQueued=native.despawnReturned=true;native.queueCalls=1;
        if(fault==0)native.despawnReturned=false;if(fault==1)native.failed=true;if(fault==2)++native.requestedRevision;
        Omit(f.client,1);clockMs+=fault==3?aimp::session_timeouts::kNativeApplicationMs+1:50;Use(f.client);
        assert(!PositionReconcileRoster(f.client.actors,f.client.count,false));}
}
void LifecycleReplayQueueAndApplication(){
    using namespace aimp;ResetLifecycleBoundary();InstallLifecycleBoundary();clockMs=100;localReplay={};
    Endpoint endpoint{0,7};endpoint.actors[0]=Actor(7,70);Use(endpoint);NpcPositionChannelReset();NpcPositionChannelTick(0,nullptr,0);
    localReplay={};localReplay.replaying=true;localReplay.started=clockMs;localReplay.sourceStartMs=60000;localReplay.authorityNonce=991;
    localReplay.durationMs=1000;positionStorage.nextCapture=clockMs;
    np::State motion;motion.epoch={1,2,1,1};motion.path=endpoint.actors[0].path;motion.sequence=1;motion.incarnation=30;motion.health=6400;motion.sampleTimeMs=60000;
    localReplay.records.push_back({0,EncodeState(ReplayHost,0,false,motion).bytes});
    auto record=localReplay.records.front();record.at=100;motion.sequence=2;motion.sampleTimeMs=60100;record.bytes=EncodeState(ReplayHost,0,false,motion).bytes;
    nl::Packet event;event.epoch=motion.epoch;event.event={motion.path,motion.incarnation,91,60100};record.lifecycle=EncodeLifecycle(ReplayHost,0,event).bytes;
    localReplay.records.push_back(record);record.at=150;localReplay.records.push_back(record);
    packets.clear();NpcPositionChannelTick(0,nullptr,0);assert(localReplay.framesAccepted==1&&localReplay.lifecycleQueued==0);
    auto& native=NativeLifecycle(motion.path);assert(native.self==ReplayHost-1);
    clockMs=200;NpcPositionChannelTick(0,nullptr,0);assert(localReplay.lifecycleQueued==1&&localReplay.lifecycleApplied==0&&lifecycle.queued==1&&localReplay.lifecycle[0].submitted);
    const auto queuedAt=native.queuedAt,acceptedAt=localReplay.lifecycle[0].acceptedAt;const auto submits=lifecycle.submits;
    clockMs=250;NpcPositionChannelTick(0,nullptr,0);assert(localReplay.lifecycleQueued==1&&localReplay.lifecycleApplied==0&&lifecycle.submits==submits&&native.queuedAt==queuedAt);
    NativeComplete(native);native.bodyReturned=false;clockMs=300;NpcPositionChannelTick(0,nullptr,0);assert(localReplay.lifecycleApplied==0);
    NativeComplete(native);++native.actor.physical;clockMs=325;NpcPositionChannelTick(0,nullptr,0);assert(localReplay.lifecycleApplied==0);
    native.actor=endpoint.actors[0];
    NativeComplete(native);captureCount=0;clockMs=350;NpcPositionChannelTick(0,nullptr,0);
    assert(localReplay.lifecycleQueued==1&&localReplay.lifecycleApplied==1&&localReplay.lifecycle[0].acceptedAt==acceptedAt&&packets.empty());
    NpcPositionReplayStop();assert(localReplay.lifecycleApplied==1);localReplay={};ResetLifecycleBoundary();
}
void LifecycleReceiverOmissionNeedsProof(){
    for(unsigned failure=0;failure<3;++failure){EightLifecycleFixture f;const auto original=f.client.actors[1];
        const auto packet=f.Despawn();assert(Deliver(f.client,packet));auto& native=NativeLifecycle(original.path);NativeComplete(native);
        if(failure==0)native.bodyReturned=false;if(failure==1)native.absent=false;
        Omit(f.client,1);if(failure==2)++f.client.actors[2].physical;
        packets.clear();++clockMs;Tick(f.client);
        // No false receipt goes out, and the other seven go on.
        assert(!f.client.state.stats.failed&&Bound(f.client)&&(failure==2||!Has(1,nl::Magic)));
        assert(failure==2?!f.client.state.remote[3]:f.client.state.absent[1]);
    }
}
void LifecycleRecordingUsesCompletedCaptureClock(){
    using namespace aimp;EightLifecycleFixture f;
    const auto sourceStart=clockMs;const auto original=f.host.actors[1];
    lifecycle.haveSource=true;auto& source=lifecycle.source;source.actor=original;
    source.observed=source.completed=source.despawnReturned=source.releaseReturned=source.bodyReturned=true;
    source.revision=91;source.beganMs=sourceStart;source.sourceMs=sourceStart+75;
    Omit(f.host,1);
    const auto path=std::filesystem::temp_directory_path()/
        ("aimp-npc-lifecycle-clock-"+std::to_string(GetCurrentProcessId())+".bin");
    localReplay.file.open(path,std::ios::binary|std::ios::trunc);assert(localReplay.file);
    assert(npc_replay::WriteHeader(localReplay.file,sourceStart,GetCurrentProcessId()));
    localReplay.recording=true;localReplay.started=localReplay.sourceStartMs=sourceStart;localReplay.generation=f.host.gen;
    // A real capture can wait for the native phase. Its completed source event
    // must not be placed at the earlier Tick entry time in the recorded file.
    captureAdvanceMs=75;Tick(f.host);
    assert(clockMs==sourceStart+75&&localReplay.error.empty()&&localReplay.framesCaptured==8);
    assert(localReplay.durationMs==75&&f.host.state.absent[1]);
    localReplay.file.flush();assert(localReplay.file);localReplay.file.close();localReplay.recording=false;
    std::ifstream input(path,std::ios::binary);std::vector<npc_replay::Record> rows;std::string error;uint32_t start=0,pid=0;
    assert(npc_replay::Read(input,rows,error,&start,&pid)&&rows.size()==8&&start==sourceStart&&pid==GetCurrentProcessId());
    unsigned tombstones=0;
    for(const auto& row:rows){assert(row.at==75);if(row.lifecycle.empty())continue;
        nl::Packet event;assert(nl::Decode(row.lifecycle.data(),unsigned(row.lifecycle.size()),event));
        assert(np::SamePath(event.event.path,original.path)&&event.event.sourceMs==sourceStart+row.at);++tombstones;}
    assert(tombstones==1);input.close();assert(std::filesystem::remove(path));
}
void LifecyclePublicationIsOneCoherentSnapshot(){
    using namespace aimp;
    const auto pureJson=[](unsigned index){const auto before=clockMs,sourceReads=lifecycle.sourceReads,nativeReads=lifecycle.nativeReads;
        lifecycle.readAdvanceMs=75;std::ostringstream out;PositionLifecycleJson(out,index);lifecycle.readAdvanceMs=0;
        assert(clockMs==before&&lifecycle.sourceReads==sourceReads&&lifecycle.nativeReads==nativeReads);return out.str();};
    {
        EightLifecycleFixture f;Use(f.host);lifecycle.haveSource=true;auto& source=lifecycle.source;source.actor=f.host.actors[1];
        source.observed=source.pending=true;source.revision=91;source.beganMs=clockMs;
        PositionRefreshLifecycleSnapshots();assert(positionStorage.lifecycleSource[1].pending&&!positionStorage.absent[1]);
        const auto pending=pureJson(1);
        // Completion after the last capture is retained natively, but cannot be
        // published as absent beside the still-present roster from that capture.
        source.pending=false;source.completed=source.despawnReturned=source.releaseReturned=source.bodyReturned=true;source.sourceMs=++clockMs;
        PositionRefreshLifecycleSnapshots();assert(pureJson(1)==pending&&positionStorage.lifecycleSource[1].pending);
        Save(f.host);Omit(f.host,1);Tick(f.host);assert(f.host.state.absent[1]&&f.host.state.lifecycleSource[1].completed);
        assert(pureJson(1)!=pending&&positionStorage.lifecycleSource[1].sourceMs==source.sourceMs);
    }
    {
        EightLifecycleFixture f;const auto original=f.client.actors[1];const auto packet=f.Despawn();assert(Deliver(f.client,packet));
        Use(f.client);PositionRefreshLifecycleSnapshots();auto& native=NativeLifecycle(original.path);const auto pending=pureJson(1);
        assert(positionStorage.lifecycleNative[1].pending&&!positionStorage.absent[1]);
        NativeComplete(native);PositionRefreshLifecycleSnapshots();assert(pureJson(1)==pending&&positionStorage.lifecycleNative[1].pending);
        Save(f.client);Omit(f.client,1);++clockMs;Tick(f.client);
        assert(positionStorage.absent[1]&&positionStorage.lifecycleNative[1].absent&&!positionStorage.lifecycleNative[1].pending);
        // Cleanup can close the native owner while preserving the same immutable
        // completed actor receipt; a replacement must not overwrite that cache.
        const auto completed=pureJson(1);++native.actor.physical;native.enrolled=false;native.reason="closed";
        PositionRefreshLifecycleSnapshots();assert(pureJson(1)==completed);
        native.actor=original;PositionRefreshLifecycleSnapshots();
        const auto& closed=positionStorage.lifecycleNative[1];assert(!closed.enrolled&&closed.absent&&closed.appliedRevision==91);
        assert(PositionSameBinding(closed.actor,original)&&!std::strcmp(closed.reason,"closed")&&pureJson(1)!=completed);
    }
}
}
unsigned pairedFaults=0;aimp::npc_paired::Event pairedFault;
bool TakePairedFault(aimp::npc_paired::Event& e){if(!pairedFaults)return false;--pairedFaults;e=pairedFault;return true;}
void PairedFailureRetiresOneEncounter(){
    // A failed grab removes that pairing on both endpoints, not the whole NPC
    // channel: the faulting side sends Abort and retires its encounter; the
    // peer retires the same encounter on receipt. Movement keeps flowing.
    using namespace aimp;Fixture f;pairedFault={};pairedFault.eventSequence=1;pairedFault.actionRevision=7;
    pairedFault.path=f.host.actors[0].path;pairedFault.incarnation=f.host.actors[0].id;pairedFault.descriptorKey=1;pairedFault.kindMask=1;
    pairedFault.victim=npc_paired::Victim::ClientPlayer;pairedFault.phase=npc_paired::Phase::Begin;
    npcPairedTakeFaultTest=&TakePairedFault;npcPairedRemovedTest=0;pairedFaults=1;packets.clear();Tick(f.host);
    assert(!f.host.state.stats.failed&&f.host.state.stats.enabled&&f.host.state.stats.pairedRetired==1&&npcPairedRemovedTest==1&&Bound(f.host));
    const auto abort=Take(2,npc_paired::Magic);npc_paired::Packet sent;
    assert(npc_paired::Decode(abort.bytes.data(),abort.bytes.size(),sent)&&sent.kind==npc_paired::Kind::Abort&&sent.event.actionRevision==7);
    assert(Deliver(f.client,abort)&&!f.client.state.stats.failed&&f.client.state.stats.pairedRetired==1&&npcPairedRemovedTest==2);
    np::State out;assert(Deliver(f.client,f.HostRow())&&Read(f.client,out));
    npcPairedTakeFaultTest=nullptr;npcPairedRemovedTest=0;
}
aimp::npc_paired::Event journalLatest,journalOpen;bool journalHasOpen=false;
bool CaptureJournal(const aimp::NpcPositionActor& a,aimp::npc_paired::Event& e,aimp::npc_paired::Event* open){
    if(!journalLatest.actionRevision||!aimp::npc_position::SamePath(a.path,journalLatest.path))return false;
    e=journalLatest;if(open&&journalHasOpen)*open=journalOpen;return true;
}
// Paired packets to `to`, in send order (all on the reliable ordered lane).
std::vector<aimp::npc_paired::Packet> PairedTo(uint64_t to){
    std::vector<aimp::npc_paired::Packet> out;
    for(auto it=packets.begin();it!=packets.end();){
        if(it->to==to&&it->bytes.size()>=4&&np::Get(it->bytes.data(),4)==aimp::npc_paired::Magic){
            aimp::npc_paired::Packet p;assert(aimp::npc_paired::Decode(it->bytes.data(),it->bytes.size(),p));
            assert(it->mode==aimp::P2PSend::Reliable);out.push_back(p);it=packets.erase(it);
        }else ++it;
    }
    return out;
}
void PairedBeginJournal(){
    // A host grab that began and ended between two channel captures (shorter than
    // one paired send): the capture sees only its End. The client refuses an End
    // of an encounter it never got, so the host must send the journaled Begin
    // first; without one, the End-only state goes out once, not ~8x/s.
    using namespace aimp;using Phase=npc_paired::Phase;
    // 0 journal + open state, 1 journal without one, 2 [npc] paired_begin_journal=0,
    // 3 the capture already sent the Begin (an ordinary grab).
    for(int mode=0;mode<4;++mode){
        Fixture f;Config::Get().npcPairedBeginJournal=mode!=2;
        journalOpen={};journalOpen.eventSequence=4;journalOpen.actionRevision=9;journalOpen.path=f.host.actors[0].path;
        journalOpen.incarnation=f.host.actors[0].id;journalOpen.descriptorKey=1;journalOpen.kindMask=5;
        journalOpen.victim=npc_paired::Victim::ClientPlayer;journalOpen.phase=Phase::Begin;journalOpen.sampleTimeMs=clockMs;
        journalLatest=journalOpen;journalLatest.eventSequence=5;journalLatest.phase=Phase::Ended;journalLatest.end=npc_paired::End::Dead;
        journalHasOpen=mode!=1;npcPairedCaptureTest=&CaptureJournal;
        if(mode==3){
            const auto end=journalLatest;journalLatest=journalOpen;journalHasOpen=false;
            packets.clear();Tick(f.host);auto begun=PairedTo(2);
            assert(begun.size()==1&&begun[0].event.phase==Phase::Begin&&begun[0].event.eventSequence==4);
            journalLatest=end;journalHasOpen=true;clockMs+=100;
        }
        packets.clear();Tick(f.host);auto sent=PairedTo(2);const auto& s=f.host.state.stats;
        if(mode==0){
            assert(sent.size()==2);
            assert(sent[0].kind==npc_paired::Kind::State&&sent[0].event.phase==Phase::Begin&&sent[0].event.eventSequence==4);
            assert(sent[1].kind==npc_paired::Kind::State&&sent[1].event.phase==Phase::Ended&&sent[1].event.eventSequence==5);
            assert(npc_paired::SameAction(sent[0].event,sent[1].event)&&sent[1].event.end==npc_paired::End::Dead);
            assert(s.pairedJournalSent==1&&s.pairedEndOnlySent==0);
        }else{
            assert(sent.size()==1&&sent[0].event.phase==Phase::Ended&&sent[0].event.eventSequence==5);
            assert(s.pairedJournalSent==0&&s.pairedEndOnlySent==(mode==3?0u:1u));
        }
        // Not yet applied: the End is re-sent every 100 ms (the journaled open state
        // never twice); an End-only state the peer must refuse is not re-sent at all.
        for(int k=0;k<5;++k){
            clockMs+=100;packets.clear();Tick(f.host);sent=PairedTo(2);
            if(mode==1)assert(sent.empty());
            else assert(sent.size()==1&&sent[0].event.phase==Phase::Ended&&sent[0].event.eventSequence==5);
        }
        assert(f.host.state.stats.pairedEndOnlySuppressed==(mode==1?5u:0u));
        assert(f.host.state.stats.pairedJournalSent==(mode==0?1u:0u));
        // The client applied the End: nothing more for this action.
        Use(f.host);auto* peer=PositionFindPeer(2);assert(peer);peer->pairs[0].acknowledged=5;Save(f.host);
        clockMs+=100;packets.clear();Tick(f.host);assert(PairedTo(2).empty());
        // The next encounter starts a fresh delivery: its own End-only state goes out once again.
        journalLatest.actionRevision=10;journalLatest.eventSequence=7;journalOpen.actionRevision=10;journalOpen.eventSequence=6;
        clockMs+=100;packets.clear();Tick(f.host);sent=PairedTo(2);
        assert(sent.size()==(mode==1?1u:mode==2?1u:2u)&&sent.back().event.actionRevision==10&&sent.back().event.phase==Phase::Ended);
    }
    npcPairedCaptureTest=nullptr;journalLatest=journalOpen={};Config::Get().npcPairedBeginJournal=true;
}
// A Joe is killed, the level removes its corpse and makes it again from the same script pair (M07 after Cutscene_15). It happened that
// the client's removal failed, the host never streamed the second life and its Joe strangled the friend unseen.
void PairLivesAgain(){
    using namespace aimp;
    {   // Host: a friend that never confirms the end of the first life holds the second one back for kDespawnAckMs at most.
        EightLifecycleFixture f;auto second=f.host.actors[1];second.id=61;second.body+=0x1000;second.physical+=0x1000;
        f.Despawn(1);packets.clear();f.host.actors[f.host.count++]=second;
        clockMs+=100;Tick(f.host);assert(f.host.state.absent[1]&&f.host.state.stats.untrackedActors==1);
        clockMs+=kDespawnAckMs-200;Tick(f.host);assert(f.host.state.absent[1]);
        clockMs+=200;packets.clear();Tick(f.host);
        assert(!f.host.state.absent[1]&&f.host.state.actors[1].id==61&&!f.host.state.stats.untrackedActors&&Has(2,np::RosterMagic));
        bool streamed=false;while(Has(2,np::StateMagic)){auto row=Take(2,np::StateMagic);np::State s;assert(np::Decode(false,row.bytes.data(),row.bytes.size(),s));streamed|=s.incarnation==61;}
        assert(streamed);
    }
    {   // Host: with the confirmation it goes at once. Client: a life no replica holds is confirmed, and its body goes.
        EightLifecycleFixture f;auto second=f.host.actors[1];second.id=61;second.body+=0x1000;second.physical+=0x1000;
        const auto packet=f.Despawn(1);npc_lifecycle_test::holds=false;lifecycle.allowSubmit=false;
        const auto before=npc_lifecycle_test::leftovers;packets.clear();assert(Deliver(f.client,packet)&&Has(1,nl::Magic));
        assert(npc_lifecycle_test::leftovers==before+1&&npc_lifecycle_test::leftoverBody==f.client.actors[1].body);
        assert(Deliver(f.host,Take(1,nl::Magic)));packets.clear();f.host.actors[f.host.count++]=second;clockMs+=100;Tick(f.host);
        assert(!f.host.state.absent[1]&&f.host.state.actors[1].id==61);
        // Client: a late row of the first life stays refused; the corpse in the way of the second one is named again; the new body binds.
        auto late=f.sourceRows[1];late.sequence+=50;late.sampleTimeMs=clockMs;const auto received=f.client.state.stats.received;
        assert(Deliver(f.client,EncodeState(1,2,false,late))&&f.client.state.stats.received==received);
        f.client.actors[1].health=0;clockMs+=100;Tick(f.client);
        for(auto& row:lifecycle.rows)if(row.enrolled&&np::SamePath(row.actor.path,second.path))row.enrolled=false;
        npc_lifecycle_test::enroll=[](uint64_t,uint64_t,const np::Epoch&,const NpcPositionActor& a,uint32_t){return a.health!=0;};
        late.incarnation=61;late.health=6400;late.sampleTimeMs=clockMs;++late.sequence;
        assert(Deliver(f.client,EncodeState(1,2,false,late))&&npc_lifecycle_test::leftovers==before+2);
        const auto corpse=f.client.actors[1];Omit(f.client,1);f.client.state.remote[1]=false;clockMs+=100;Tick(f.client);assert(f.client.state.absent[1]);
        auto body=corpse;body.id=90;body.health=6400;body.body+=0x1000;body.physical+=0x1000;f.client.actors[f.client.count++]=body;
        clockMs+=100;Tick(f.client);assert(!f.client.state.absent[1]&&f.client.state.actors[1].id==90);
        late.sampleTimeMs=clockMs;++late.sequence;assert(Deliver(f.client,EncodeState(1,2,false,late)));
        assert(f.client.state.remote[1]&&f.client.state.bodyLife[1]==61);
        npc_lifecycle_test::holds=true;
    }
}
// The host's Joe has a body here that the ordinary way refuses for ever. A second later it is taken by force, then made anew.
void UnboundIsTakenOver(){
    using namespace aimp;namespace lt=npc_lifecycle_test;
    testBootstrap={};static bool accept;accept=false;Fixture f;lt::enroll=[](uint64_t,uint64_t,const np::Epoch&,const NpcPositionActor&,uint32_t){return accept;};
    const auto run=[](Fixture& g,uint32_t ms){for(uint32_t t=0;t<ms;t+=50){clockMs+=50;g.host.state.peers[0].handshakeAt=g.client.state.peers[0].handshakeAt=clockMs;
        packets.clear();Tick(g.host);const auto sent=packets;for(const auto& p:sent)if(p.to==2)Deliver(g.client,p);Tick(g.client);}};
    const auto dropped=lt::dropped,removed=lt::leftovers;testTakeOvers=0;f.client.state.nextWatch=clockMs;
    run(f,900);assert(testExpectedCount==1&&testExpected[0][0]==f.host.actors[0].leaf&&testExpected[0][1]==f.host.actors[0].parent);
    assert(!f.client.state.remote[0]&&f.client.state.stats.refusedLifecycle&&f.client.state.refusal[0]&&!strcmp(f.client.state.refusal[0],"its body here is busy")&&!testTakeOvers);
    run(f,1000);assert(testTakeOvers==1&&lt::dropped==dropped+1&&lt::leftovers==removed);
    run(f,2500);assert(testTakeOvers==2&&lt::leftovers==removed+1&&lt::leftoverBody==f.client.actors[0].body);
    // It goes, and the pair is made anew after the short wait of one that has lived here.
    const auto parent=f.client.actors[0].parent;f.client.count=0;const auto spawns=lt::spawnRequests;run(f,1000);
    assert(lt::spawnRequests==spawns+1&&lt::spawnParent==parent);
    f.client.count=1;f.client.actors[0].id=77;accept=true;run(f,500);assert(f.client.state.remote[0]&&f.client.state.takeoverRebuilds==1&&f.client.state.takeoverBound==1);
    const auto done=testTakeOvers;run(f,5000);assert(testTakeOvers==done&&lt::leftovers==removed+1);
    // Not while the world stands still, and not away from a scene that is the host's too.
    accept=false;Fixture g;const auto gone=lt::leftovers;g.client.state.nextWatch=clockMs;
    testWorldRuns=false;run(g,5000);assert(testTakeOvers==done);testWorldRuns=true;
    testActivity=true;run(g,8000);assert(testTakeOvers==done+2&&!testTakeOverActivity&&lt::leftovers==gone);
    g.client.actors[0].root[0]=g.client.actors[0].physics[0]=10;run(g,2500);assert(lt::leftovers==gone+1);
    testActivity=false;lt::enroll=nullptr;
}
// The host's hooks refuse the friend as a victim to every NPC its game does not show where it is (npc_unseen_gate.h).
void UnseenNpcIsHarmless(){
    using namespace aimp;namespace ug=npc_unseen_gate;Fixture f;const uintptr_t copy=0xC0B1;const auto body=f.host.actors[0].body;
    ug::friendBody=copy;const auto run=[&](uint32_t ms,bool answer){for(uint32_t t=0;t<ms;t+=50){clockMs+=50;
        f.host.state.peers[0].handshakeAt=clockMs;if(answer){packets.clear();Tick(f.client);const auto row=Take(1,np::FeedbackMagic);assert(Deliver(f.host,row));}
        Tick(f.host);}};
    run(100,false);assert(ug::watching&&ug::Refuses(body,copy)&&!ug::Refuses(body,0x1234)&&!ug::Refuses(copy,copy));
    // The friend's game has a body of the pair at the very spot, but it is not the host's NPC (never taken over): no sight of it.
    for(uint32_t t=0;t<2000;t+=50){clockMs+=50;f.host.state.peers[0].handshakeAt=f.client.state.peers[0].handshakeAt=clockMs;
        packets.clear();Tick(f.client);const auto sent=packets;for(const auto& p:sent)if(p.to==1)Deliver(f.host,p);
        Tick(f.host);assert(ug::Refuses(body,copy));}
    assert(!f.client.state.remote[0]&&Bound(f.client)&&Bound(f.host));
    assert(Deliver(f.client,f.HostRow())&&f.client.state.remote[0]);
    run(400,true);assert(!ug::Refuses(body,copy)&&ug::Refuses(body+0x100,copy));
    run(2000,false);assert(!ug::Refuses(body,copy));run(2000,false);assert(ug::Refuses(body,copy));
    // A body of the pair that stands somewhere else is no sight of it; a corpse is none either.
    f.client.actors[0].root[0]=f.client.actors[0].physics[0]=12;run(1000,true);assert(ug::Refuses(body,copy));
    f.client.actors[0].root[0]=f.client.actors[0].physics[0]=0;f.client.actors[0].health=0;run(1000,true);assert(ug::Refuses(body,copy));
    f.client.actors[0].health=6400;run(500,true);assert(!ug::Refuses(body,copy));
    // A machine that is silent as a whole changes nothing.
    clockMs+=5000;Tick(f.host);assert(!ug::Refuses(body,copy));
    Config::Get().npcUnseenHarmless=false;Tick(f.host);assert(!ug::watching&&!ug::Refuses(body+0x100,copy));Config::Get().npcUnseenHarmless=true;
    Tick(f.host,1,nullptr,0);assert(!ug::watching);ug::friendBody=0;
}
void LateNpcJoinsByPair(){
    // No fixed roster: an NPC of any generic species that appears after
    // admission (a mission spawn) takes a new slot on each endpoint. The host
    // streams it and announces it in its roster; the client binds its own
    // actor of the same script pair as soon as host state arrives. Until then a
    // client-only actor stays native-local and may come and go freely. A
    // changed binding of an enrolled replica still aborts.
    Fixture f;auto extra=Actor(7,50);extra.path.ids[5]^=1;extra.kind=3;extra.leaf=extra.path.ids[5];extra.parent=0x51;
    f.client.actors[1]=extra;f.client.count=2;
    Tick(f.client);assert(!f.client.state.stats.failed&&Bound(f.client)&&f.client.state.count==2&&
        f.client.state.stats.untrackedActors==0&&f.client.state.stats.localActors==2&&!f.client.state.remote[1]);
    // A client-only actor that leaves again is not a replicated lifetime.
    f.client.count=1;clockMs+=100;Tick(f.client);assert(!f.client.state.stats.failed&&f.client.state.absent[1]);
    f.client.count=2;clockMs+=100;Tick(f.client);assert(!f.client.state.stats.failed&&!f.client.state.absent[1]&&f.client.state.count==2);
    // The host actor of that pair appears: new slot, streamed, in the roster.
    auto hostExtra=Actor(3,51);hostExtra.path=extra.path;hostExtra.kind=3;hostExtra.leaf=extra.leaf;hostExtra.parent=extra.parent;
    f.host.actors[1]=hostExtra;f.host.count=2;packets.clear();Tick(f.host);
    assert(!f.host.state.stats.failed&&f.host.state.count==2&&f.host.state.stats.untrackedActors==0);
    assert(f.host.state.stats.rosterCount==2&&f.host.state.stats.rosterRevision);
    unsigned rows=0;bool sawExtra=false;
    while(Has(2,np::StateMagic)){auto row=Take(2,np::StateMagic);np::State decoded;assert(np::Decode(false,row.bytes.data(),row.bytes.size(),decoded));
        sawExtra|=np::SamePath(decoded.path,extra.path)&&decoded.incarnation==51;assert(Deliver(f.client,row));++rows;}
    assert(rows==2&&sawExtra&&f.client.state.remote[1]&&f.client.state.remote[0]);
    auto rosterPacket=Take(2,np::RosterMagic);assert(rosterPacket.mode==aimp::P2PSend::Reliable);
    np::Roster roster;assert(np::DecodeRoster(rosterPacket.bytes.data(),rosterPacket.bytes.size(),roster)&&roster.count==2);
    assert(roster.Find(extra.leaf,extra.parent)>=0&&roster.entries[roster.Find(extra.leaf,extra.parent)].kind==3);
    assert(Deliver(f.client,rosterPacket));Tick(f.client,1,nullptr,999,false);
    assert(f.client.state.stats.hostRosterCount==2&&f.client.state.stats.awaitingLocal==0&&f.client.state.stats.localOnly==0&&f.client.state.stats.replicas==2);
    // A host actor the client lacks is counted, not fatal; a client-only one is released.
    auto hostThird=Actor(3,52);hostThird.path.ids[4]^=7;hostThird.kind=2;hostThird.leaf=hostThird.path.ids[5];hostThird.parent=0x52;
    f.host.actors[2]=hostThird;f.host.count=3;clockMs+=1100;packets.clear();Tick(f.host);
    assert(Deliver(f.client,Take(2,np::RosterMagic)));
    auto clientOnly=Actor(7,53);clientOnly.path.ids[4]^=9;clientOnly.kind=3;clientOnly.leaf=clientOnly.path.ids[5];clientOnly.parent=0x53;
    f.client.actors[2]=clientOnly;f.client.count=3;const auto releases=aimp::testBootstrapReleases;clockMs+=100;Tick(f.client);
    assert(!f.client.state.stats.failed&&f.client.state.stats.awaitingLocal==1&&f.client.state.stats.localOnly==1&&aimp::testBootstrapReleases>releases);
    // After the grace the client asks its own authored entity of that pair to spawn, once.
    const auto spawns=aimp::npc_lifecycle_test::spawnRequests;Tick(f.client,1,nullptr,999,false);
    assert(aimp::npc_lifecycle_test::spawnRequests==spawns);
    clockMs+=3000;Tick(f.client,1,nullptr,999,false);Tick(f.client,1,nullptr,999,false);
    assert(aimp::npc_lifecycle_test::spawnRequests==spawns+1&&aimp::npc_lifecycle_test::spawnLeaf==hostThird.leaf&&
           aimp::npc_lifecycle_test::spawnParent==hostThird.parent);
    ++f.client.actors[0].id;clockMs+=100;Tick(f.client);
    assert(!f.client.state.stats.failed&&!f.client.state.remote[0]&&f.client.state.actors[0].id==f.client.actors[0].id);
}
void HostAlienSpawnOption(){
    // [spawn] alien=1 (host only, off by default): the authored Xenomorph's own
    // spawn is requested once per load, alien_delay_s after the client bound.
    using namespace aimp;Fixture f;auto& c=Config::Get();
    const auto spawns=npc_lifecycle_test::spawnRequests;
    c.spawnAlien=false;clockMs+=10000;Tick(f.host);assert(npc_lifecycle_test::spawnRequests==spawns);
    c.spawnAlien=true;c.spawnAlienDelayS=5;clockMs+=100;Tick(f.host);assert(Bound(f.host)&&npc_lifecycle_test::spawnRequests==spawns);
    clockMs+=4000;Tick(f.host);assert(npc_lifecycle_test::spawnRequests==spawns);
    // Spawn gate, clear entry: no readable player roots here, so a nonzero alien_clear_m waits.
    clockMs+=1500;Tick(f.host);
    assert(npc_lifecycle_test::spawnRequests==spawns&&!testHostHoldLeaf&&!std::strcmp(hostAlienSpawn.state,"waiting_players_clear_of_entry"));
    c.spawnAlienClearM=0;clockMs+=100;Tick(f.host);
    assert(npc_lifecycle_test::spawnRequests==spawns+1&&npc_lifecycle_test::spawnLeaf==authored_alien::Candidate().leaf&&
           npc_lifecycle_test::spawnParent==authored_alien::Candidate().parent);
    // The hold is armed for that pair before the request; nothing is released without a replica.
    assert(testHostHoldLeaf==authored_alien::Candidate().leaf&&testHostHoldParent==authored_alien::Candidate().parent&&
           !hostAlienSpawn.released&&!std::strcmp(hostAlienSpawn.state,"spawn_requested"));
    clockMs+=10000;Tick(f.host);assert(npc_lifecycle_test::spawnRequests==spawns+1&&testHostHoldLeaf);    // once per load, still held
    clockMs+=session_timeouts::kAlienReplicaBindMs;Tick(f.host);
    assert(npc_lifecycle_test::spawnRequests==spawns+1&&testHostHoldLeaf&&!hostAlienSpawn.released);     // no body/replica: stays held
    clockMs+=10000;Tick(f.client,1,nullptr,999,false);assert(npc_lifecycle_test::spawnRequests==spawns+1);  // never a client
    c.spawnAlien=false;Tick(f.host);assert(!testHostHoldLeaf&&!testHostHoldParent);                     // option off: hold cleared
    c.spawnAlienClearM=10;
}
void RosterWire(){
    np::Roster r;r.epoch={1,2,3,4};r.revision=9;r.count=2;r.entries[0]={0xB360341C,0x4727195B,11,2};r.entries[1]={0xB360341C,0xD626D13D,12,3};
    uint8_t bytes[np::RosterMaxBytes];const auto n=np::EncodeRoster(r,bytes,sizeof(bytes));assert(n==np::RosterHeaderBytes+2*np::RosterEntryBytes);
    np::Roster back;assert(np::DecodeRoster(bytes,n,back)&&back.SameEntries(r)&&back.revision==9&&back.epoch==r.epoch);
    auto bad=r;bad.entries[1]=bad.entries[0];bad.entries[1].incarnation=13;assert(!np::EncodeRoster(bad,bytes,sizeof(bytes))); // duplicate pair
    auto alien=r;alien.entries[0].kind=1;assert(np::EncodeRoster(alien,bytes,sizeof(bytes))); // the Alien is a generic NPC
    bad=r;bad.entries[0].kind=0;assert(!np::EncodeRoster(bad,bytes,sizeof(bytes)));   // never a player
    bad=r;bad.revision=0;assert(!np::EncodeRoster(bad,bytes,sizeof(bytes)));
    np::Roster empty;empty.epoch=r.epoch;empty.revision=1;assert(np::EncodeRoster(empty,bytes,sizeof(bytes))==np::RosterHeaderBytes); // zero NPCs is a roster
    const auto full=np::EncodeRoster(r,bytes,sizeof(bytes));
    for(size_t cut=0;cut<full;++cut)assert(!np::DecodeRoster(bytes,cut,back));
    uint8_t copy[np::RosterMaxBytes];std::memcpy(copy,bytes,full);copy[45]^=1;assert(!np::DecodeRoster(copy,full,back)); // manifest
    std::memcpy(copy,bytes,full);copy[np::RosterHeaderBytes+13]=1;assert(!np::DecodeRoster(copy,full,back));
}
int main(){
    // Failed offline assertions must terminate with their diagnostic, not open
    // a modal CRT dialog and turn the failure into a misleading CTest timeout.
    _CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);
    _set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);
    ReplayBootstrapIdentity();FailedSourceRetainsExactRosterDifference();LifecycleEightPathTransport();LifecycleSourceProofAndReplacement();LifecyclePendingRemovalRetainsOriginalSlots();LifecycleReplayQueueAndApplication();LifecycleReceiverOmissionNeedsProof();LifecycleRecordingUsesCompletedCaptureClock();LifecyclePublicationIsOneCoherentSnapshot();
    aimp::native_health_test::queueAccepted=true;OfflineReplayWithoutSteam();ReentrantHandshakeClock();NativeFaultIngress();NativeDispatchAndReplay();BasicAndTelemetry();Rejections();HandshakeRejections();Freshness();TimeoutRebindPreservesTombstones();ReloadsAndReplay();ControlsAndAuthority();ScopeAndIncarnations();PoseReadinessAcrossCadence();ClientGameplayQueryReadiness();PosePublicationAfterPoll();ReplayPoseIndependentOfMovement();
    PoseStreamHostToClient();PoseCadence();
    PairedFailureRetiresOneEncounter();PairedBeginJournal();PairLivesAgain();UnboundIsTakenOver();UnseenNpcIsHarmless();LateNpcJoinsByPair();HostAlienSpawnOption();RosterWire();
    std::puts("npc_position_channel: actual two-endpoint handshake/telemetry/drift, malformed/replay/expiry, reload/authority/scope/incarnation scenarios PASS (transport/native capture simulated)");}

