// Actual WIR1 recorder/replay plus production Tool/Pickup channels (separate
// test translation units). Native boundary doubles expose queue vs readback
// explicitly; this fixture never establishes live game application.
#include <windows.h>
DWORD WorldReplayTestTick();
#define GetTickCount WorldReplayTestTick
#include "../src/net/world_channel_replay.cpp"
#undef GetTickCount
#include <cassert>
#include <filesystem>
#include <cstdio>

namespace fixture {
uint32_t now=1000,generation=7;
std::string directory;
aimp::ToolNativeSnapshot tool;
aimp::PickupNativeSnapshot pickup;
aimp::FullPlayerEquipmentState sourceEquipment;
aimp::FullPlayerEquipmentSnapshot equipment;
aimp::FullPlayerNativeContext context;
aimp::FullPlayerRemoteSnapshot native;
aimp::PlayerChannelAdmissionSnapshot player;
aimp::PlayerChannelReplayStatus playerReplay;
aimp::LoadChannelSnapshot load;
bool scope=true,copy=true,capture=true,terminal=false,toolReferences=false,pickupReferences=false;
bool recordedEquipment=true;
uint32_t observedInitial=4;
unsigned toolSubmitted=0,toolFinished=0,toolRejected=0,pickupAuthorized=0,pickupAcknowledged=0,remoteChecks=0;
uint64_t receiptPeer=0,receiptEpoch=0;uint32_t receiptGeneration=0,receiptRevision=0,receiptKey=0,receiptCount=0;
bool receipt=false;
aimp::tool_wire::LoadKey sourceLoad;
aimp::tool_wire::Epoch sourceOwn,sourceOther;
}
DWORD WorldReplayTestTick(){return fixture::now;}
namespace aimp::level_scope {bool MatchesInstalled(const std::string&){return fixture::scope;}}
namespace aimp {
Config& Config::Get(){static Config value;return value;}
std::string ModuleDir(){return fixture::directory;}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
CheckpointSnapshot CheckpointRead(){CheckpointSnapshot s;s.valid=s.catalogReady=true;s.currentSlot=1;return s;}
LoadChannelSnapshot LoadChannelRead(){return fixture::load;}
PlayerChannelAdmissionSnapshot PlayerChannelAdmissionRead(){return fixture::player;}
PlayerChannelReplayStatus PlayerChannelReplayRead(){return fixture::playerReplay;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::native;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=fixture::context;return fixture::copy;}
bool NativePlayerHealthTerminalDrainActive(){return fixture::terminal;}
uint32_t PlayerChannelInteractionWindowMs(){return 250;} // the peer's movement lease at 20+ fps
bool PlayerChannelAdmitInteraction(uint64_t peer,uint64_t epoch,uint32_t source,uint16_t age,uint32_t now,uint32_t* admitted,uint32_t windowMs){
    if(!windowMs)windowMs=PlayerChannelInteractionWindowMs();
    const uint32_t elapsed=(std::max)(uint32_t(age),now-source);if(admitted)*admitted=elapsed;
    return peer==fixture::player.peer&&epoch==fixture::player.peerEpoch&&elapsed<=windowMs;
}
SteamTransport& SteamTransport::Get(){static SteamTransport transport;return transport;}
bool SteamTransport::Init(){m_selfId=0;return true;}
void SteamTransport::AddPeer(uint64_t id){m_peers.push_back(id);}
void SteamTransport::Shutdown(){m_peers.clear();m_selfId=0;}
bool SteamTransport::Send(uint64_t,const void*,uint32_t,P2PSend){assert(false&&"offline native replay must not send a real packet");return false;}
void LogWrite(const char*,const char*,...){}
bool ToolNativeAvailable(){return true;}
ToolNativeSnapshot ToolNativeRead(){return fixture::tool;}
bool ToolNativeRetireReady(){return !fixture::toolReferences;}
bool ToolNativeArm(const tool_wire::LoadKey& key,const tool_wire::Epoch& own,const tool_wire::Epoch& other,uint64_t){
    fixture::tool.armed=true;fixture::tool.installed=true;fixture::tool.generation=own.generation;
    fixture::sourceLoad=key;fixture::sourceOwn=own;fixture::sourceOther=other;return true;
}
bool ToolNativeOpen(){fixture::tool.open=true;return true;}
bool ToolNativeSubmit(const tool_wire::Packet& p,bool check,bool remote,uint32_t remaining,const char**){
    assert(tool_wire::Valid(p));if(check)assert(!remote&&remaining&&remaining<=250);else assert(remote&&!remaining);
    ++fixture::toolSubmitted;fixture::tool.commit=p;fixture::tool.commit.kind=tool_wire::Kind::Commit;
    fixture::tool.pending=true;return true;
}
bool ToolNativeFinish(const tool_wire::Packet& p){assert(fixture::tool.applied&&!fixture::tool.retiring&&tool_wire::Same(p,fixture::tool.commit));
    ++fixture::toolFinished;fixture::tool.request=fixture::tool.pending=fixture::tool.applied=false;return true;}
bool ToolNativeReject(const tool_wire::Packet&,bool* recovered){if(recovered)*recovered=false;++fixture::toolRejected;fixture::tool.failed=true;return true;}
bool ToolNativeDropAnswered(const tool_wire::Packet&){return false;}
void ToolNativeConfigure(bool){}
std::string ToolNativeStationsJson(){return "\"stations\":[],\"lever\":null,\"watch\":[]";}
void ToolNativeClear(){fixture::tool={};fixture::tool.installed=true;fixture::tool.retiring=fixture::toolReferences;}
bool ToolNativeCloseIdleSource(){auto& n=fixture::tool;
    if(n.failed||n.request||n.pending||n.applied||n.retiring||fixture::toolReferences)return false;
    n.open=n.armed=false;return true;}
bool PickupNativeAvailable(){return true;}
PickupNativeSnapshot PickupNativeRead(){return fixture::pickup;}
bool PickupNativeRetireReady(){return !fixture::pickupReferences;}
bool PickupNativeArm(const pickup_wire::LoadKey&,const pickup_wire::Epoch& own,const pickup_wire::Epoch&,uint64_t){
    fixture::pickup.armed=fixture::pickup.installed=true;fixture::pickup.generation=own.generation;return true;}
bool PickupNativeArmSource(const pickup_wire::LoadKey& key,const pickup_wire::Epoch& own,const pickup_wire::Epoch& peer,uint64_t id,uint32_t start){
    assert(fixture::playerReplay.recording&&fixture::playerReplay.sourceStartMs==start);return PickupNativeArm(key,own,peer,id);}
bool PickupNativeOpen(){fixture::pickup.open=true;return true;}
bool PickupNativeCheck(const pickup_wire::Packet& p,bool remote,uint64_t peer,uint32_t& initial){
    assert(pickup_catalog::Index(p.path)>=0);initial=fixture::observedInitial;
    if(remote){assert(peer==fixture::player.peer);++fixture::remoteChecks;}return true;
}
bool PickupNativeObserve(const entity_path::Path& path,uint32_t key,uint32_t& initial){assert(pickup_catalog::Index(path)>=0&&key);initial=fixture::observedInitial;return true;}
bool PickupNativeAuthorize(uint64_t transaction,bool allowed){assert(allowed&&fixture::pickup.pending&&transaction==fixture::pickup.request.transaction);
    ++fixture::pickupAuthorized;return true;}
bool PickupNativeAcknowledge(uint64_t transaction){assert(fixture::pickup.result&&!fixture::pickup.retiring&&transaction==fixture::pickup.request.transaction);
    ++fixture::pickupAcknowledged;fixture::pickup.pending=fixture::pickup.result=false;return true;}
void PickupNativeClear(){fixture::pickup={};fixture::pickup.installed=true;fixture::pickup.retiring=fixture::pickupReferences;}
bool PickupNativeCloseIdleSource(bool terminalDeath){auto& n=fixture::pickup;
    if(n.pending||n.result||n.retiring||fixture::pickupReferences||
       (n.failed&&(!terminalDeath||!fixture::playerReplay.terminalRecorded||strcmp(n.reason,"pickup_collector_lifetime_changed"))))return false;
    n.open=n.armed=false;return true;}
bool FullPlayerEquipmentCapture(FullPlayerEquipmentState& out,uint32_t,uint32_t){out=fixture::sourceEquipment;return fixture::capture;}
FullPlayerEquipmentSnapshot FullPlayerEquipmentRead(){return fixture::equipment;}
bool PlayerChannelRecordedEquipmentItem(uint32_t revision,uint32_t key,uint32_t count){
    return fixture::recordedEquipment&&revision==fixture::sourceEquipment.revision&&key==41&&
        fixture::sourceEquipment.held.count&&fixture::sourceEquipment.held.items[0].key==key&&
        fixture::sourceEquipment.held.items[0].count==count;
}
bool FullPlayerEquipmentAppliedItem(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision,uint32_t key,uint32_t count){
    return fixture::receipt&&peer==fixture::receiptPeer&&epoch==fixture::receiptEpoch&&generation==fixture::receiptGeneration&&
        revision==fixture::receiptRevision&&key==fixture::receiptKey&&count==fixture::receiptCount;
}
}
namespace fixture {
void Reset(uint32_t tick=1000){
    using namespace aimp;
    toolReferences=pickupReferences=false;WorldChannelReplayStop();
    if(replay.output.is_open())replay.output.close();replay=WorldReplay{};
    ToolChannelReset();PickupChannelReset();SteamTransport::Get().Shutdown();Config::Get()=Config{};
    Config::Get().mode="off";Config::Get().lobbyEnabled=Config::Get().multiplayerAlpha=false;
    now=tick;generation=7;tool={};pickup={};tool.installed=pickup.installed=true;
    sourceEquipment={};equipment={};context={};native={};player={};playerReplay={};load={};
    scope=copy=capture=recordedEquipment=true;terminal=receipt=false;observedInitial=4;
    toolSubmitted=toolFinished=toolRejected=pickupAuthorized=pickupAcknowledged=remoteChecks=0;
    receiptPeer=receiptEpoch=0;receiptGeneration=receiptRevision=receiptKey=receiptCount=0;
}
void RecordBegin(){using namespace aimp;playerReplay.recording=true;playerReplay.sourceStartMs=now;
    assert(!strcmp(WorldChannelRecordStartAt(now),"recording"));assert(WorldChannelReplayRead().recording);}
aimp::tool_wire::Packet ToolRequest(uint64_t transaction=1,unsigned path=0){
    aimp::tool_wire::Packet p;p.load=sourceLoad;p.source=sourceOwn;p.target=sourceOther;p.transaction=transaction;p.sourceMs=now;
    p.path=aimp::tool_catalog::Path(path,aimp::tool_catalog::Node::MechanismLock);return p;
}
aimp::pickup_wire::Packet PickupRequest(uint64_t transaction=1){
    aimp::pickup_wire::Packet p;p.load=sourceLoad;p.source=sourceOwn;p.target=sourceOther;p.transaction=transaction;p.sourceMs=now;
    p.itemKey=41;p.requested=4;p.path=aimp::pickup_catalog::Entries()[0].path;return p;
}
void ToolResult(uint64_t transaction=1,unsigned path=0){using namespace aimp;
    tool.local=ToolRequest(transaction,path);tool.request=true;WorldChannelLocalTick();assert(tool.pending&&!WorldChannelReplayRead().sourceTool);
    ++now;tool.pending=false;tool.applied=true;WorldChannelLocalTick();assert(!tool.request&&!tool.applied);
}
void Seal(){using namespace aimp;++now;assert(!strcmp(WorldChannelRecordStop(),"recorded"));
    assert(!WorldChannelReplayRead().recording&&!WorldChannelReplayRead().failed&&WorldChannelSourceRetired());}
void Player(uint32_t source){using namespace aimp;
    ++generation;now+=1000;player={};player.peer=ReplayPeer;player.localEpoch=51;player.peerEpoch=52;
    // Player replay admits a new synthetic wire namespace (generation 1),
    // independently of the sealed native source generation 7.
    player.generation=generation;player.peerGeneration=1;player.bound=player.physical=player.ready=true;
    player.equipmentLocal=player.equipmentPeer=player.health=true;
    playerReplay={};playerReplay.prepared=playerReplay.baselineReady=true;playerReplay.sourceStartMs=source;
    context={0x400000,0x200000,0x300000,0x4000000,generation,19,1};native={};
    native.active=native.bound=native.baseline=native.constructionAttempted=true;native.peerId=player.peer;
    native.epoch=player.peerEpoch;native.generation=generation;native.actorId=context.id;native.verified=1;
}
void Prepare(uint32_t source){using namespace aimp;Player(source);assert(!strcmp(WorldChannelReplayPrepare(),"prepared"));
    assert(WorldChannelReplayRead().prepared&&WorldChannelReplayRead().baselineReady&&!WorldChannelReplayRead().failed);}
void Run(){using namespace aimp;playerReplay.prepared=false;playerReplay.replaying=true;playerReplay.startedMs=now;
    assert(!strcmp(WorldChannelReplayRunAt(now),"replaying"));}
void Tick(uint32_t elapsed=1){now+=elapsed;aimp::WorldChannelLocalTick();}
void CompleteTool(){tool.pending=false;tool.applied=true;Tick();}
void Receipt(uint32_t revision,uint32_t key,uint32_t count){receipt=true;receiptPeer=player.peer;receiptEpoch=player.peerEpoch;
    receiptGeneration=generation;receiptRevision=revision;receiptKey=key;receiptCount=count;}

void EmptyAndIdentity(){using namespace aimp;
    Reset();const auto source=now;RecordBegin();now+=100;Seal();uint32_t clock=0;
    assert(WorldChannelRecordingSource(clock)&&clock==source);
    assert(!WorldChannelReplayRead().sourceTool&&!WorldChannelReplayRead().sourcePickup);
    Prepare(source);assert(!WorldChannelReplayRetireReady());Run();Tick(200);auto s=WorldChannelReplayRead();
    assert(s.finished&&!s.failed&&!s.toolApplied&&!s.pickupPrivateApplied&&!toolSubmitted&&!pickupAuthorized);
    assert(!WorldChannelReplayRetireReady()); // Finished playback still retains admitted native owners.
    WorldChannelReplayStop();assert(WorldChannelReplayRetireReady());s=WorldChannelReplayRead();
    assert(!s.prepared&&!s.replaying&&!s.baselineReady&&!strcmp(s.reason,"stopped"));
    for(unsigned fault=0;fault<8;++fault){Reset(2000+1000*fault);const auto start=now;RecordBegin();Tick(100);Seal();Prepare(start);Run();
        if(fault==0)++context.body;else if(fault==1)++context.id;else if(fault==2)++context.inventory;
        else if(fault==3)++player.peerEpoch;else if(fault==4)++player.localEpoch;else if(fault==5)++generation;
        else if(fault==6)++playerReplay.startedMs;else SteamTransport::Get().AddPeer(123);
        Tick();assert(WorldChannelReplayRead().failed&&!WorldChannelReplayRead().finished);
        assert(!WorldChannelReplayLeaseCurrent(player.peer,player.peerEpoch,player.localEpoch,player.generation,player.peerGeneration));
    }
}
void SourceProofAndReplay(){using namespace aimp;
    Reset(20000);const auto start=now;RecordBegin();Tick(10);ToolResult();
    assert(WorldChannelReplayRead().sourceTool==1&&toolFinished==1);
    Tick(10);pickup.request=PickupRequest();pickup.pending=true;WorldChannelLocalTick();assert(pickupAuthorized==1&&!pickupAcknowledged);
    Tick(10);pickup.pending=false;pickup.result=pickup.nativeExecuted=true;pickup.request.kind=pickup_wire::Kind::Result;
    pickup.request.granted=3;pickup.request.remaining=1;pickup.completedMs=now;pickup.inventoryBefore=2;pickup.inventoryAfter=5;
    sourceEquipment.revision=17;sourceEquipment.capturedMs=now-1;sourceEquipment.held.count=1;sourceEquipment.held.items[0]={41,5};
    WorldChannelLocalTick();assert(!WorldChannelReplayRead().sourcePickup&&!pickupAcknowledged); // A pre-Add equipment sample is not a dependency.
    pickup.retiring=true;sourceEquipment.capturedMs=now;WorldChannelLocalTick();assert(!pickupAcknowledged); // Native references must retire too.
    pickup.retiring=false;recordedEquipment=false;WorldChannelLocalTick();assert(!WorldChannelReplayRead().sourcePickup&&!pickupAcknowledged);
    recordedEquipment=true;WorldChannelLocalTick();assert(WorldChannelReplayRead().sourcePickup==1&&pickupAcknowledged==1);
    const auto duration=now-start;Tick(50);Seal();uint32_t source=0;assert(WorldChannelRecordingSource(source)&&source==start);
    Prepare(start);const auto submittedBefore=toolSubmitted,authorizedBefore=pickupAuthorized;Run();Tick(duration);
    assert(toolSubmitted==submittedBefore+1&&tool.pending&&!WorldChannelReplayRead().toolApplied);
    assert(remoteChecks==1&&pickupAuthorized==authorizedBefore&&!WorldChannelReplayRead().pickupPrivateApplied);
    CompleteTool();assert(WorldChannelReplayRead().toolApplied==1&&!WorldChannelReplayRead().pickupPrivateApplied);
    Receipt(16,41,5);Tick();assert(!WorldChannelReplayRead().pickupPrivateApplied&&!WorldChannelReplayRead().pickupReceiptCount); // Wrong historical revision cannot satisfy collection.
    Receipt(17,41,4);Tick();assert(!WorldChannelReplayRead().pickupPrivateApplied&&!WorldChannelReplayRead().pickupReceiptCount); // Matching revision, wrong native total.
    Receipt(17,41,5);Tick();assert(WorldChannelReplayRead().pickupPrivateApplied==1);
    const auto proof=WorldChannelReplayRead();assert(proof.pickupReceiptCount==1&&!proof.pickupReceiptEvicted);
    const auto& result=proof.pickupReceipts[0];
    assert(result.transaction==1&&result.itemKey==41&&result.requested==4&&result.granted==3&&result.remaining==1);
    assert(result.equipmentRevision==17&&result.equipmentCount==5&&result.privateItemReadback&&result.localItemUnchangedAtApply&&result.ledgerCompleted);
    assert(result.body==context.body&&result.inventory==context.inventory&&result.localBody==context.local&&
        result.actorId==context.id&&result.localActorId==context.localId&&result.generation==generation&&result.sourceGeneration==7&&
        result.peer==player.peer&&result.remoteEpoch==player.peerEpoch&&result.localEpoch==player.localEpoch&&
        result.sourceStartMs==start&&result.startedMs==playerReplay.startedMs&&result.checkedAt==now);
    Tick(100);assert(WorldChannelReplayRead().finished&&!WorldChannelReplayRead().failed);
    assert(pickupAuthorized==authorizedBefore&&pickupAcknowledged==1); // Receiver never grants into observer-local inventory.
    toolReferences=pickupReferences=true;WorldChannelReplayStop();assert(!WorldChannelReplayRetireReady());
    assert(!strcmp(WorldChannelReplayRead().reason,"retiring_native_world"));
    toolReferences=false;Tick();assert(!WorldChannelReplayRetireReady()&&!strcmp(WorldChannelReplayRead().reason,"retiring_native_world"));
    pickupReferences=false;Tick();assert(WorldChannelReplayRetireReady()&&!strcmp(WorldChannelReplayRead().reason,"stopped"));
    assert(WorldChannelReplayRead().pickupReceiptCount==1&&WorldChannelReplayRead().pickupReceipts[0].transaction==1);
    assert(WorldChannelReplayJson().find("\"localItemUnchangedAtApply\":true")!=std::string::npos);
    // Retention itself is bounded and independent of the native predicate;
    // the production path above must have supplied the first exact proof.
    const auto row=replay.rows[1].row;
    for(unsigned i=2;i<=10;++i){auto next=row;next.pickup.transaction=i;RememberPickupResult(next,now+i);}
    assert(WorldChannelReplayRead().pickupReceiptCount==8&&WorldChannelReplayRead().pickupReceiptEvicted==2&&
        WorldChannelReplayRead().pickupReceipts[0].transaction==3&&WorldChannelReplayRead().pickupReceipts[7].transaction==10);
    Fail("fixture_later_world_failure");WorldChannelReplayStop();
    assert(WorldChannelReplayRead().failed&&WorldChannelReplayRead().pickupReceipts[7].transaction==10);
    Reset(29000);RecordBegin();assert(!WorldChannelReplayRead().pickupReceiptCount&&!WorldChannelReplayRead().pickupReceiptEvicted);Tick();Seal();
    Prepare(29000);assert(!WorldChannelReplayRead().pickupReceiptCount&&!WorldChannelReplayRead().pickupReceiptEvicted);
}
void PendingAndMalformed(){using namespace aimp;
    Reset(30000);RecordBegin();pickup.request=PickupRequest();pickup.pending=true;WorldChannelLocalTick();++now;
    assert(strcmp(WorldChannelRecordStop(),"recorded"));uint32_t source=0;assert(!WorldChannelRecordingSource(source));
    Reset(31000);RecordBegin();Tick(10);ToolResult();Seal();const auto path=replay.path;
    // Exact seal identity is validated before native player construction.
    {std::fstream file(path,std::ios::in|std::ios::out|std::ios::binary);file.seekp(32);uint64_t wrong=Cookie()^2;
        file.write(reinterpret_cast<const char*>(&wrong),sizeof(wrong));}
    assert(!WorldChannelRecordingSource(source)&&!native.constructionAttempted);
    Reset(32000);RecordBegin();Tick(10);ToolResult();Seal();
    {std::ofstream file(replay.path,std::ios::app|std::ios::binary);file.put(0);}
    assert(!WorldChannelRecordingSource(source)&&!native.constructionAttempted);
}
void SourceClockAndTerminalCleanup(){using namespace aimp;
    Reset(35000);assert(strcmp(WorldChannelRecordStartAt(now),"recording")); // No shared player recorder.
    RecordBegin();++playerReplay.sourceStartMs;Tick();assert(WorldChannelReplayRead().failed);
    const auto failure=WorldChannelReplayRead().reason;WorldChannelReplayStop();assert(!strcmp(WorldChannelReplayRead().reason,failure));
    Reset(36000);RecordBegin();Tick(10);playerReplay.terminalRecorded=true;
    pickup.failed=pickup.retiring=pickupReferences=true;pickup.reason="pickup_collector_lifetime_changed";
    Tick();assert(!WorldChannelReplayRead().failed&&!WorldChannelSourceRetired());
    pickupReferences=pickup.retiring=false;Tick();assert(!WorldChannelReplayRead().failed&&WorldChannelSourceRetired());
    Seal();uint32_t source=0;assert(WorldChannelRecordingSource(source)&&source==36000);
    Reset(37000);const auto clock=now;RecordBegin();Tick(10);Seal();Prepare(clock);Run();
    native.active=false;native.restartRequired=native.inputRevoked=player.failed=true;
    strcpy_s(native.reason,"player_death_restart_required");terminal=true;
    Tick(100);assert(WorldChannelReplayRead().finished&&!WorldChannelReplayRead().failed);
    ++context.id;Tick();assert(WorldChannelReplayRead().failed); // Death lease never grants replacement access.
}
void SameKindCatchup(){using namespace aimp;
    Reset(40000);const auto start=now;RecordBegin();Tick(10);ToolResult();Tick(10);
    tool.local=ToolRequest(2,1);tool.request=true;WorldChannelLocalTick();++now;tool.pending=false;tool.applied=true;WorldChannelLocalTick();
    assert(WorldChannelReplayRead().sourceTool==2);Seal();Prepare(start);const auto before=toolSubmitted;Run();Tick(100);
    assert(toolSubmitted==before+1&&tool.commit.transaction==1&&!WorldChannelReplayRead().failed);
    CompleteTool();assert(WorldChannelReplayRead().toolApplied==1);Tick();
    assert(toolSubmitted==before+2&&tool.commit.transaction==2&&!WorldChannelReplayRead().failed);
    CompleteTool();Tick();assert(WorldChannelReplayRead().finished&&WorldChannelReplayRead().toolApplied==2&&!WorldChannelReplayRead().failed);
}
}
int main(){using namespace fixture;
    directory=(std::filesystem::temp_directory_path()/("aimp-world-lifecycle-"+std::to_string(GetCurrentProcessId()))).string();
    std::filesystem::create_directories(std::filesystem::path(directory)/"aimp-agent");
    EmptyAndIdentity();SourceProofAndReplay();PendingAndMalformed();SourceClockAndTerminalCleanup();SameKindCatchup();
    aimp::WorldChannelReplayStop();if(aimp::replay.output.is_open())aimp::replay.output.close();
    assert(std::filesystem::path(directory).filename().string().rfind("aimp-world-lifecycle-",0)==0);
    std::filesystem::remove_all(directory);
    std::puts("world replay: production journal/decoders/ledger, exact native and equipment receipt ordering, identity and cleanup PASS (boundary fixture only)");
}
