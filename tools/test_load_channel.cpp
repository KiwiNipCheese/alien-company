// Production receive/state/native-dispatch path with endpoint storage and
// transport/native-call doubles. This does not establish actual game loading.
// The checkpoint-transfer scenarios also run the production image state
// machine (game/transferred_checkpoint.h) behind a simulated save-worker read.
#include <windows.h>
DWORD TestLoadTick();
#define GetTickCount TestLoadTick
#include "net/load_channel.cpp"
#undef GetTickCount
#include "game/transferred_checkpoint.h"
#include "game/player_hiding_native.h"
#include "game/player_hiding_kill_native.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>
namespace {
using namespace aimp;
struct Packet{uint64_t from,to;std::vector<uint8_t> bytes;};
std::vector<Packet> packets;
uint32_t clockMs=100;
struct Endpoint{
    LoadStorage storage;
    uint64_t id;
    uint32_t generation=3;
    bool ownersIdle=true,restart=false,worldReady=false,saveReady=true;
    bool arrivalHold=false;unsigned arrivalCalls=0; // twin::ArrivalReady double
    unsigned nativeCalls=0;
    unsigned bootstrapCalls=0;bool bootstrapAllowed=true;
    bool sendAllowed=true;
    const char* nativeResult="native_load_requested";
    lw::Identity identity;
    uint64_t retiredSerial=0;uint32_t retiredGeneration=0;
    bool catalogAllowed=true,catalogFinish=true,catalogCommitted=false;
    unsigned catalogReserves=0,catalogCommits=0,catalogFinishes=0;
    FullPlayerCatalogLoadReservation catalogKey{};
    // Checkpoint transfer doubles. With fromSave the identity is derived from
    // `save`, this account's own CHSV01 (empty: none), plus a build salt.
    bool fromSave=false;uint8_t buildSalt=0;
    std::vector<uint8_t> save;
    transferred_checkpoint::Image image; // the production state machine behind the FileRead hook
    bool hookInstalled=true;int queued=0;
    unsigned imageReads=0,tailReads=0,stages=0,arms=0,finishes=0,releases=0;
    std::vector<uint8_t> native;int nativeRead=0; // the simulated native CHSV01 read
    // Save manager double (game/checkpoint_state.h raw fields) and the checkpoint
    // slot the load channel pinned (game/checkpoint_slot.h).
    checkpoint_state::Raw raw{};bool catalogReady=true;int currentSlot=1,capturedSlot=-1;
    unsigned sessionSlot=1,loadedSlot=99,armedSlot=99;
    // game/loot_seed.h doubles: the seed armed for this endpoint's native pool restore.
    bool lootHook=true,lootApplies=true;unsigned lootArms=0,lootFinishes=0,lootCancels=0;uint32_t lootArmed=0;
    // [net] checkpoint = MSSVnn / [twin] checkpoint_file doubles: the configured
    // source's bytes (`mission`; empty = absent) replace `save` for identity and
    // image reads once the load channel names a source; the native read still
    // returns the account's CHSV01 (`save`) unless the image substitutes it.
    std::string sourceName,sourcePath,twinFile;std::vector<uint8_t> mission,session;bool savesBlocked=false;   // session: save_guard::SessionBegin
    bool Substituted()const{return !sourceName.empty()||!sourcePath.empty();}
    // game/fresh_checkpoint.h doubles (host keeping its world): the frame pass's
    // result for the last request: "ready" hands over `freshImage` (1 MiB).
    unsigned freshRequests=0,freshCancels=0;uint32_t freshGeneration=0;uint64_t freshKey=0;
    const char* freshResult="pending";std::vector<uint8_t> freshImage;bool freshAvailable=true;
    uint32_t Pid()const{return uint32_t(1000+id);}
    opening::World world{}; // net/opening_policy.h: the checkpoint this world came from
    // Carried level transition doubles (net/level_transition_native.h).
    const char* targetVerdict="verified";unsigned swapRuns=0;bool swapSettled=true,swapReady=true,worldLoaded=true,ownLoadHeld=false,ownLoadTitle=false,ownLoadCredits=false;unsigned ownLoadStays=0;uint32_t worldHalt=0;uint32_t ownLoadSince=0;unsigned ownLoadRuns=0;bool activateAllowed=true;const char* switchResult="switch_queued";
    const char* switchState="idle";unsigned switches=0,activations=0;std::string switchedTo;
    // This process's active level (game/active_level.h): the real process-wide slot, swapped in by
    // Use() and kept by Save(), so each simulated endpoint has its own. hubInstalled: whether this
    // installation's TECH_HUB archive is one the (test) manifest accepts.
    const level_manifest::Manifest* level=&level_manifest::gen_TECH_COMMS::Value;bool hubInstalled=true;
    unsigned servedLevelChecks=0; // CheckpointServedLevelActivate calls (host keeping its world)
    // game/join_arrival.h doubles. Host: whether the frame pass has chosen `arrivalPoint` and whether
    // the channel wants one. Client: the newest offered point, and its placement (held by joinHold).
    bool arrivalChosen=false,arrivalWant=false,arrivalOffered=false,joinHold=false;float arrivalPoint[3]{},offeredPoint[3]{};
    unsigned arrivalOffers=0,arrivalResets=0,joinPlacements=0;
    const level_manifest::Manifest* world_=nullptr; // the level its game has really loaded; null: not known
    bool twinArrival=false; // twin::ArrivalConfigured: a [twin] arrival staged on this instance
    // game/rejoin_inventory.h doubles: the friend's kept inventory (host) and what the fresh request carried.
    uint64_t keptPeer=0;uint32_t keptRevision=0;unsigned freshWithInventory=0;uint32_t freshInventoryRevision=0;
};
Endpoint* active=nullptr;
lw::Identity Identity(){lw::Identity i;i.executable[0]=1;i.module[0]=2;i.archive[0]=3;i.checkpoint[0]=4;return i;}
// Deterministic stand-in for SHA-256: any changed byte changes the digest.
void TestHash(const uint8_t* p,size_t n,lw::Digest& d){
    uint64_t lane[4]={0x243F6A8885A308D3ULL,0x13198A2E03707344ULL,0xA4093822299F31D0ULL,0x082EFA98EC4E6C89ULL};
    size_t i=0;
    for(;i+8<=n;i+=8){uint64_t w;std::memcpy(&w,p+i,8);for(auto& h:lane){h^=w;h*=0x100000001B3ULL;h^=h>>29;}}
    for(;i<n;++i)for(auto& h:lane){h^=p[i];h*=0x100000001B3ULL;}
    for(unsigned k=0;k<4;++k){const uint64_t h=lane[k]^uint64_t(n)^(uint64_t(k+1)*0x9E3779B97F4A7C15ULL);
        for(unsigned b=0;b<8;++b)d[k*8+b]=uint8_t(h>>(8*b));}
}
std::vector<uint8_t> TechComms(uint8_t seed){std::vector<uint8_t> data(2097152);
    for(size_t i=0;i<data.size();++i)data[i]=uint8_t(i*seed+(i>>11));
    std::memcpy(data.data(),"IAAC",4);lw::Put(data.data()+4,18,4);std::memcpy(data.data()+32,"Production\\Tech_Comms",22);return data;}
// A save of another session level (MSSV03, Mission 3: Production\Tech_Hub).
std::vector<uint8_t> TechHub(uint8_t seed){auto data=TechComms(seed);std::memset(data.data()+32,0,64);
    std::memcpy(data.data()+32,"Production\\Tech_Hub",20);return data;}
// A second session level distinct from TECH_COMMS (the carried transition's destination too).
const level_manifest::Manifest& TestHub(){
    static const level_manifest::Manifest m=[]{level_manifest::Manifest v;v.level="TECH_HUB";v.directory="TECH_HUB";
        v.canonical[0]=0x5A;v.canonical[31]=0xA5;v.session=true;return v;}();
    return m;
}
const level_manifest::Manifest& Comms(){return level_manifest::gen_TECH_COMMS::Value;}
// level_registry::ForCheckpoint over the two levels these tests know.
const level_manifest::Manifest* LevelOf(const std::vector<uint8_t>& bytes){
    char name[lw::CheckpointLevelBytes]{};if(!lw::CheckpointLevel(bytes.data(),unsigned(bytes.size()),name))return nullptr;
    if(level_manifest::SameNativeName(TestHub(),name))return &TestHub();
    return level_manifest::SameNativeName(Comms(),name)?&Comms():nullptr;
}
// The canonical archive digest an identity carries for each level (TECH_COMMS: Identity()'s).
lw::Digest ArchiveOf(const level_manifest::Manifest& m){return &m==&TestHub()?TestHub().canonical:Identity().archive;}
const std::vector<uint8_t>& SourceBytes(const Endpoint& e){return e.Substituted()?e.mission:e.save;}
const char* SourceRefusal(const Endpoint& e){
    if(!e.Substituted())return "unsupported_or_missing_tech_comms_CHSV01";
    return e.mission.empty()?"configured_checkpoint_missing":"configured_checkpoint_not_tech_comms";}
// checkpoint_identity.cpp BuildIdentityFor: executable + module (salted) + the level's canonical archive.
lw::Identity BuildOf(const Endpoint& e,const level_manifest::Manifest& m){
    lw::Identity i=Identity();i.module[1]=e.buildSalt;i.archive=ArchiveOf(m);i.checkpoint={};return i;}
lw::Identity LocalIdentity(const Endpoint& e){
    if(!e.fromSave)return e.identity;
    const auto& bytes=SourceBytes(e);const auto* level=LevelOf(bytes);
    lw::Identity i=BuildOf(e,level?*level:Comms());
    if(level&&level->session)TestHash(bytes.data(),bytes.size(),i.checkpoint);
    return i;
}
// ReadLocal: the own save's session level becomes the active level.
void ReadOwn(const Endpoint& e){if(!e.fromSave)return;const auto* level=LevelOf(SourceBytes(e));if(level&&level->session)active_level::Activate(*level);}
// BuildIdentity: this process's build for its active level.
lw::Identity ActiveBuild(const Endpoint& e){return e.fromSave?BuildOf(e,active_level::Manifest()):e.identity;}
void Use(Endpoint& e){active=&e;loadStorage=e.storage;SteamTransport::Get().Init();
    const bool activated=active_level::Activate(*e.level);assert(activated);(void)activated;}
void Save(Endpoint& e){e.storage=loadStorage;e.level=&active_level::Manifest();}
// A client asks again by itself now (LoadChannelRetry, AskAgain; JoinAgainTests). The older scenarios show how an attempt ends once
// there are no more: that is what they arm with.
void Spend(Endpoint& e){e.storage.stats.retries=joinable::kAttempts;}
void Arm(Endpoint& e){Use(e);e.identity=Identity();assert(!std::strcmp(LoadChannelEnable(true),"armed"));Save(e);Spend(e);}
void Tick(Endpoint& e,uint64_t host=1,uint64_t admitted=0){
    Use(e);uint64_t peer=admitted?admitted:(e.id==1?2:1);LoadChannelTick(host,&peer,1,e.ownersIdle,e.restart);Save(e);
}
void Deliver(Endpoint& e,const Packet& p){Use(e);assert(LoadChannelReceive(p.from,p.bytes.data(),unsigned(p.bytes.size())));Save(e);}
Packet Take(uint64_t to,lw::Kind kind){
    for(auto i=packets.begin();i!=packets.end();++i){lw::Message m;
        if(i->to==to&&lw::Decode(i->bytes.data(),unsigned(i->bytes.size()),m)&&m.kind==kind){auto p=*i;packets.erase(i);return p;}}
    std::printf("missing packet to %llu kind %u count %zu\n",to,unsigned(kind),packets.size());std::fflush(stdout);assert(false);return {};
}
void Prepare(Endpoint& host,Endpoint& client){
    Arm(host);Arm(client);Tick(host);Tick(client);Deliver(host,Take(1,lw::Kind::Hello));
    Tick(host);Deliver(client,Take(2,lw::Kind::Prepare));Tick(client);
}
Packet Commit(Endpoint& host,Endpoint& client){
    Prepare(host,client);Deliver(host,Take(1,lw::Kind::Ready));Tick(host);
    assert(host.nativeCalls==1&&client.nativeCalls==0);auto commit=Take(2,lw::Kind::Commit);
    Deliver(client,commit);Tick(client);assert(client.nativeCalls==1);return commit;
}
void Complete(Endpoint& host,Endpoint& client){
    auto commit=Commit(host,client);
    // The native request alone and unchanged generation are not loaded evidence.
    Tick(host);Tick(client);assert(!host.storage.stats.gameplayReady&&!client.storage.stats.gameplayReady);
    host.generation++;client.generation++;host.worldReady=client.worldReady=true;
    Tick(host);Tick(client);Deliver(host,Take(1,lw::Kind::Loaded));Tick(host);
    Deliver(client,Take(2,lw::Kind::Resume));Tick(client);
    Deliver(host,Take(1,lw::Kind::Active));Tick(host);
    assert(host.storage.stats.gameplayReady&&client.storage.stats.gameplayReady);
    Deliver(client,commit);Tick(client);assert(host.nativeCalls==1&&client.nativeCalls==1);
}
void Fresh(){clockMs=100;packets.clear();}
// --- carried level transition helpers ----------------------------------------
namespace tw=level_transition_wire;
lw::Identity HubIdentity(){lw::Identity i=Identity();i.archive=TestHub().canonical;i.checkpoint={};i.checkpoint[0]=0x77;return i;}
bool HasTransition(uint64_t to,tw::Kind kind){for(const auto& p:packets){tw::Message m;
    if(p.to==to&&tw::Decode(p.bytes.data(),unsigned(p.bytes.size()),m)&&m.kind==kind)return true;}return false;}
Packet TakeTransition(uint64_t to,tw::Kind kind){
    for(auto i=packets.begin();i!=packets.end();++i){tw::Message m;
        if(i->to==to&&tw::Decode(i->bytes.data(),unsigned(i->bytes.size()),m)&&m.kind==kind){auto p=*i;packets.erase(i);return p;}}
    std::printf("missing transition packet to %llu kind %u count %zu\n",to,unsigned(kind),packets.size());assert(false);return {};
}
bool IsTransitionState(const Endpoint& e,const char* s){return !std::strcmp(e.storage.stats.transitionState,s);}
// Each endpoint's copy has retired natively in its current world (CanBeginLoadCycle).
void Retire(Endpoint& e){e.retiredSerial=e.storage.lastCatalogSerial+1;e.retiredGeneration=e.generation;}
// --- checkpoint transfer helpers --------------------------------------------
void ArmSave(Endpoint& e,std::vector<uint8_t> save,uint8_t buildSalt=0){
    e.fromSave=true;e.save=std::move(save);e.buildSalt=buildSalt;Use(e);assert(!std::strcmp(LoadChannelEnable(true),"armed"));Save(e);Spend(e);
}
bool IsFrame(const Packet& p,uint64_t to,ct::Kind kind){ct::Frame f;
    return p.to==to&&ct::Decode(p.bytes.data(),unsigned(p.bytes.size()),f)&&f.kind==kind;}
bool IsStream(const Packet& p,uint64_t to){return p.to==to&&image_stream::Is(p.bytes.data(),unsigned(p.bytes.size()));}
std::vector<Packet> TakeStream(uint64_t to){std::vector<Packet> out;
    for(auto i=packets.begin();i!=packets.end();){if(IsStream(*i,to)){out.push_back(*i);i=packets.erase(i);}else ++i;}return out;}
size_t CountFrames(uint64_t to,ct::Kind kind){return size_t(std::count_if(packets.begin(),packets.end(),[&](const Packet& p){return IsFrame(p,to,kind);}));}
std::vector<Packet> TakeFrames(uint64_t to,ct::Kind kind){std::vector<Packet> out;
    for(auto i=packets.begin();i!=packets.end();){if(IsFrame(*i,to,kind)){out.push_back(*i);i=packets.erase(i);}else ++i;}return out;}
Packet TakeFrame(uint64_t to,ct::Kind kind){auto all=TakeFrames(to,kind);
    if(all.size()!=1)std::printf("expected one transfer frame to %llu kind %u, have %zu\n",to,unsigned(kind),all.size());
    assert(all.size()==1);return all.front();}
ct::Frame Frame(const Packet& p){ct::Frame f;assert(ct::Decode(p.bytes.data(),unsigned(p.bytes.size()),f));return f;}
bool HasPacket(uint64_t to,lw::Kind kind){for(const auto& p:packets){lw::Message m;
    if(p.to==to&&lw::Decode(p.bytes.data(),unsigned(p.bytes.size()),m)&&m.kind==kind)return true;}return false;}
void DeliverAll(Endpoint& e,uint64_t to,lw::Kind kind){while(HasPacket(to,kind))Deliver(e,Take(to,kind));}
// The save worker's FileRead at AI.exe+654C66 after CheckpointLoadSlot(1):
// Steam fills the buffer with this account's own CHSV01 (if any), then the
// production image state machine may substitute it (save_probe.cpp hook).
void NativeRead(Endpoint& e,bool exactCaller=true){
    e.native.assign(2097152,0xEE);int original=0;
    if(!e.save.empty()){original=int(std::min(e.save.size(),e.native.size()));std::memcpy(e.native.data(),e.save.data(),size_t(original));}
    int result=original;e.image.Read(exactCaller,true,e.Pid(),e.generation,clockMs,e.native.data(),int(e.native.size()),original,result);
    e.nativeRead=result;
}
// Hello(local checkpoint) -> Offer -> Fetch. Chunks follow on host ticks.
void StartTransfer(Endpoint& h,Endpoint& c){
    Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Hello);
    Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));
}
void StreamAll(Endpoint& h,Endpoint& c){
    for(unsigned guard=0;guard<64&&!c.storage.receive.staged&&!c.storage.stats.restartRequired;++guard){
        Tick(h);for(auto& p:TakeFrames(2,ct::Kind::Chunk))Deliver(c,p);}
}
// Both ways an image can take, on a running clock, as the game has it: `cut`, no datagram arrives any more; `late`, pieces that come in between.
struct Carried {unsigned pieces=0,chunks=0;uint32_t ms=0;};
Carried CarryAll(Endpoint& h,Endpoint& c,bool cut,const std::vector<Packet>& late={}){
    Carried out;const auto began=clockMs;size_t next=0;
    for(unsigned guard=0;guard<900&&!c.storage.receive.staged&&!c.storage.stats.restartRequired;++guard){clockMs+=16;Tick(h);
        for(auto& p:TakeStream(2))if(!cut){++out.pieces;Deliver(c,p);if(!late.empty())Deliver(c,late[next++%late.size()]);}
        for(auto& p:TakeFrames(2,ct::Kind::Chunk)){++out.chunks;Deliver(c,p);if(!late.empty())Deliver(c,late[next++%late.size()]);}
        Tick(c);for(auto& p:TakeStream(1))if(!cut)Deliver(h,p);}
    out.ms=clockMs-began;return out;
}
// The adopted Hello opens the ordinary barrier through both native dispatches.
void BarrierAfterTransfer(Endpoint& h,Endpoint& c){
    Tick(c);DeliverAll(h,1,lw::Kind::Hello);
    Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);
    Deliver(h,Take(1,lw::Kind::Ready));Tick(h);assert(h.nativeCalls==1);
    Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
}
void FinishLoads(Endpoint& h,Endpoint& c){
    h.generation++;c.generation++;h.worldReady=c.worldReady=true;
    Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
    Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
}
bool Ready(const Endpoint& h,const Endpoint& c){return h.storage.stats.gameplayReady&&c.storage.stats.gameplayReady;}
bool State(const Endpoint& e,const char* s){return !std::strcmp(e.storage.stats.state,s);}
bool TransferState(const Endpoint& e,const char* s){return !std::strcmp(e.storage.stats.transferState,s);}
}
DWORD TestLoadTick(){return clockMs;}
namespace aimp {
Session& Session::Get(){static Session session;return session;}
bool Session::BeginGameplayBootstrap(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint32_t generation){
    assert(host==loadStorage.stats.host&&hostNonce==loadStorage.stats.hostNonce&&clientNonce==loadStorage.stats.clientNonce);
    // A host keeping its world arms for the generation it already runs, after
    // the client loaded; every loading endpoint for the next one, before its load.
    const bool stays=loadStorage.hostStays&&host==active->id;
    assert(sequence==loadStorage.stats.sequence&&generation==active->generation+(stays?0:1));
    // A loading endpoint arms once per native load; a staying host once per client, after its load.
    if(stays)assert(loadStorage.peerLoaded);else assert(active->bootstrapCalls==active->nativeCalls);
    ++active->bootstrapCalls;return active->bootstrapAllowed;
}
Config& Config::Get(){static Config config;return config;}
SteamTransport& SteamTransport::Get(){static SteamTransport t;return t;}
bool SteamTransport::Init(){m_selfId=active->id;return true;}
bool SteamTransport::Send(uint64_t to,const void* data,uint32_t n,P2PSend kind){
    assert(kind==(n>4&&image_stream::Is(static_cast<const uint8_t*>(data),n)&&static_cast<const uint8_t*>(data)[4]!=uint8_t(image_stream::Kind::Want)?P2PSend::Unreliable:P2PSend::Reliable));if(!active->sendAllowed)return false;
    const auto p=static_cast<const uint8_t*>(data);packets.push_back({active->id,to,{p,p+n}});return true;
}
SteamTransport::SessionInfo SteamTransport::QuerySessionState(uint64_t peer) const{
    assert(peer==(active->id==1?2u:1u));SessionInfo s;s.valid=true;s.bytesQueued=active->queued;return s;}
void LogWrite(const char*,const char*,...){}
uint32_t CharacterSpawnGeneration(){return active->generation;}
// checkpoint_identity.cpp doubles over the production image state machine.
const char* CheckpointIdentityRead(lw::Identity& i,bool){
    if(const char* staged=active->image.IdentityFor(active->Pid(),ActiveBuild(*active),i))return staged;
    ReadOwn(*active);i=LocalIdentity(*active);if(lw::HasCheckpoint(i))return "verified";
    i={};return SourceRefusal(*active);
}
const char* CheckpointJoinIdentityRead(lw::Identity& i){
    if(const char* staged=active->image.IdentityFor(active->Pid(),ActiveBuild(*active),i))return staged;
    ReadOwn(*active);i=LocalIdentity(*active);return lw::HasCheckpoint(i)?"verified":"verified_without_checkpoint";
}
const char* CheckpointLevelIdentityRead(const lw::Digest& canonical,lw::Identity& i){
    i={};const level_manifest::Manifest* m=canonical==TestHub().canonical?&TestHub():canonical==Identity().archive?&Comms():nullptr;
    if(!m)return "host_level_not_registered";
    if(m==&TestHub()&&!active->hubInstalled)return "host_level_archive_unsupported_here";
    i=BuildOf(*active,*m);return "verified";
}
// As production: serving bytes never changes the active level.
const char* CheckpointImageRead(std::vector<uint8_t>& bytes,lw::Digest& digest){
    ++active->imageReads;bytes.clear();digest={};const auto& source=SourceBytes(*active);
    if(!lw::SupportedCheckpoint(source.data(),unsigned(source.size())))return SourceRefusal(*active);
    bytes=source;TestHash(bytes.data(),bytes.size(),digest);return "verified";
}
// The fresh image's tail: any level's CHSV, the active level untouched.
const char* CheckpointFileTailRead(std::vector<uint8_t>& bytes){
    ++active->tailReads;bytes.clear();const auto& source=SourceBytes(*active);
    if(!LevelOf(source))return SourceRefusal(*active);
    bytes=source;return "verified";
}
const char* CheckpointBuildIdentityRead(lw::Identity& i){i=ActiveBuild(*active);i.checkpoint={};return "verified";}
// As production: the fresh image's level (the host's live world) becomes active once verified here.
const char* CheckpointServedLevelActivate(const uint8_t* bytes,unsigned count){
    ++active->servedLevelChecks;const std::vector<uint8_t> image(bytes,bytes+count);const auto* level=LevelOf(image);
    if(!level)return "host_world_level_not_registered";
    if(level==&active_level::Manifest())return "verified";
    if(level==&TestHub()&&!active->hubInstalled)return "host_world_level_archive_unsupported";
    return active_level::Activate(*level)?"verified":"host_world_level_activation_refused";
}
bool CheckpointSha256(const uint8_t* bytes,size_t size,lw::Digest& digest){TestHash(bytes,size,digest);return true;}
// As production: the image's level must be the host's announced one, installed here; it becomes active.
const char* CheckpointTransferStage(const lw::Identity& host,std::vector<uint8_t> bytes){
    ++active->stages;lw::Digest digest;TestHash(bytes.data(),bytes.size(),digest);
    if(digest!=host.checkpoint)return "transferred_checkpoint_hash_mismatch";
    const auto* level=LevelOf(bytes);if(!level)return "transferred_checkpoint_unsupported";
    if(ArchiveOf(*level)!=host.archive)return "transferred_checkpoint_level_differs_from_host_archive";
    if(level==&TestHub()&&!active->hubInstalled)return "transferred_checkpoint_level_archive_unsupported_here";
    if(!active_level::Activate(*level))return "transferred_checkpoint_level_activation_refused";
    return active->image.Stage(host,std::move(bytes),digest,active->Pid())?"staged":"transferred_checkpoint_stage_refused";
}
bool CheckpointTransferArmLoad(uint32_t generation,uint32_t next,unsigned slot){
    ++active->arms;active->armedSlot=slot;assert(slot==active->sessionSlot);
    return active->hookInstalled&&active->image.Arm(active->Pid(),generation,next,clockMs);}
void CheckpointSessionSlotSet(unsigned slot){active->sessionSlot=slot;active->sourceName.clear();active->sourcePath.clear();}
void CheckpointSessionSourceSet(const std::string& name,const std::string& path){active->sourceName=path.empty()?name:"";active->sourcePath=path;}
std::string CheckpointSessionSourceGet(){return active->sourcePath.empty()?(active->sourceName.empty()?
    std::string(checkpoint_slot::FileName(active->sessionSlot)):active->sourceName):active->sourcePath;}
bool CheckpointSessionSourceSubstituted(){return active->Substituted();}
unsigned CheckpointSessionSlotGet(){return active->sessionSlot;}
bool testGuardStands=true;   // save_guard::Install
namespace save_guard{int CapturedNewestCheckpointSlot(){return active->capturedSlot;}
    bool Blocked(){return active->savesBlocked;}void SetBlocked(bool b,bool){active->savesBlocked=b;}bool Install(void*){return testGuardStands;}
void SessionBegin(const void* source,size_t size){assert(source&&size&&active->savesBlocked);active->session.assign(static_cast<const uint8_t*>(source),static_cast<const uint8_t*>(source)+size);}
bool SessionKept(){return !active->session.empty();}}
bool CheckpointTransferLoadFinish(uint32_t generation){++active->finishes;return active->image.Finish(active->Pid(),generation);}
void CheckpointTransferRelease(const char* reason){++active->releases;active->image.Release(reason);}
uint32_t testOwnHealth=100;bool NativePlayerHealthOwn(uint32_t& health,uint32_t& maximum){health=testOwnHealth;maximum=100;return true;}
CheckpointSnapshot CheckpointRead(){CheckpointSnapshot s;s.valid=active->saveReady;s.catalogReady=active->saveReady&&active->catalogReady;
    s.raw=active->raw;s.busy=checkpoint_state::Busy(s.raw);s.pending=s.raw.refusedLoad!=0;s.activity=checkpoint_state::Classify(s.raw);
    s.currentSlot=active->currentSlot;return s;}
const char* CheckpointLoadSlot(unsigned slot){assert(slot==active->sessionSlot);
    // A host that loads a mission's opening alone (OpeningLoadTick) opens no barrier: no bootstrap, no seed, no catalog.
    if(loadStorage.openingLoad==OpeningLoad::Wanted){assert(IsHost()&&loadStorage.phase==LoadPhase::Waiting&&!active->bootstrapCalls&&!active->lootArms);
        ++active->nativeCalls;active->loadedSlot=slot;return active->nativeResult;}
    assert(loadStorage.replayMode||active->bootstrapCalls==active->nativeCalls+1);
    if(active->retiredSerial)assert(active->catalogCommitted);++active->nativeCalls;active->loadedSlot=slot;return active->nativeResult;}
bool CheckpointWorldReady(uint32_t generation){assert(generation==active->generation);return active->worldReady;}
unsigned testPassingAsks=0;   // the client's own level at a change by image: only that rule may be used for it
bool CheckpointWorldSettled(uint32_t generation,roster_settle::Rule rule){
    if(rule==roster_settle::Rule::Passing){++testPassingAsks;assert(!IsHost()&&loadStorage.transition.together);}
    return CheckpointWorldReady(generation);}
unsigned testCoverLoads=0;    // net/arrival_cover.h: the thrown-away world runs again before the image's load is asked for
void ArrivalCoverLoadStarts(){++testCoverLoads;}
namespace twin { const char* CheckpointFile(){return active->twinFile.c_str();}
bool ArrivalReady(uint32_t generation){
    assert(generation==active->generation&&active->worldReady);++active->arrivalCalls;return !active->arrivalHold;}
bool ArrivalConfigured(){return active->twinArrival;}
// [twin] start_health is unconfigured here: always ready, and only after the arrival.
bool StartHealthReady(uint32_t generation){assert(generation==active->generation&&!active->arrivalHold);return true;} }
bool testWaitAsked=false;unsigned testLevelEntries=0;
void LoadWaitAsk(bool wait){testWaitAsked=wait;}
unsigned testImagesKept[2]{};void ShareJoinImage(const uint8_t* bytes,size_t size,bool host){if(bytes&&size)++testImagesKept[host];}
void LoadWaitLevelEntered(){++testLevelEntries;}
void JoinArrivalHostWant(bool want){active->arrivalWant=want;}
bool JoinArrivalHostPoint(float out[3]){if(!active->arrivalWant||!active->arrivalChosen)return false;std::memcpy(out,active->arrivalPoint,12);return true;}
void JoinArrivalClientOffer(const float point[3]){std::memcpy(active->offeredPoint,point,12);active->arrivalOffered=true;++active->arrivalOffers;}
bool JoinArrivalClientHasPoint(){return active->arrivalOffered;}
// Only a host-stays (or [net] arrival_spread) client's load, after its world is ready, in place of the twin placement.
bool JoinArrivalClientReady(uint32_t generation,bool quick){assert(quick==loadStorage.transition.state);
    assert(generation==active->generation&&active->worldReady&&(loadStorage.hostStays||((loadStorage.spread||loadStorage.transition.state)&&active->arrivalOffered))&&!IsHost());
    ++active->joinPlacements;return !active->arrivalOffered||!active->joinHold;}
bool testPlaced=false;bool JoinArrivalClientPlaced(uint32_t){return testPlaced;}
uint32_t testTogether=0;void CheckpointWorldEnteredTogether(uint32_t generation){testTogether=generation;}
void JoinArrivalReset(){active->arrivalOffered=false;++active->arrivalResets;}
PlayerHidingNativeSnapshot PlayerHidingNativeRead(){return {};}
PlayerHidingKillNativeSnapshot PlayerHidingKillNativeRead(){return {};}
FullPlayerRetirementSnapshot FullPlayerRetirementRead(){FullPlayerRetirementSnapshot s;
    s.ready=active->retiredSerial!=0;s.consumedSerial=s.receipt.serial=active->retiredSerial;s.receipt.owner.generation=active->retiredGeneration;return s;}
bool FullPlayerEquipmentReuseReady(){return active->retiredSerial!=0;}
bool FullPlayerEquipmentRetiredCatalog(uint64_t serial,uintptr_t& own,uintptr_t& shared){
    if(!serial||serial!=active->retiredSerial||active->retiredGeneration!=active->generation)return false;own=0x100;shared=0x200;return true;}
bool SameKey(const FullPlayerCatalogLoadReservation& a,const FullPlayerCatalogLoadReservation& b){return a.retiredSerial==b.retiredSerial&&
    a.host==b.host&&a.hostNonce==b.hostNonce&&a.clientNonce==b.clientNonce&&a.loadSequence==b.loadSequence&&
    a.oldGeneration==b.oldGeneration&&a.nextGeneration==b.nextGeneration&&a.privateCatalog==b.privateCatalog&&a.sharedCatalog==b.sharedCatalog;}
bool FullPlayerCatalogLifetimePrepareLoad(const FullPlayerCatalogLoadReservation& key){
    assert(key.retiredSerial==active->retiredSerial&&key.host==loadStorage.stats.host&&key.hostNonce==loadStorage.stats.hostNonce&&
        key.clientNonce==loadStorage.stats.clientNonce&&key.loadSequence==loadStorage.stats.sequence&&key.oldGeneration==active->generation&&
        key.nextGeneration==active->generation+(((loadStorage.transition.image&&Config::Get().levelTogether)||(loadStorage.transition.state&&loadStorage.transition.cycle))&&!IsHost()&&!loadStorage.transition.awaitingImage?2:1)&&key.privateCatalog==0x100&&key.sharedCatalog==0x200);
    ++active->catalogReserves;if(!active->catalogAllowed)return false;active->catalogKey=key;return true;}
bool FullPlayerCatalogLifetimeCommitLoad(const FullPlayerCatalogLoadReservation& key){
    assert(SameKey(key,active->catalogKey)&&!active->catalogCommitted&&key.oldGeneration==active->generation);
    active->catalogCommitted=true;++active->catalogCommits;return true;}
unsigned testKeptFirst=0;
bool FullPlayerCatalogLifetimeKeepFirst(const FullPlayerCatalogLoadReservation& key){
    if(!active->catalogCommitted||key.nextGeneration!=key.oldGeneration+2||active->generation!=key.oldGeneration+1)return false;
    ++testKeptFirst;active->catalogKey.nextGeneration=key.oldGeneration+1;return true;}
bool FullPlayerCatalogLifetimeFinishLoad(const FullPlayerCatalogLoadReservation& key){
    assert(SameKey(key,active->catalogKey)&&active->catalogCommitted&&key.nextGeneration==active->generation);
    ++active->catalogFinishes;return active->catalogFinish;}
void FullPlayerCatalogLifetimeCancelLoad(const FullPlayerCatalogLoadReservation& key){
    if(SameKey(key,active->catalogKey)&&!active->catalogCommitted)active->catalogKey={};}
bool testLocalDeathSeen=false; // full_player_death.cpp: the host's own player reached the native death report
// full_player_copy.cpp: the last copy is abandoned and the next one starts as the first of a process ("" done).
unsigned testStartOvers=0;const char* testStartOverRefusal="";
const char* FullPlayerCopyStartOver(const char*){if(*testStartOverRefusal)return testStartOverRefusal;++testStartOvers;active->retiredSerial=0;return "";}
FullPlayerCatalogLifetimeSnapshot FullPlayerCatalogLifetimeRead(uintptr_t){return {};}
bool testNoCopy=false;bool FullPlayerCopyNone(){return testNoCopy;}
bool testBeatThere=true;       // alive_beat.cpp: the friend's process still speaks
bool AliveBeatThere(uint64_t){return testBeatThere;}
bool FullPlayerLocalDeathSeen(){return testLocalDeathSeen;}
// The seed is armed after the bootstrap and immediately before the one native load.
bool LootSeedArm(uint32_t seed,uint32_t generation,uint32_t next){
    assert(seed&&generation==active->generation&&next==generation+1);
    assert(loadStorage.replayMode||active->bootstrapCalls==active->nativeCalls+1);
    ++active->lootArms;active->lootArmed=seed;return active->lootHook;}
bool LootSeedFinish(uint32_t generation){assert(active->lootArms&&generation==active->generation);++active->lootFinishes;return active->lootApplies;}
void LootSeedCancel(const char*){++active->lootCancels;}
LootSeedSnapshot LootSeedRead(){LootSeedSnapshot s;s.reason=active->lootApplies?"seed_written_after_pool_restore":"no_native_pool_restore_in_this_load";return s;}
bool testHostMovie=false; // movie_relay.cpp: the host's own cutscene movie plays
bool MovieRelayHoldsImage(){return testHostMovie;}
bool testGameOver=false;  // spectate.cpp: the host's player is dead, its last save is about to load
bool SpectateGameOverActive(){return testGameOver;}
bool testHostBusy=false;  // join_arrival.cpp: the host's player works a brace, a lever, or is in a scene
bool JoinArrivalHostBusy(){return testHostBusy;}
bool testPlatformMoves=false;  // together.cpp: the last mission's small lift or trolley is on its way with the host
bool TogetherPlatformMoves(){return testPlatformMoves;}
bool RejoinInventoryFor(uint64_t peer,FullPlayerEquipmentState& out){
    if(!active->keptPeer||peer!=active->keptPeer)return false;out={};out.revision=active->keptRevision;return true;}
bool testFriendSaves=false,testSaveHolds=false;friend_saves::Source testSource=friend_saves::Source::None;unsigned freshFromSave=0;     // game/friend_saves.h
bool FriendSavesOn(){return testFriendSaves;}
bool FriendSavesHolds(const uint8_t*,size_t,uint64_t){return testFriendSaves&&testSaveHolds;}
friend_saves::Source FriendSavesFor(uint64_t peer,friend_saves::Friend& out){out={};out.peer=peer;out.bag.revision=1;out.health=640;out.maximum=1000;return testSource;}
bool FreshCheckpointRequest(uint32_t generation,uint64_t key,const FullPlayerEquipmentState* inventory,const FreshCheckpointFromSave* fromSave){
    if(fromSave){assert(inventory&&fromSave->health==640&&fromSave->maximum==1000);++freshFromSave;}
    assert(generation==active->generation&&key);if(!active->freshAvailable)return false;
    if(inventory){++active->freshWithInventory;active->freshInventoryRevision=inventory->revision;}
    ++active->freshRequests;active->freshGeneration=generation;active->freshKey=key;return true;}
const char* FreshCheckpointTake(uint64_t key,std::vector<uint8_t>& image){
    image.clear();if(key!=active->freshKey)return "no_request";
    if(!std::strcmp(active->freshResult,"ready")){image=active->freshImage;active->freshKey=0;return "ready";}
    if(std::strcmp(active->freshResult,"pending"))active->freshKey=0;
    return active->freshResult;}
void FreshCheckpointCancel(){++active->freshCancels;active->freshKey=0;}
const char* CheckpointTransitionIdentityRead(const level_manifest::Manifest& level,lw::Identity& identity){
    assert(&level==&TestHub());identity=HubIdentity();return "verified";}
namespace level_registry {const level_manifest::Manifest* FindByNativeName(const char* name){for(const auto* m:{&TestHub(),&Comms()})if(level_manifest::SameNativeName(*m,name))return m;return nullptr;}}
namespace level_transition_native {
const char* Target(const char* name,const level_manifest::Manifest*& target,lw::Identity& next){
    target=nullptr;next={};if(std::strcmp(active->targetVerdict,"verified"))return active->targetVerdict;
    assert(!std::strcmp(name,"Production\\TECH_Hub"));target=&TestHub();next=HubIdentity();return "verified";}
bool Activate(const level_manifest::Manifest& target){assert(&target==&TestHub());++active->activations;
    return active->activateAllowed&&active_level::Activate(target)&&&active_level::Manifest()==&target;}
// The native switch is the transition cycle's one native consumer, like CheckpointLoadSlot.
const char* Switch(const char* name){
    // A carried switch arms the next generation's bootstrap first; a host switching alone (carry by
    // image) arms it later, in the host-stays barrier, once the client loaded its image.
    if(loadStorage.transition.image)assert((IsHost()||Config::Get().levelTogether)&&loadStorage.phase==LoadPhase::Draining);
    else assert(active->bootstrapCalls==active->nativeCalls+1);
    if(active->retiredSerial)assert(active->catalogCommitted);
    // [net] level_together: the client's own switch has no bootstrap and no seed; its image load after it has both.
    if(loadStorage.transition.image&&!IsHost())++active->switches;else{++active->nativeCalls;++active->switches;}
    active->switchedTo=name;
    if(!std::strcmp(active->switchResult,"switch_queued"))active->switchState="queued";
    return active->switchResult;}
const char* SwitchState(){return active->switchState;}
// The swap of the player inside the level (game/player_swap.h): one held despawn per endpoint.
const char* Current(char (&name)[64],const level_manifest::Manifest*& target,lw::Identity& next){
    target=nullptr;next={};if(std::strcmp(active->targetVerdict,"verified"))return active->targetVerdict;
    if(&active_level::Manifest()==&Comms()){std::strcpy(name,"Production\\TECH_COMMS");target=&Comms();next=HubIdentity();next.archive=ArchiveOf(Comms());return "verified";}
    assert(&active_level::Manifest()==&TestHub());std::strcpy(name,"Production\\TECH_HUB");target=&TestHub();next=HubIdentity();return "verified";}
const level_manifest::Manifest* WorldLevel(){return active->world_;}
bool FollowWorld(char (&name)[64],const level_manifest::Manifest*& target,lw::Identity& next){
    return active->world_&&active_level::Activate(*active->world_)&&!std::strcmp(Current(name,target,next),"verified");}
void SwapRun(){assert(IsHost()&&loadStorage.phase==LoadPhase::Draining&&loadStorage.transition.swap);++active->swapRuns;active->swapSettled=false;}
bool SwapSettled(){return active->swapSettled;}
bool testScreenFades=false;unsigned testFadeWatches=0;
bool ScreenFades(){return testScreenFades;}
void WatchFade(){assert(!IsHost());++testFadeWatches;}
// The shadow run's native side (game/level_state_native.h): what an endpoint's game would write, and what it was given.
bool testShadow=false,testStateFails=false;unsigned testStateForgets=0;
struct TestState {bool order=false,have=false;const char* result="idle";level_state::Frozen written,given;level_state::Raw raw;};
TestState testStates[3];TestState& Mine(){return testStates[active->id];}
bool StateShadow(){return testShadow;}
bool testStateNative=true;bool StateNative(){return testStateNative;}
void StateCapture(){assert(IsHost()&&testShadow);Mine().order=true;Mine().result="armed";}
bool StateTake(level_state::Frozen& out){auto& m=Mine();if(!m.have)return false;m.have=false;out=m.written;return true;}
void StateApply(level_state::Frozen&& f){assert(!IsHost()&&testShadow);auto& m=Mine();m.given=std::move(f);m.result=testStateFails?"load_functions_faulted":"applied";}
void StateForget(){++testStateForgets;}
const char* StateResult(){return Mine().result;}
bool StateRead(level_state::Raw& out){out=Mine().raw;return true;}
std::string PictureJson(){return "{}";}
bool SwapReady(){return active->swapReady;}
bool WorldLoaded(){return active->worldLoaded;}
uint32_t WorldHalt(){return active->worldHalt;}
opening::World OpeningWorld(uint32_t generation,uint32_t){assert(generation==active->generation);return active->world;}
const char* testLoadedLevel="host_world_image_unreadable";const level_manifest::Manifest* testLoaded=nullptr;   // fresh_checkpoint.cpp: the loaded save's level
const char* LoadedLevel(){if(!testLoaded)return testLoadedLevel;const bool ok=active_level::Activate(*testLoaded);assert(ok);return "verified";}
bool OwnLoadWaits(uint32_t& ms){ms=active->ownLoadHeld?clockMs-active->ownLoadSince:0;return active->ownLoadHeld;}
bool OwnLoadTitle(){return active->ownLoadHeld&&active->ownLoadTitle;}
bool OwnLoadTitleStays(const char*){if(!active->ownLoadTitle||active->ownLoadCredits)return false;active->ownLoadHeld=false;++active->ownLoadStays;return true;}
bool OwnLoadGo(const char*){active->ownLoadHeld=false;++active->ownLoadRuns;return true;}
}
}
// A friend that did not get in asks again in the same process; the host's process is never asked for anything.
void JoinAgainTests(){
    using namespace aimp;const auto fresh=[](Endpoint& e){e.storage.stats.retries=0;};
    for(const bool hostEnds:{false,true}){
        // The admission behind the barrier fails (Session: LoadChannelRetry), or the host ends it (its Abort).
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);
        Complete(h,c);packets.clear();fresh(c);const auto nonce=c.storage.localNonce;const auto world=h.generation;
        if(hostEnds){Use(h);LoadChannelAbort("admission_attempt_over:player_physical");Save(h);assert(h.storage.stats.suspended);Deliver(c,Take(2,lw::Kind::Abort));}
        else{Use(c);assert(LoadChannelRetry("admission_attempt_over:player_physical"));Save(c);DeliverAll(h,1,lw::Kind::Abort);assert(h.storage.stats.suspended);}
        assert(c.storage.phase==LoadPhase::Draining&&c.storage.stats.retries==1&&c.storage.transition.retry&&!c.storage.stats.restartRequired&&c.storage.stats.transitioning);
        Use(c);assert(!LoadChannelArrival(false).arriving&&LoadChannelArrival(false).arriving&&!LoadChannelArrival(false).halt);Save(c);   // one tick without the cover, then again
        if(hostEnds){lw::Message late;late.kind=lw::Kind::Abort;(void)late;}
        Retire(c);Tick(c);assert(c.storage.phase==LoadPhase::Waiting&&c.storage.localNonce!=nonce&&!c.storage.stats.restartRequired);
        Use(c);assert(LoadChannelArrival(false).arriving&&LoadChannelArrival(false).halt);Save(c);                                          // nobody's world stands still
        testBeatThere=false;Use(c);assert(!LoadChannelArrival(false).arriving&&!LoadChannelArrival(false).halt);Save(c);testBeatThere=true;   // no picture is covered for a host that is gone
        Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&h.generation==world&&!h.storage.stats.restartRequired);
        assert(!HasPacket(1,lw::Kind::Hello));clockMs+=joinable::AttemptPauseMs(1)+100;Tick(c);assert(HasPacket(1,lw::Kind::Hello));           // after its pause
    }
    {   // Six attempts of one process, then the old end: this game starts again, the host's does not.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        c.storage.stats.retries=joinable::kAttempts;Use(c);assert(!LoadChannelRetry("x"));LoadChannelAbort("x");Save(c);assert(c.storage.stats.restartRequired);
        // Once both have played: [net] friend_comes_back = 0, an end is an end (as until 0.10.23).
        Fresh();Config::Get().friendComesBack=false;Endpoint a{{},1},b{{},2};a.generation=b.generation=0;a.fromSave=b.fromSave=true;a.save=b.save=TechHub(1);Complete(a,b);packets.clear();
        Use(b);LoadChannelNoteAdmitted();Save(b);assert(!b.storage.stats.retries);Use(a);LoadChannelAbort("gone");Save(a);Deliver(b,Take(2,lw::Kind::Abort));assert(b.storage.stats.restartRequired);
        Use(a);assert(!LoadChannelRetry("a host never"));Save(a);Config::Get().friendComesBack=true;
    }
    // Both have played and something throws the friend out: 0 the host's Abort, 1 its own copy, 2 its link (Session), 3 its own
    // player loads a save, 4 a minute of silence. Its game goes on, clears up and asks again under a new nonce; the host keeps its world.
    for(int why=0;why<5;++why){
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);
        Complete(h,c);packets.clear();fresh(c);Use(c);LoadChannelNoteAdmitted();Save(c);const auto nonce=c.storage.localNonce;const auto world=h.generation;
        if(why==0){Use(h);LoadChannelAbort("native_contexts_require_process_restart");Save(h);assert(h.storage.stats.suspended);Deliver(c,Take(2,lw::Kind::Abort));}
        if(why==1){c.restart=true;Tick(c);}
        if(why==2){Use(c);assert(LoadChannelComeBack("player_link:peer_timeout_restart_required"));Save(c);}
        if(why==3){c.raw.state=checkpoint_state::kLoad;Tick(c);                                     // its own load is over first, however long that takes
            c.ownersIdle=true;Retire(c);for(int i=0;i<40;++i){clockMs+=1000;Tick(c);}assert(c.storage.phase==LoadPhase::Draining&&!c.storage.stats.restartRequired);
            c.raw.state=0;++c.generation;}
        if(why==4){clockMs+=PeerTimeoutMs+1000;Tick(c);}
        const auto& s=c.storage.stats;
        assert(c.storage.phase==LoadPhase::Draining&&c.storage.transition.retry&&!s.restartRequired&&s.comeBacks==1&&*s.comeBackReason&&!s.playedTogether);
        if(why){DeliverAll(h,1,lw::Kind::Abort);assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired);}
        if(why==1)++c.generation;          // ... and a load of its own while it clears up
        c.restart=false;Retire(c);Tick(c);Tick(c);
        assert(c.storage.phase==LoadPhase::Waiting&&c.storage.localNonce!=nonce&&!c.storage.stats.restartRequired&&c.storage.stats.transitionImageWait);
        Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&h.generation==world&&!h.storage.stats.restartRequired);
        clockMs+=joinable::AttemptPauseMs(1)+100;Tick(c);assert(HasPacket(1,lw::Kind::Hello));
    }
    for(const bool on:{false,true}){   // The host quits: a minute later there is no lobby pair any more. This game waits through that, for as long as it takes (it closed itself).
        Fresh();Config::Get().joinImage="auto";Config::Get().friendComesBack=on;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);
        Complete(h,c);packets.clear();fresh(c);Use(c);LoadChannelNoteAdmitted();Save(c);const auto nobody=[&]{Use(c);LoadChannelTick(0,nullptr,0,c.ownersIdle,c.restart);Save(c);};
        const auto& s=c.storage.stats;nobody();assert(s.restartRequired==!on);
        if(on){assert(c.storage.phase==LoadPhase::Draining&&s.comeBacks==1);c.restart=false;Retire(c);for(int i=0;i<4;++i)nobody();
            assert(c.storage.phase==LoadPhase::Waiting&&s.host==1&&s.peer==1&&!std::strcmp(s.transitionMode,"retry"));
            for(int i=0;i<300;++i){clockMs+=1000;nobody();assert(c.storage.phase==LoadPhase::Waiting&&!s.restartRequired);}
            packets.clear();clockMs+=2000;Tick(c);assert(HasPacket(1,lw::Kind::Hello));}                                             // and it asks on, for the day the host is back
        Config::Get().friendComesBack=true;
    }
    for(int when=0;when<2;++when){   // Its player loads a save of its own while it waits for the host, or while the barrier opens: that world first, then the host is asked again.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);
        Complete(h,c);packets.clear();fresh(c);Use(c);LoadChannelNoteAdmitted();assert(LoadChannelComeBack("x"));Save(c);c.restart=false;Retire(c);Tick(c);Tick(c);
        const auto& s=c.storage.stats;assert(c.storage.phase==LoadPhase::Waiting);
        if(when==1){Use(c);loadStorage.phase=LoadPhase::Preparing;loadStorage.started=loadStorage.lastPeerAt=clockMs;loadStorage.beforeGeneration=c.generation;Save(c);++c.generation;Tick(c);
            assert(c.storage.phase==LoadPhase::Waiting&&!s.restartRequired);}
        else{c.raw.state=checkpoint_state::kLoad;packets.clear();for(int i=0;i<5;++i){clockMs+=1000;Tick(c);assert(!HasPacket(1,lw::Kind::Hello)&&!std::strcmp(s.state,"waiting_for_the_own_load"));}
            c.raw.state=0;c.worldReady=false;clockMs+=1000;Tick(c);assert(!HasPacket(1,lw::Kind::Hello));++c.generation;clockMs+=1000;Tick(c);assert(!HasPacket(1,lw::Kind::Hello));c.worldReady=true;}
        clockMs+=joinable::AttemptPauseMs(3)+100;Tick(c);Tick(c);assert(HasPacket(1,lw::Kind::Hello)&&!s.restartRequired&&c.storage.phase==LoadPhase::Waiting);
    }
    for(int how=0;how<4;++how){   // The host ends it, or is gone, while this game clears up for its game over or for other clothes.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);
        Complete(h,c);packets.clear();fresh(c);Use(c);LoadChannelNoteAdmitted();
        auto& t=loadStorage.transition;t.active=t.image=true;t.swap=how%2==0;t.reload=!t.swap;t.fromSequence=loadStorage.stats.sequence;EnterDraining("test");Save(c);c.restart=true;c.ownersIdle=false;
        const auto& s=c.storage.stats;Use(c);if(how<2)FailLoad("peer_aborted_restart_required",false);else LoadChannelRemove(1);Save(c);
        assert(c.storage.phase==LoadPhase::Draining&&c.storage.transition.retry&&!c.storage.transition.reload&&s.comeBacks==1&&!s.restartRequired);
        c.ownersIdle=true;c.restart=false;Retire(c);Tick(c);Tick(c);assert(c.storage.phase==LoadPhase::Waiting&&!s.restartRequired);
    }
    {   // Loaded, not admitted yet, and its copy is lost: an attempt like any other, not the end of its game.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();fresh(c);
        c.restart=true;Tick(c);assert(c.storage.phase==LoadPhase::Draining&&c.storage.transition.retry&&c.storage.stats.retries==1&&!c.storage.stats.comeBacks&&!c.storage.stats.restartRequired);
    }
    {   // Not for ever: the fifth time within ten minutes is the old end. Not for another host or a third player, and never the host.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();fresh(c);
        Use(h);LoadChannelNoteAdmitted();assert(!LoadChannelComeBack("x"));Save(h);
        Use(c);LoadChannelNoteAdmitted();
        for(const char* other:{"requires_exactly_two_admitted_players","authority_or_peer_changed_restart_required"})assert(!LoadChannelComeBack(other));
        for(unsigned i=0;i<joinable::ComeBacks::kMost;++i)loadStorage.comeBacks.Take(clockMs);
        assert(!LoadChannelComeBack("x"));LoadChannelAbort("x");Save(c);assert(c.storage.stats.restartRequired);
    }
    {   // Before anything native has happened: only another Hello.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;   // both at the title screen: a barrier, no image
        Prepare(h,c);fresh(c);packets.clear();const auto nonce=c.storage.localNonce;
        clockMs+=PrepareTimeoutMs+1000;c.ownersIdle=false;c.storage.lastPeerAt=clockMs;Tick(c);
        assert(c.storage.phase==LoadPhase::Waiting&&c.storage.localNonce!=nonce&&c.storage.stats.retries==1&&!c.storage.stats.restartRequired&&!c.storage.stats.hostNonce);
        // A host with another build is not asked again.
        Use(c);LoadChannelAbort("peer_build_assets_or_checkpoint_mismatch");Save(c);assert(c.storage.stats.restartRequired);
    }
    {   // A session that ended on purpose leaves a host a friend can come back to.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelConclude("level_exit_reached"));assert(loadStorage.stats.restartRequired&&loadStorage.stats.concluded);
        assert(LoadChannelHostKeep());assert(loadStorage.stats.suspended&&!loadStorage.stats.restartRequired&&!loadStorage.stats.concluded);Save(h);
        Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting);
    }
    {   // The host goes to the title: the copy first, then the menu; no world is waited for, and a friend can come as soon as the copy is gone.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        const auto generation=h.generation;h.ownLoadHeld=h.ownLoadTitle=true;h.ownLoadSince=clockMs;Use(h);LoadChannelAbort("host_goes_to_the_title");Save(h);h.ownersIdle=false;Tick(h);Tick(h);
        assert(h.storage.stats.suspended&&State(h,"own_load_waits_for_the_copy")&&!h.ownLoadRuns&&!h.storage.stats.restartRequired);
        h.ownersIdle=true;Retire(h);Tick(h);Tick(h);
        assert(h.ownLoadRuns==1&&h.generation==generation&&h.storage.phase==LoadPhase::Waiting&&!h.storage.stats.suspended&&!h.storage.stats.restartRequired&&!h.storage.stats.catalogReserved);
        // A copy that does not go: the menu is not entered with it, the host stays in its world and is told; only the credits, which have no world, go on.
        for(const bool credits:{false,true}){
        Fresh();Config::Get().joinImage="auto";Endpoint g{{},1},f{{},2};g.generation=f.generation=0;g.fromSave=f.fromSave=true;g.save=f.save=TechHub(1);Complete(g,f);packets.clear();
        g.ownLoadHeld=g.ownLoadTitle=true;g.ownLoadSince=clockMs;Use(g);LoadChannelAbort("host_goes_to_the_title");Save(g);g.ownersIdle=false;Tick(g);assert(!g.ownLoadRuns);
        g.ownLoadCredits=credits;clockMs+=OwnLoadWaitMs+100;Tick(g);assert(!g.ownLoadRuns&&!g.ownLoadStays&&g.ownLoadHeld);
        clockMs+=friend_out::kCopyMs;Tick(g);assert(g.ownLoadRuns==unsigned(credits)&&g.ownLoadStays==unsigned(!credits)&&!g.ownLoadHeld&&g.storage.stats.suspended&&!g.storage.stats.restartRequired&&(g.storage.stats.titleRefusedAt!=0)==!credits);
        }
    }
    {   // The friend leaves by its own hand: over for its process, it does not come back by itself; the host loses this peer alone and waits for the next.
        Fresh();Config::Get().joinImage="auto";Config::Get().friendComesBack=true;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        Use(h);assert(!LoadChannelLeave("left"));Save(h);
        Use(c);assert(LoadChannelLeave("left")&&loadStorage.stats.concluded&&loadStorage.stats.restartRequired&&!loadStorage.stats.comeBacks&&loadStorage.phase==LoadPhase::Failed&&!LoadChannelLeave("left"));
        assert(!LoadChannelComeBack("peer_timeout_restart_required")&&!LoadChannelRetry("x"));Save(c);
        DeliverAll(h,1,lw::Kind::Abort);assert(h.storage.stats.suspended&&!h.storage.stats.concluded&&!h.storage.stats.restartRequired);
        Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting);
    }
    {   // The copy's catalogs cannot be proven in the new world: ten seconds, then the next copy starts with its own, and the host takes the friend in.
        Fresh();Config::Get().joinImage="auto";testStartOvers=0;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);LoadChannelAbort("host_loads_its_own_save");Save(h);Retire(h);h.catalogFinish=false;Tick(h);Tick(h);assert(h.ownLoadRuns==1);
        h.generation++;Tick(h);assert(h.storage.stats.suspended&&State(h,"waiting_native_cross_load_catalog_readback"));
        for(int i=0;i<12;++i){clockMs+=1000;Tick(h);}
        assert(testStartOvers==1&&h.storage.phase==LoadPhase::Waiting&&!h.storage.stats.suspended&&!h.storage.stats.restartRequired&&!h.storage.processConsumed);
    }
}
void HostStaysTests();
void Transitions(){
    using namespace aimp;unsigned scenarios=0;
    {   // Wire: round trip, and every malformed field refused.
        ++scenarios;tw::Message m;m.kind=tw::Kind::Announce;m.hostNonce=7;m.clientNonce=9;m.sequence=1;m.generation=4;
        m.archive[3]=1;assert(tw::SetName(m,"Production\\TECH_Hub"));uint8_t b[tw::Bytes];assert(tw::Encode(m,b,sizeof(b)));
        tw::Message d;assert(tw::Decode(b,sizeof(b),d)&&d.kind==m.kind&&d.hostNonce==7&&d.clientNonce==9&&d.sequence==1&&
            d.generation==4&&d.archive==m.archive&&!std::strcmp(d.name,"Production\\TECH_Hub"));
        assert(!tw::Decode(b,sizeof(b)-1,d));
        auto bad=[&](auto edit){uint8_t c[tw::Bytes];std::memcpy(c,b,sizeof(c));edit(c);tw::Message x;return !tw::Decode(c,sizeof(c),x);};
        assert(bad([](uint8_t* c){c[6]=0;})&&bad([](uint8_t* c){c[6]=4;})&&bad([](uint8_t* c){c[130]=1;})&&bad([](uint8_t* c){c[0]^=1;}));
        assert(bad([](uint8_t* c){std::memset(c+32,0,32);})&&bad([](uint8_t* c){std::memset(c+64,0,64);})&&bad([](uint8_t* c){std::memset(c+64,'A',64);}));
        assert(bad([](uint8_t* c){std::memset(c+8,0,8);})&&bad([](uint8_t* c){std::memset(c+24,0,4);})&&bad([](uint8_t* c){c[64]=1;}));
        tw::Message n;assert(!tw::SetName(n,"")&&!tw::SetName(n,nullptr)&&!tw::SetName(n,std::string(64,'x').c_str()));
        // Byte 128: the mode (0 carry, 1 image); anything else is refused.
        assert(!d.image&&b[128]==0);m.image=true;assert(tw::Encode(m,b,sizeof(b))&&b[128]==1&&tw::Decode(b,sizeof(b),d)&&d.image);
        assert(bad([](uint8_t* c){c[128]=3;})&&bad([](uint8_t* c){c[129]=3;})&&bad([](uint8_t* c){c[130]=1;})&&bad([](uint8_t* c){c[128]=0;c[129]=1;}));
        m.swap=true;assert(tw::Encode(m,b,sizeof(b))&&b[129]==1&&tw::Decode(b,sizeof(b),d)&&d.swap&&!d.reload&&d.image);   // byte 129: only with image
        m.reload=true;assert(tw::Encode(m,b,sizeof(b))&&b[129]==2&&tw::Decode(b,sizeof(b),d)&&d.swap&&d.reload);m.swap=false;assert(!tw::Encode(m,b,sizeof(b)));m.swap=true;m.reload=false;
        {tw::Message r=m;r.kind=tw::Kind::Request;r.image=false;r.request=3;r.archive={};assert(tw::Encode(r,b,sizeof(b))&&tw::Decode(b,sizeof(b),d)&&d.swap&&d.request==3);}
    }
    {   // image needs a host that keeps its world: with join_image = file it is carried as carry.
        ++scenarios;Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(h);
        assert(!h.storage.transition.image&&!std::strcmp(h.storage.stats.transitionMode,"carry"));
        tw::Message m;auto announce=TakeTransition(2,tw::Kind::Announce);
        assert(tw::Decode(announce.bytes.data(),unsigned(announce.bytes.size()),m)&&!m.image);
    }
    {   // The whole carry: hold, announce, accept, drain, sequence 2 with the level identity, native
        // switch on both (no CHSV load, no loot seed), Loaded/Resume/Active, carried.
        ++scenarios;Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        const uint32_t hg=h.generation,cg=c.generation;const auto loads=h.storage.stats.nativeLoadCount;const auto arms=h.lootArms;
        Use(h);const char* why="";assert(LoadChannelTransitionBegin("Production\\TECH_Hub",&why));Save(h);
        assert(!std::strcmp(why,"level_transition_announced")&&h.storage.stats.transitioning&&!h.storage.stats.gameplayReady);
        assert(IsTransitionState(h,"announced")&&h.storage.transition.fromSequence==1);
        // Not accepted yet: no next cycle even when drained, and the announcement repeats each second.
        Retire(h);Tick(h);assert(h.storage.phase==LoadPhase::Draining&&!HasPacket(2,lw::Kind::Prepare));
        clockMs+=1000;Tick(h);assert(HasTransition(2,tw::Kind::Announce));
        auto announce=TakeTransition(2,tw::Kind::Announce);TakeTransition(2,tw::Kind::Announce);
        Deliver(c,announce);assert(c.storage.stats.transitioning&&!c.storage.stats.gameplayReady&&IsTransitionState(c,"draining"));
        Deliver(c,announce);assert(HasTransition(1,tw::Kind::Accept)); // a repeated Announce is answered again
        while(HasTransition(1,tw::Kind::Accept))Deliver(h,TakeTransition(1,tw::Kind::Accept));
        assert(h.storage.transition.peerAccepted&&h.storage.peerBeforeGeneration==cg);
        // Draining waits for the copy's native retirement; its restart latch is not a failure here.
        c.restart=true;Tick(c);assert(c.storage.phase==LoadPhase::Draining&&!c.storage.stats.restartRequired);c.restart=false;
        Tick(c);assert(c.storage.phase==LoadPhase::Draining);
        Tick(h);assert(h.storage.phase==LoadPhase::Preparing&&h.storage.stats.sequence==2&&h.storage.identity==HubIdentity());
        assert(h.storage.stats.lootSeed==loot_seed::Choose(h.storage.stats.hostNonce,h.storage.stats.clientNonce,2));
        // The client, still draining, ignores the next cycle's Prepare instead of failing on its identity.
        Deliver(c,Take(2,lw::Kind::Prepare));assert(c.storage.phase==LoadPhase::Draining&&!c.storage.stats.restartRequired);
        Retire(c);Tick(c);assert(c.storage.phase==LoadPhase::Preparing&&c.storage.stats.sequence==2&&c.storage.identity==HubIdentity());
        assert(HasPacket(1,lw::Kind::Ready));
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        assert(h.switches==1&&h.switchedTo=="Production\\TECH_Hub"&&h.activations==1&&IsTransitionState(h,"switching"));
        assert(h.storage.stats.catalogCommitted&&h.lootArms==arms&&h.storage.stats.nativeLoadCount==loads+1);
        auto commit=Take(2,lw::Kind::Commit);Deliver(c,commit);Tick(c);assert(c.switches==1&&c.activations==1);
        // Requested, not loaded: the unchanged generation is no evidence.
        Tick(h);Tick(c);assert(!h.storage.stats.gameplayReady&&!c.storage.stats.gameplayReady);
        h.switchState=c.switchState="requested";
        h.generation++;c.generation++;h.worldReady=c.worldReady=true;
        Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.storage.stats.transitions==1&&c.storage.stats.transitions==1&&IsTransitionState(h,"carried")&&IsTransitionState(c,"carried"));
        assert(h.storage.stats.generation==hg+1&&c.storage.stats.generation==cg+1&&!h.storage.stats.transitioning&&h.storage.stats.transitionCycle);
        assert(h.storage.stats.catalogReady&&c.storage.stats.catalogReady&&!h.storage.stats.restartRequired&&!c.storage.stats.restartRequired);
        Deliver(c,commit);Tick(c);assert(c.switches==1); // a late Commit never switches twice
    }
    {   // The client's own exit: asked of the host each second, taken once, over with the announce; a second client
        // process (new nonce) counts from 1 again and is still heard.
        ++scenarios;Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        Use(h);LoadChannelTransitionRequest("Production\\TECH_Hub",3);Save(h);Tick(h);assert(!HasTransition(2,tw::Kind::Request)); // never a host
        Use(c);LoadChannelTransitionRequest("Production\\TECH_Hub",3);LoadChannelTransitionRequest("Production\\TECH_Hub",3);Save(c);
        Tick(c);assert(HasTransition(1,tw::Kind::Request));auto ask=TakeTransition(1,tw::Kind::Request);
        tw::Message m;assert(tw::Decode(ask.bytes.data(),unsigned(ask.bytes.size()),m)&&m.exit==3&&m.request==1&&!std::strcmp(m.name,"Production\\TECH_Hub"));
        Tick(c);assert(!HasTransition(1,tw::Kind::Request));clockMs+=1000;Tick(c);assert(HasTransition(1,tw::Kind::Request));
        Deliver(h,ask);Deliver(h,TakeTransition(1,tw::Kind::Request));
        assert(h.storage.stats.transitionRequests==1&&h.storage.stats.transitionRequestExit==3&&
            !std::strcmp(h.storage.stats.transitionRequestLevel,"Production\\TECH_Hub")&&h.storage.phase==LoadPhase::Playing);
        {tw::Message n=m;n.request=0;uint8_t b[tw::Bytes];assert(!tw::Encode(n,b,sizeof(b)));n.request=2;n.exit=0;assert(tw::Encode(n,b,sizeof(b)));
         n.kind=tw::Kind::Accept;n.archive[0]=1;assert(!tw::Encode(n,b,sizeof(b)));}   // a request's fields on nothing else
        h.storage.exitRequest.nonce=99;Deliver(h,ask);assert(h.storage.stats.transitionRequests==2); // the same serial of another process
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub"));Save(h);
        Deliver(h,ask);assert(h.storage.stats.transitionRequests==2);   // under way
        Deliver(c,TakeTransition(2,tw::Kind::Announce));clockMs+=1000;Tick(c);
        assert(!HasTransition(1,tw::Kind::Request)&&!c.storage.exitRequest.active);
        // transition.image outlives a finished image transition and must not silence the next exit.
        Fresh();Endpoint a{{},1},b{{},2};Complete(a,b);packets.clear();b.storage.transition.image=true;
        Use(b);LoadChannelTransitionRequest("Production\\SCI_Hub",2);Save(b);Tick(b);assert(HasTransition(1,tw::Kind::Request));
    }
    {   // A client without the destination refuses; the host ends the session as a level exit.
        ++scenarios;Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();c.targetVerdict="level_transition_destination_not_a_session_level";
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub"));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));assert(c.storage.phase==LoadPhase::Playing&&c.storage.stats.gameplayReady);
        Deliver(h,TakeTransition(1,tw::Kind::Refuse));
        assert(h.storage.stats.concluded&&h.storage.stats.restartRequired&&State(h,"level_transition_refused_by_peer"));
        Deliver(c,Take(2,lw::Kind::Conclude));assert(c.storage.stats.concluded&&State(c,"peer_concluded_session_no_relaunch"));
    }
    {   // The host cannot carry what it does not accept, or outside Playing: false, nothing sent.
        ++scenarios;Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();h.targetVerdict="level_transition_destination_not_registered";
        Use(h);const char* why="";assert(!LoadChannelTransitionBegin("Production\\TECH_Hub",&why));Save(h);
        assert(!std::strcmp(why,"level_transition_destination_not_registered")&&packets.empty()&&h.storage.phase==LoadPhase::Playing);
        Fresh();Endpoint a{{},1},b{{},2};Prepare(a,b);packets.clear();Use(a);assert(!LoadChannelTransitionBegin("Production\\TECH_Hub",&why));Save(a);
        assert(!std::strcmp(why,"level_transition_requires_a_playing_session")&&packets.empty());
        Use(b);assert(!LoadChannelTransitionBegin("Production\\TECH_Hub",&why));Save(b); // never a client
    }
    {   // A drain that never completes ends the session (session_timeouts.h), and a refused native switch too.
        ++scenarios;Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub"));Save(h);Deliver(c,TakeTransition(2,tw::Kind::Announce));
        Deliver(h,TakeTransition(1,tw::Kind::Accept));h.restart=true;
        // The repeated Announce and its Accept keep both alive; only the drain bound ends it.
        for(uint32_t waited=0;waited<=session_timeouts::kLevelTransitionDrainMs&&!h.storage.stats.restartRequired;waited+=1000){
            clockMs+=1000;Tick(h);
            while(HasTransition(2,tw::Kind::Announce))Deliver(c,TakeTransition(2,tw::Kind::Announce));
            while(HasTransition(1,tw::Kind::Accept))Deliver(h,TakeTransition(1,tw::Kind::Accept));
        }
        assert(h.storage.stats.restartRequired&&State(h,"level_transition_drain_timeout_restart_required"));
        Fresh();Endpoint a{{},1},b{{},2};Complete(a,b);packets.clear();
        Use(a);assert(LoadChannelTransitionBegin("Production\\TECH_Hub"));Save(a);Deliver(b,TakeTransition(2,tw::Kind::Announce));
        Deliver(a,TakeTransition(1,tw::Kind::Accept));Retire(a);Retire(b);Tick(a);Tick(b);
        DeliverAll(a,1,lw::Kind::Ready);Tick(a);assert(a.switches==1);
        a.switchState="failed:level_entry_not_found";Tick(a);
        assert(a.storage.stats.restartRequired&&State(a,"level_transition_native_switch_failed_restart_required"));
    }
    std::printf("load level transition: %u scenarios PASS (wire, carry with sequence 2 and level identity, refusal, guards)\n",scenarios);
}
// [net] level_transition = state: one load. 0 alike; 1 nothing of the host's comes; 2 it cannot be taken over; 3 the worlds differ; 4 the host would
// restore its last visit; 5 the friend is lost while both load; 6 the level is not known to come out alike: by image from the start.
void StateTests(){
    using namespace aimp;namespace nat=level_transition_native;namespace lsn=level_state;
    for(const int fault:{0,1,2,3,4,5,6}){
        nat::testShadow=true;nat::testStateFails=fault==2;for(auto& m:nat::testStates)m=nat::TestState{};testKeptFirst=0;
        auto& hs=nat::testStates[1];auto& cs=nat::testStates[2];
        hs.written.header.assign(lsn::HeaderBytes,7);hs.written.stream.assign(1436,9);hs.written.table={{1,2,3},{4,5,6}};hs.written.rng=77;if(fault==4)hs.written.missionSave[0]=5;
        hs.raw.table=cs.raw.table={{1,2,3},{4,5,6}};if(fault==3)hs.raw.table[1].value=8;                      // a value the friend never has
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Config::Get().arrivalSpread=false;nat::testStateNative=fault!=6;
        Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);
        Complete(h,c);packets.clear();Config::Get().arrivalSpread=true;
        for(auto* e:{&h,&c}){e->storage.hostStays=e->storage.stats.hostStays=true;}      // as after an image: the last change went by one
        const auto world=h.generation,mine=c.generation;const auto points=c.arrivalOffers;
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,false,true));Save(h);
        if(fault==6){assert(h.storage.transition.image&&!h.storage.transition.state);nat::testStateNative=true;continue;}
        assert(h.storage.transition.state&&!h.storage.transition.image&&!std::strcmp(h.storage.stats.transitionMode,"state"));
        Deliver(c,TakeTransition(2,tw::Kind::Announce));assert(c.storage.transition.state);Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(h);Retire(c);Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Ready);
        const auto states=[&](uint64_t to){std::vector<Packet> out;for(auto i=packets.begin();i!=packets.end();){lsn::Message m;
            if(i->to==to&&lsn::Decode(i->bytes.data(),unsigned(i->bytes.size()),m)){out.push_back(*i);i=packets.erase(i);}else ++i;}return out;};
        Tick(h);assert(h.switches==1&&hs.order&&states(2).empty()&&!h.storage.spread);
        const auto holds=[&](bool decided){Use(c);const bool held=LoadChannelHoldsDice(decided);Save(c);return held;};
        DeliverAll(c,2,lw::Kind::Prepare);Tick(c);DeliverAll(c,2,lw::Kind::Commit);Tick(c);assert(!c.switches&&!holds(false)&&c.storage.phase==LoadPhase::Loading);   // waits for the state
        if(fault==1){clockMs+=StateWaitMs;Tick(c);}
        else{hs.have=true;Tick(h);auto sent=states(2);assert(sent.size()==1);Deliver(c,sent[0]);Tick(c);}
        h.switchState=c.switchState="requested";
        if(fault==1||fault==4){       // without the state, or with one that restores: straight on by image, each from its own switch
            assert(c.storage.phase==LoadPhase::Draining&&c.storage.transition.image&&c.storage.transition.converted&&!c.switches);
            auto verdict=states(1);assert(verdict.size()==1);Deliver(h,verdict[0]);assert(h.storage.phase==LoadPhase::Draining&&h.storage.transition.image);
            DeliverAll(h,1,lw::Kind::Ready);assert(h.storage.phase==LoadPhase::Draining);    // the left cycle's, still on its way
            Tick(c);Tick(c);assert(c.switches==1&&c.storage.transition.together&&c.storage.stats.transitionImageWait);
            c.switchState="requested";c.generation++;Tick(c);assert(!c.storage.transition.together);
        }else{
            assert(c.switches==1&&holds(false));
            if(fault==5){
                Use(h);LoadChannelAbort("peer_link_lost");Save(h);assert(!h.storage.stats.restartRequired&&h.storage.phase==LoadPhase::Draining&&h.storage.transition.image);
                Tick(h);h.generation++;Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&IsTransitionState(h,"awaiting_image_client")&&!h.storage.stats.suspended);
                nat::testShadow=nat::testStateFails=false;continue;}
            // The friend's level stands first: covered, not halted, no Loaded before the host's world is known.
            c.generation++;Tick(c);
            const auto arrival=[&](Endpoint& e,bool admitted){Use(e);const auto w=LoadChannelArrival(admitted);Save(e);return w;};
            if(fault==0||fault==3){assert(c.storage.phase==LoadPhase::Loading&&!HasPacket(1,lw::Kind::Loaded)&&c.arrivalWant);
                const auto w=arrival(c,false);assert(w.arriving&&!w.halt);
                testPlaced=true;assert(!arrival(c,false).arriving);                                                   // its own world, its own place: shown while the host still loads
                Config::Get().arrivalShownEarly=false;assert(arrival(c,false).arriving);Config::Get().arrivalShownEarly=true;testPlaced=false;
                c.worldHalt=0x10;{const auto film=arrival(c,false);assert(!film.arriving&&!film.admitting);}c.worldHalt=0;}   // a film at the level's start is seen
            c.arrivalChosen=true;c.arrivalPoint[0]=9.f;clockMs+=300;Tick(c);
            h.generation++;Tick(h);
            if(fault==2){assert(c.storage.transition.converted&&!c.storage.stats.restartRequired);       // known as soon as its own level stands
                auto verdict=states(1);assert(verdict.size()==1);Deliver(h,verdict[0]);}
            else{
                auto raw=states(2);assert(raw.size()==1&&h.storage.localLoaded&&!h.storage.peerLoaded);Deliver(c,raw[0]);clockMs+=300;Tick(c);
                if(fault==3){assert(c.storage.phase==LoadPhase::Loading);clockMs+=StateCatchUpMs;Tick(c);}   // its values had time to get there
                if(fault==0){
                    assert(c.offeredPoint[0]==9.f&&c.arrivalOffers==points+1&&testKeptFirst==1&&c.storage.stats.catalogReady&&HasPacket(1,lw::Kind::Loaded)&&!h.arrivalWant);
                    Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
                    assert(h.storage.stats.gameplayReady&&c.storage.stats.gameplayReady&&h.generation==world+1&&c.generation==mine+1&&c.storage.stats.oneLoads==1&&h.storage.stats.oneLoads==1);
                    // Eight seconds later the two are compared once more, for the log alone.
                    hs.raw.table[0].value=99;clockMs+=StateLateMs;Tick(h);auto again=states(2);assert(again.size()==1);Deliver(c,again[0]);Tick(h);assert(states(2).empty());
                    assert(c.storage.stats.lateCompares==1&&c.storage.stats.lateDiffers==1&&c.storage.phase==LoadPhase::Playing);clockMs-=StateLateMs;
                    assert(!h.freshRequests&&c.switches==1&&holds(false)&&!holds(true)&&!holds(false));     // the host's beats came: over for good
                    {const auto w=arrival(c,false);assert(!w.arriving&&w.admitting);}{const auto w=arrival(c,true);assert(!w.admitting);}
                    nat::testShadow=nat::testStateFails=false;continue;}
                assert(c.storage.phase==LoadPhase::Draining&&c.storage.stats.oneLoadFallbacks==1&&!HasPacket(1,lw::Kind::Loaded));
                {const auto w=arrival(c,false);assert(w.arriving);}                          // no glimpse of the level in between
                auto verdict=states(1);assert(verdict.size()==1);Deliver(h,verdict[0]);assert(h.storage.phase==LoadPhase::Draining);
            }
            if(fault==3){assert(h.storage.stats.transitioning&&c.storage.stats.transitioning);Tick(c);assert(c.storage.phase==LoadPhase::Draining);}   // one tick for Session to retire the bootstrap
            Tick(c);
            assert(c.storage.phase==LoadPhase::Waiting&&c.storage.stats.transitionImageWait);
            {const auto w=arrival(c,false);assert(w.arriving&&w.halt);}
        }
        // Both on the image way, as with level_together. What the left cycle still had on its way changes nothing.
        while(!packets.empty()){const auto p=packets.front();packets.erase(packets.begin());Deliver(p.to==1?h:c,p);}
        assert(c.storage.phase==LoadPhase::Waiting&&!c.storage.stats.restartRequired&&!h.storage.stats.restartRequired);
        Tick(h);if(fault==1||fault==4)h.generation++;for(int i=0;i<4&&h.storage.phase!=LoadPhase::Waiting;++i)Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&IsTransitionState(h,"awaiting_image_client")&&h.generation==world+1);
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.freshRequests==1);
        auto live=TechHub(9);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);Tick(h);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);assert(c.storage.receive.staged);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;clockMs+=300;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&c.generation==mine+2&&IsTransitionState(c,"carried_by_image")&&!c.storage.stats.restartRequired&&!h.storage.stats.restartRequired);
        nat::testShadow=nat::testStateFails=false;
    }
    Config::Get().levelTogether=false;Config::Get().arrivalSpread=false;
    std::printf("load level state: one load, five ways back to the image, an unknown level PASS\n");
}
// Both went to TECH_HUB, the host's game came out in TECH_COMMS (a picture of the last visit), and both played on, apart.
void RealLevelTests(){
    using namespace aimp;namespace nat=level_transition_native;namespace lsn=level_state;namespace rl=real_level;
    const auto states=[&](uint64_t to){std::vector<Packet> out;for(auto i=packets.begin();i!=packets.end();){lsn::Message m;
        if(i->to==to&&lsn::Decode(i->bytes.data(),unsigned(i->bytes.size()),m)){out.push_back(*i);i=packets.erase(i);}else ++i;}return out;};
    // The friend loads the host's image of `live`.
    const auto image=[&](Endpoint& h,Endpoint& c,std::vector<uint8_t> live){
        clockMs+=3000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.freshRequests>=1);
        live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);Tick(h);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);assert(c.storage.receive.staged);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;clockMs+=300;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&!c.storage.stats.restartRequired&&!h.storage.stats.restartRequired&&h.level==c.level);};
    for(const bool hostWrong:{true,false}){     // one load: who comes out in the other level
        nat::testShadow=true;for(auto& m:nat::testStates)m=nat::TestState{};auto& hs=nat::testStates[1];auto& cs=nat::testStates[2];
        hs.written.header.assign(lsn::HeaderBytes,7);hs.written.stream.assign(1436,9);hs.written.table={{1,2,3}};hs.raw.table=cs.raw.table={{1,2,3}};
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Config::Get().arrivalSpread=false;
        Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        for(auto* e:{&h,&c})e->storage.hostStays=e->storage.stats.hostStays=true;
        const auto world=h.generation;
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,false,true));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(h);Retire(c);Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Ready);Tick(h);
        DeliverAll(c,2,lw::Kind::Prepare);Tick(c);DeliverAll(c,2,lw::Kind::Commit);Tick(c);hs.have=true;Tick(h);Deliver(c,states(2).at(0));Tick(c);
        assert(h.switches==1&&c.switches==1&&h.level==&TestHub());h.switchState=c.switchState="requested";
        h.world_=hostWrong?&Comms():&TestHub();c.world_=hostWrong?&TestHub():&Comms();
        h.generation++;Tick(h);
        if(hostWrong){       // it says so at once and keeps the world it has; the friend's load ends first
            auto told=states(2);assert(told.size()==1&&h.storage.phase==LoadPhase::Draining&&h.storage.transition.image);
            Deliver(c,told[0]);assert(c.storage.hostElsewhere&&c.storage.phase==LoadPhase::Loading&&c.switches==1);}
        c.generation++;clockMs+=300;Tick(c);assert(c.storage.phase==LoadPhase::Draining&&c.storage.transition.converted&&c.switches==1);
        if(!hostWrong){auto verdict=states(1);assert(verdict.size()==1);Deliver(h,verdict[0]);assert(h.storage.phase==LoadPhase::Draining);}
        for(int i=0;i<4;++i)Tick(c);for(int i=0;i<4&&h.storage.phase!=LoadPhase::Waiting;++i)Tick(h);
        assert(h.storage.phase==LoadPhase::Waiting&&c.storage.phase==LoadPhase::Waiting&&h.generation==world+1&&c.switches==1&&h.switches==1);
        assert(h.level==(hostWrong?&Comms():&TestHub())&&h.storage.stats.worldsElsewhere==(hostWrong?1u:0u));      // the level it really has
        packets.clear();c.world_=h.world_;image(h,c,hostWrong?TechComms(9):TechHub(9));assert(h.level==h.world_);
    }
    nat::testShadow=false;
    {   // Playing on, apart: two of the host's words, a second apart, and the friend asks for its image; the host's game goes on.
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=false;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);
        Complete(h,c);packets.clear();h.world_=c.world_=&TestHub();const auto world=h.generation;Use(c);LoadChannelNoteAdmitted();Save(c);
        for(int i=0;i<5;++i){clockMs+=1000;Tick(h);Tick(c);for(const auto& p:states(2))Deliver(c,p);for(const auto& p:states(1))Deliver(h,p);packets.clear();}
        assert(c.storage.phase==LoadPhase::Playing&&!c.storage.world.apart&&c.storage.stats.worldPeer==rl::Id("TECH_HUB"));
        h.world_=&Comms();clockMs+=1000;Tick(h);Deliver(c,states(2).at(0));assert(c.storage.phase==LoadPhase::Playing);      // one word may be from the moment of a change
        packets.clear();clockMs+=1000;Tick(h);Deliver(c,states(2).at(0));
        assert(c.storage.phase==LoadPhase::Draining&&c.storage.transition.retry&&c.storage.stats.worldRepairs==1&&!c.storage.stats.restartRequired);
        DeliverAll(h,1,lw::Kind::Abort);assert(h.storage.stats.suspended);Retire(c);Tick(c);Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&h.generation==world);
        packets.clear();c.world_=&Comms();image(h,c,TechComms(9));assert(h.level==&Comms()&&h.generation==world&&!h.storage.stats.restartRequired);
        for(int i=0;i<5;++i){clockMs+=1000;Tick(h);Tick(c);for(const auto& p:states(2))Deliver(c,p);packets.clear();}
        assert(c.storage.phase==LoadPhase::Playing&&c.storage.stats.worldRepairs==1);
        // A word of an earlier load says nothing.
        lsn::Message old;old.kind=lsn::Kind::World;old.hostNonce=c.storage.stats.hostNonce;old.clientNonce=c.storage.stats.clientNonce;old.sequence=c.storage.stats.sequence+1;old.world=old.active=5;
        const auto refused=c.storage.stats.rejected;Packet p;p.to=2;p.from=1;p.bytes=lsn::Encode(old);assert(p.bytes.size()==44);Deliver(c,p);assert(c.storage.stats.rejected==refused+1);
    }
    {   // A request from another level than the host's, or for the one it is in, is no exit of this world.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        h.world_=&Comms();c.world_=&TestHub();
        Use(c);LoadChannelTransitionRequest("Production\\TECH_Hub",5);Save(c);Tick(c);Deliver(h,TakeTransition(1,tw::Kind::Request));assert(!h.storage.stats.transitionRequests);
        c.world_=&Comms();clockMs+=1000;Tick(c);Deliver(h,TakeTransition(1,tw::Kind::Request));assert(h.storage.stats.transitionRequests==0);   // the same press, repeated: counted already
        Use(c);LoadChannelTransitionRequest("Production\\TECH_Hub",6);Save(c);clockMs+=1000;Tick(c);Deliver(h,TakeTransition(1,tw::Kind::Request));assert(h.storage.stats.transitionRequests==1);
    }
    std::printf("load real level: the host's or the friend's game elsewhere at the arrival, two levels while playing PASS\n");
}
// A level change never ends with one of the two (mission 4 to TECH_HUB with the Alien out of its vent): the friend's
// drain hangs, its game is started again, the host's exit has been taken. 0: exactly that; 1: the friend's process is silent; 2: it never answers;
// 3: the friend gives its copy up and both meet by image; 4: the host gives it up.
void ChangeGoesOnTests(){
    using namespace aimp;namespace nat=level_transition_native;
    const auto begin=[](Endpoint& h,Endpoint& c,bool accept){
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Config::Get().arrivalSpread=false;testBeatThere=true;
        h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,false,true));Save(h);assert(h.storage.transition.state);
        if(accept){Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));assert(c.storage.transition.state);}};
    const auto read=[](Endpoint& e){Use(e);const auto s=LoadChannelRead();Save(e);return s;};
    const auto alone=[](const Endpoint& h){return h.storage.phase==LoadPhase::Draining&&h.storage.transition.alone&&h.storage.transition.image&&!h.storage.stats.restartRequired&&!h.storage.stats.suspended;};
    // The host's level loads whatever happens, and it waits there for whoever asks.
    const auto arrives=[](Endpoint& h){const auto world=h.generation;for(int i=0;i<3&&!h.switches;++i)Tick(h);
        assert(h.switches==1&&h.switchedTo=="Production\\TECH_Hub"&&h.storage.phase==LoadPhase::Draining);
        h.switchState="requested";h.generation++;Tick(h);h.ownersIdle=true;h.restart=false;Tick(h);
        assert(h.storage.phase==LoadPhase::Waiting&&h.generation==world+1&&h.level==&TestHub()&&!h.storage.stats.restartRequired&&!h.storage.stats.suspended);};
    nat::testShadow=true;for(auto& m:nat::testStates)m=nat::TestState{};
    for(const int fault:{0,1,2,3,4}){
        Endpoint h{{},1},c{{},2};begin(h,c,fault!=2);const auto mine=c.generation;
        if(fault<=2){
            Retire(h);Tick(h);assert(h.storage.phase==(fault==2?LoadPhase::Draining:LoadPhase::Preparing));
            if(fault!=2){c.ownersIdle=false;c.restart=true;Tick(c);assert(c.storage.phase==LoadPhase::Draining&&read(c).draining);}
            packets.clear();Endpoint next{{},2};next.generation=0;
            if(fault==0){ArmSave(next,TechComms(1));Tick(next);DeliverAll(h,1,lw::Kind::Hello);assert(alone(h));}
            else if(fault==1){clockMs+=ChangeSilentMs+100;Tick(h);assert(!h.storage.transition.alone);testBeatThere=false;Tick(h);assert(alone(h));testBeatThere=true;}
            else{clockMs+=ChangeAcceptMs+100;Tick(h);assert(alone(h));Tick(h);}
            if(fault){ArmSave(next,TechComms(1));Tick(next);}
            packets.erase(std::remove_if(packets.begin(),packets.end(),[](const Packet& p){return p.to==2;}),packets.end());
            clockMs+=1000;Tick(next);DeliverAll(h,1,lw::Kind::Hello);assert(alone(h));      // it asks meanwhile: noted, no reason to stop
            arrives(h);clockMs+=1000;Tick(next);DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.freshRequests==1&&h.storage.stats.aloneChanges==1);
            continue;
        }
        Endpoint& stuck=fault==3?c:h;Endpoint& other=fault==3?h:c;
        Retire(other);Tick(other);assert(other.storage.phase==LoadPhase::Preparing);
        stuck.ownersIdle=false;stuck.restart=true;Tick(stuck);assert(stuck.storage.phase==LoadPhase::Draining);
        packets.clear();Use(stuck);assert(LoadChannelDrainAbandon("npc_or_alien")&&!LoadChannelDrainAbandon("npc_or_alien"));Save(stuck);assert(!read(stuck).draining);
        Deliver(other,Take(other.id,lw::Kind::Abort));
        assert(other.storage.phase==LoadPhase::Draining&&other.storage.transition.image&&!other.storage.stats.restartRequired&&h.storage.transition.alone);
        // The friend enters the level by itself; there its old copy is given up (Session::TickPartnerRest), and the host's image follows.
        for(int i=0;i<3&&!c.switches;++i)Tick(c);
        assert(c.switches==1&&c.storage.transition.together&&c.storage.phase==LoadPhase::Waiting&&!c.storage.stats.restartRequired);
        c.switchState="requested";c.generation++;c.worldReady=true;Tick(c);assert(!c.storage.transition.together&&!c.storage.stats.restartRequired&&c.storage.phase==LoadPhase::Waiting);
        if(fault==3){Use(c);LoadChannelCopyStartedOver();Save(c);c.ownersIdle=true;c.restart=false;Tick(c);assert(!c.storage.transition.abandoned);}
        // What the left cycle still had on its way changes nothing.
        while(!packets.empty()){const auto p=packets.front();packets.erase(packets.begin());Deliver(p.to==1?h:c,p);}
        assert(alone(h)&&c.storage.phase==LoadPhase::Waiting&&!c.storage.stats.restartRequired);
        arrives(h);clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.freshRequests==1);
        auto live=TechHub(9);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);Tick(h);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);assert(c.storage.receive.staged);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;clockMs+=300;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&c.generation==mine+2&&!c.storage.stats.restartRequired&&!h.storage.stats.restartRequired);
    }
    for(const bool friends:{false,true}){   // A grab that does not end, on the host or on the friend: the level is not unloaded under it (both games hung), the change waits, and goes on when it is over.
        Endpoint h{{},1},c{{},2};begin(h,c,true);Endpoint& held=friends?c:h;held.ownersIdle=false;held.restart=true;Tick(held);
        Use(held);assert(!LoadChannelDrainAbandon("attacker_action_current")&&LoadChannelRead().grabHolds&&!LoadChannelRead().restartRequired);Save(held);
        for(int i=0;i<150;++i){clockMs+=1000;held.storage.lastPeerAt=clockMs;Tick(held);assert(!held.switches&&!held.storage.stats.restartRequired&&held.storage.phase==LoadPhase::Draining);}   // past the drain's own limit, twice
        held.ownersIdle=true;held.restart=false;Retire(held);for(int i=0;i<4;++i)Tick(held);assert(held.storage.phase!=LoadPhase::Draining||held.switches);assert(!read(held).grabHolds&&!held.storage.stats.restartRequired);
    }
    {   // By image, the host's level already loading: the friend that is lost now changes nothing.
        Endpoint h{{},1},c{{},2};begin(h,c,false);Use(h);h.storage.transition.state=false;h.storage.transition.image=h.storage.transition.peerAccepted=true;loadStorage=h.storage;Save(h);
        Retire(h);Tick(h);assert(h.switches==1&&h.storage.transition.switchQueued);
        Use(h);LoadChannelAbort("peer_left_restart_required");Save(h);assert(alone(h));arrives(h);
    }
    {   // The exit is taken while the friend is still on its way in: that attempt is over, the host's exit is not.
        Endpoint h{{},1},c{{},2};begin(h,c,false);h.storage.transition={};h.storage.phase=LoadPhase::Resuming;h.storage.hostStays=true;h.storage.stats.gameplayReady=h.storage.stats.transitioning=false;packets.clear();
        Use(h);const char* why="";assert(!LoadChannelTransitionBegin("Production\\TECH_Hub",&why,false,true)&&LoadChannelTransitionAlone("Production\\TECH_Hub")&&!LoadChannelTransitionAlone("Production\\TECH_Hub"));Save(h);
        assert(alone(h)&&HasPacket(2,lw::Kind::Abort)&&read(h).changing);Retire(h);arrives(h);
    }
    {   // Clothes: the world stays, so nothing can be left behind in it. And a switch the engine refuses is no friend's fault.
        Endpoint h{{},1},c{{},2};begin(h,c,false);h.storage.transition={};h.storage.phase=LoadPhase::Playing;h.storage.stats.gameplayReady=true;h.storage.stats.transitioning=false;
        Use(h);assert(LoadChannelSwapBegin());assert(!LoadChannelDrainAbandon("equipment"));Save(h);assert(read(h).draining&&!h.storage.transition.abandoned);
        Endpoint a{{},1},b{{},2};begin(a,b,true);Retire(a);clockMs+=ChangeReadyMs+100;a.storage.lastPeerAt=clockMs;Tick(a);assert(a.storage.phase==LoadPhase::Preparing);
        clockMs+=ChangeReadyMs+100;a.storage.lastPeerAt=clockMs;Tick(a);assert(alone(a));for(int i=0;i<3&&!a.switches;++i)Tick(a);
        a.switchState="failed:level_entry_not_found";Tick(a);assert(a.storage.stats.restartRequired);
    }
    {   // The host's own last save and its own way out of the level in one tick (Session::TickSessionGuards): the load is the change, the exit is no second one.
        // What was read before the load began says otherwise, and both ways out are refused then: that ended co-op.
        Endpoint h{{},1},c{{},2};begin(h,c,false);h.storage.transition={};h.storage.phase=LoadPhase::Playing;h.storage.stats.gameplayReady=true;h.storage.stats.transitioning=false;
        h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);const auto before=LoadChannelRead();assert(LoadChannelReloadBegin());const auto after=LoadChannelRead();const char* why="";
        assert(!before.changing&&!before.transitioning&&after.changing&&after.transitioning);
        assert(!LoadChannelTransitionBegin("Production\\TECH_Hub",&why,false,true)&&!LoadChannelTransitionAlone("Production\\TECH_Hub"));Save(h);assert(!h.storage.stats.concluded&&!h.storage.stats.restartRequired);
    }
    // The friend's copy is in a grab that never ends: 0 the host's last save after a game over, 1 clothes, 2 its own way back. Its world is replaced by the
    // host's image, so the copy stays behind in it; it is given up in the new world, and only then the friend is in.
    for(const int change:{0,1,2}){
        Endpoint h{{},1},c{{},2};begin(h,c,false);h.storage.transition={};h.storage.phase=LoadPhase::Playing;h.storage.stats.gameplayReady=true;h.storage.stats.transitioning=false;packets.clear();
        if(change==0){h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);assert(LoadChannelReloadBegin());Save(h);}
        if(change==1){Use(h);assert(LoadChannelSwapBegin());Save(h);}
        if(change<2){Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));}
        else{Use(c);LoadChannelNoteAdmitted();c.storage=loadStorage;assert(LoadChannelComeBack("x"));Save(c);DeliverAll(h,1,lw::Kind::Abort);}
        c.ownersIdle=false;c.restart=true;for(int i=0;i<20;++i){clockMs+=100;Tick(c);}assert(c.storage.phase==LoadPhase::Draining&&read(c).draining&&!read(c).restartRequired);
        Use(c);assert(LoadChannelDrainAbandon("attacker_action_current")&&LoadChannelLeavesCopy());Save(c);
        const auto world=c.generation;Tick(c);Tick(c);assert(c.storage.phase==LoadPhase::Waiting&&c.storage.transition.abandoned&&!c.storage.stats.restartRequired&&c.generation==world);
        // The barrier for the image, with the copy still in its grab.
        c.storage.phase=LoadPhase::Preparing;c.storage.hostStays=true;c.storage.stats.hostNonce=7;c.storage.stats.clientNonce=c.storage.localNonce;c.storage.stats.sequence=1;c.storage.lootSeed=c.storage.stats.lootSeed=5;
        c.storage.beforeGeneration=c.generation;c.storage.started=c.storage.lastPeerAt=clockMs;c.storage.localReady=false;Tick(c);
        assert(c.storage.localReady&&!c.storage.stats.restartRequired);
        c.storage.phase=LoadPhase::Loading;c.storage.committed=true;c.storage.started=clockMs;const auto calls=c.nativeCalls;c.bootstrapCalls=calls;Tick(c);
        assert(c.nativeCalls==calls+1&&c.storage.stats.loadRequested&&!c.storage.stats.restartRequired);
        c.generation++;c.worldReady=true;for(int i=0;i<5;++i){clockMs+=300;Tick(c);}assert(!c.storage.localLoaded&&!c.storage.stats.restartRequired);     // the old copy is not given up yet
        Use(c);LoadChannelCopyStartedOver();Save(c);c.restart=false;clockMs+=300;Tick(c);assert(!c.storage.transition.abandoned&&!c.storage.stats.restartRequired);     // the new world's NPCs are held: not idle, and not asked
    }
    nat::testShadow=false;Config::Get().levelTogether=false;
    std::printf("load level change: friend started again, silent, unanswered, either copy given up, exit during a join, clothes PASS\n");
}
int main(){
    using namespace aimp;
    // Baseline wire without the optional join features (both default on); their own tests turn them on.
    Config::Get().arrivalSpread=false;Config::Get().rejoinInventory=false;Config::Get().deathRejoin=false;Config::Get().levelTogether=false;
    Config::Get().versionNotice=Config::Get().sessionSaves=true;      // off by default until each has been played
    HostStaysTests();JoinAgainTests();StateTests();RealLevelTests();ChangeGoesOnTests();
    // Everything below is the barrier in which both endpoints load (a host at
    // the title screen). Their doubles start in generation 3 with no world.
    Config::Get().joinImage="file";
    Transitions(); // a carried transition starts from a session whose host loaded with the client
    {Fresh();Endpoint h{{},1},c{{},2};h.bootstrapAllowed=false;
        Prepare(h,c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        assert(h.bootstrapCalls==1&&!h.nativeCalls&&h.storage.stats.restartRequired);
        assert(!std::strcmp(h.storage.stats.state,"native_gameplay_bootstrap_arm_failed"));}
    {Fresh();Endpoint h{{},1},c{{},2};c.generation=7;Complete(h,c);Use(h);LoadChannelReset();
        assert(!LoadChannelRead().restartRequired&&!LoadChannelGameplayReady());
        assert(!strcmp(LoadChannelEnable(true),"requires_completed_native_player_retirement_for_reload"));}
    for(const bool clientStops:{true,false}){
        // A deliberate local stop (multiplayer-stop/F10) tells the admitted peer at
        // once instead of leaving it to the 60 s silence timeout. The stopper itself is not poisoned.
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        Endpoint& stopper=clientStops?c:h;Endpoint& other=clientStops?h:c;
        Use(stopper);LoadChannelStop();Save(stopper);
        assert(!stopper.storage.stats.enabled&&!stopper.storage.stats.restartRequired&&packets.size()==1);
        Deliver(other,Take(other.id,lw::Kind::Abort));
        assert(other.storage.stats.restartRequired&&!other.storage.stats.gameplayReady&&State(other,"peer_aborted_restart_required"));
        Use(stopper);LoadChannelStop();Save(stopper);assert(packets.empty()); // nothing admitted any more: silent
    }
    {   // Before any barrier nonce exists there is no admitted peer to tell.
        Fresh();Endpoint h{{},1},c{{},2};Arm(h);Arm(c);packets.clear();Use(c);LoadChannelStop();Save(c);assert(packets.empty());}
    for(const bool recover:{false,true}){
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        const auto failedGeneration=h.generation;h.sendAllowed=false;Use(h);LoadChannelAbort("native_application_failed");Save(h);
        assert(h.storage.abortPending&&h.storage.stats.restartRequired&&!h.storage.stats.gameplayReady);
        const auto deadline=h.storage.abortUntil;const auto exact=h.storage.abortPacket;
        h.generation++;clockMs+=100;Tick(h);assert(packets.empty()&&h.storage.abortPending&&h.storage.abortUntil==deadline);
        assert(h.storage.abortPacket==exact&&h.nativeCalls==1);
        if(recover){
            h.sendAllowed=true;clockMs+=100;Tick(h);assert(!h.storage.abortPending);
            auto abort=Take(2,lw::Kind::Abort);lw::Message message;
            assert(lw::Decode(abort.bytes.data(),unsigned(abort.bytes.size()),message)&&message.generation==failedGeneration);
            Deliver(c,abort);assert(c.storage.stats.restartRequired&&!c.storage.stats.gameplayReady);
        }else{
            clockMs=deadline;Tick(h);assert(!h.storage.abortPending&&packets.empty());
            h.sendAllowed=true;clockMs+=100;Tick(h);assert(packets.empty());
        }
    }
    for(unsigned scenario=0;scenario<17;++scenario){
        Fresh();Endpoint h{{},1},c{{},2};
        if(scenario==0){ // Correct Steam admission is mandatory before any native call.
            Prepare(h,c);auto ready=Take(1,lw::Kind::Ready);ready.from=99;Deliver(h,ready);Tick(h);
            assert(!h.nativeCalls&&h.storage.stats.rejected);
        }else if(scenario==1){
            Prepare(h,c);auto ready=Take(1,lw::Kind::Ready);ready.bytes[41]^=1;Deliver(h,ready);Tick(h);
            assert(h.storage.stats.restartRequired&&!h.nativeCalls);
        }else if(scenario==2){
            h.ownersIdle=false;Prepare(h,c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);assert(!h.nativeCalls);
            h.ownersIdle=true;Tick(h);assert(h.nativeCalls==1);
        }else if(scenario==3){
            Prepare(h,c);auto ready=Take(1,lw::Kind::Ready);ready.bytes[8]^=2;Deliver(h,ready);Tick(h);assert(!h.nativeCalls);
        }else if(scenario==4){
            Prepare(h,c);Deliver(h,Take(1,lw::Kind::Ready));h.identity.checkpoint[0]^=1;Tick(h);
            assert(h.storage.stats.restartRequired&&!h.nativeCalls);
        }else if(scenario==5){
            Prepare(h,c);c.generation++;Tick(c);assert(c.storage.stats.restartRequired&&!c.nativeCalls);
        }else if(scenario==6){
            auto commit=Commit(h,c);Deliver(c,commit);Tick(c);Deliver(c,commit);Tick(c);assert(c.nativeCalls==1);
            c.generation++;Tick(c);assert(!c.storage.stats.gameplayReady&&!c.storage.localLoaded);
        }else if(scenario==7){
            Commit(h,c);clockMs+=LoadTimeoutMs+1;Tick(c);assert(c.storage.stats.restartRequired);
        }else if(scenario==8){
            Complete(h,c);Tick(c,99);assert(c.storage.stats.restartRequired&&!c.storage.stats.gameplayReady);
        }else if(scenario==9){
            Complete(h,c);h.generation++;Tick(h);assert(h.storage.stats.restartRequired&&!h.storage.stats.gameplayReady);
        }else if(scenario==10){
            Complete(h,c);Use(h);LoadChannelRemove(2);Save(h);assert(h.storage.stats.restartRequired);
        }else if(scenario==11){
            Prepare(h,c);Deliver(h,Take(1,lw::Kind::Ready));h.nativeResult="native_loader_fault_restart_required";Tick(h);
            Tick(h);assert(h.nativeCalls==1&&h.storage.stats.restartRequired);
        }else if(scenario==12){
            Prepare(h,c);auto ready=Take(1,lw::Kind::Ready);
            for(unsigned i=4;i<ready.bytes.size();++i){auto shortPacket=ready;shortPacket.bytes.resize(i);Deliver(h,shortPacket);}
            Tick(h);assert(!h.nativeCalls);
        }else if(scenario==13){
            Prepare(h,c);c.restart=true;Tick(c);assert(c.storage.stats.restartRequired&&!c.nativeCalls);
        }else if(scenario==14){
            Complete(h,c);clockMs+=PeerTimeoutMs+1;Tick(h);assert(h.storage.stats.restartRequired&&!h.storage.stats.gameplayReady);
        }else if(scenario==15){ // Lost Ready/Commit/Resume recover without another native request.
            Prepare(h,c);Take(1,lw::Kind::Ready);clockMs+=RetryMs;Tick(c);
            Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Take(2,lw::Kind::Commit);
            clockMs+=RetryMs;Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
            assert(h.nativeCalls==1&&c.nativeCalls==1);
            h.generation++;c.generation++;h.worldReady=c.worldReady=true;Tick(h);Tick(c);
            Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Take(2,lw::Kind::Resume);
            assert(!h.storage.stats.gameplayReady&&!c.storage.stats.gameplayReady);
            clockMs+=RetryMs;Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);
            Deliver(h,Take(1,lw::Kind::Active));Tick(h);
            assert(h.storage.stats.gameplayReady&&c.storage.stats.gameplayReady&&h.nativeCalls==1&&c.nativeCalls==1);
        }else { // Native owner quiescence is rechecked at commit, after Ready.
            Prepare(h,c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
            c.ownersIdle=false;Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
            assert(!c.nativeCalls&&c.storage.stats.restartRequired);
        }
    }
    std::puts("load channel: production two-endpoint native barrier and 17 lifecycle/identity/fault scenarios PASS");
    {   // The loot seed (game/loot_seed.h): the host's choice from the barrier identity, adopted
        // by the client from Prepare and echoed, armed on both immediately before the one native
        // load, and reported applied at WorldReady.
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);
        const auto seed=loot_seed::Choose(h.storage.stats.hostNonce,h.storage.stats.clientNonce,1);
        assert(seed&&h.lootArmed==seed&&c.lootArmed==seed&&h.lootArms==1&&c.lootArms==1);
        assert(h.lootFinishes==1&&c.lootFinishes==1&&!h.lootCancels&&!c.lootCancels);
        assert(h.storage.stats.lootSeed==seed&&c.storage.stats.lootSeed==seed);
        assert(h.storage.stats.lootSeedArmed&&c.storage.stats.lootSeedArmed&&h.storage.stats.lootSeedApplied&&c.storage.stats.lootSeedApplied);
        // The client's Loaded/Active echo it; only Hello is seedless.
        Use(c);LoadChannelStop();Save(c);lw::Message abort;auto p=Take(1,lw::Kind::Abort);
        assert(lw::Decode(p.bytes.data(),unsigned(p.bytes.size()),abort)&&abort.lootSeed==seed);
    }
    {   // Every barrier message after Hello carries the seed; another seed is another barrier.
        Fresh();Endpoint h{{},1},c{{},2};Prepare(h,c);auto ready=Take(1,lw::Kind::Ready);lw::Message m;
        assert(lw::Decode(ready.bytes.data(),unsigned(ready.bytes.size()),m)&&m.lootSeed&&m.lootSeed==h.storage.lootSeed);
        assert(c.storage.lootSeed==h.storage.lootSeed);
        m.lootSeed^=0x10;assert(lw::Encode(m,ready.bytes.data(),unsigned(ready.bytes.size())));
        const auto rejected=h.storage.stats.rejected;Deliver(h,ready);Tick(h);
        assert(h.storage.stats.rejected==rejected+1&&!h.nativeCalls&&!h.storage.stats.restartRequired&&!h.storage.peerReady);
        clockMs+=RetryMs;Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);assert(h.nativeCalls==1);
        auto commit=Take(2,lw::Kind::Commit);lw::Message forged;
        assert(lw::Decode(commit.bytes.data(),unsigned(commit.bytes.size()),forged));
        forged.lootSeed+=1;auto other=commit;assert(lw::Encode(forged,other.bytes.data(),unsigned(other.bytes.size())));
        Deliver(c,other);Tick(c);assert(!c.nativeCalls&&!c.lootArms&&!c.storage.stats.restartRequired);
        Deliver(c,commit);Tick(c);assert(c.nativeCalls==1&&c.lootArmed==h.lootArmed);
        // An Abort is honoured whatever seed its sender had adopted.
        lw::Message abort=forged;abort.kind=lw::Kind::Abort;abort.lootSeed=0;
        uint8_t bytes[lw::Bytes];assert(lw::Encode(abort,bytes,sizeof(bytes)));
        Use(c);assert(LoadChannelReceive(1,bytes,sizeof(bytes)));Save(c);
        assert(c.storage.stats.restartRequired&&State(c,"peer_aborted_restart_required")&&c.lootCancels==1);
    }
    {   // No pool-restore hook (client) or an unseeded restore (host) costs loot agreement, never the session.
        Fresh();Endpoint h{{},1},c{{},2};c.lootHook=false;h.lootApplies=false;Complete(h,c);
        assert(Ready(h,c)&&!c.storage.stats.lootSeedArmed&&!c.lootFinishes&&c.lootArms==1);
        assert(h.lootFinishes==1&&h.storage.stats.lootSeedArmed&&!h.storage.stats.lootSeedApplied);
    }
    {   // A native load that never reaches WorldReady cancels the arm with the session.
        Fresh();Endpoint h{{},1},c{{},2};Commit(h,c);assert(c.lootArms==1&&!c.lootCancels);
        clockMs+=LoadTimeoutMs+1;Tick(c);assert(c.storage.stats.restartRequired&&c.lootCancels==1&&!c.lootFinishes);
    }
    std::puts("load channel: loot seed chosen by the host, echoed, armed once per native load on both, honoured aborts PASS");
    { // Twin arrival placement: the client's Loaded (and so every remote player) waits for its one teleport.
        Fresh();Endpoint h{{},1},c{{},2};Commit(h,c);
        h.generation++;c.generation++;h.worldReady=c.worldReady=true;c.arrivalHold=true;
        Tick(h);Tick(c);assert(c.arrivalCalls==1&&!c.storage.localLoaded&&!HasPacket(1,lw::Kind::Loaded));
        for(unsigned i=0;i<40;++i){clockMs+=300;Tick(c);Tick(h);} // 12 s of holding, inside LoadTimeoutMs
        assert(c.arrivalCalls>=40&&!c.storage.localLoaded&&!HasPacket(1,lw::Kind::Loaded));
        assert(h.storage.phase==LoadPhase::Loading&&!h.storage.stats.gameplayReady&&!h.storage.stats.restartRequired&&!c.storage.stats.restartRequired);
        c.arrivalHold=false;clockMs+=300;Tick(c);assert(c.storage.localLoaded&&c.nativeCalls==1);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);
        Deliver(h,Take(1,lw::Kind::Active));Tick(h);assert(Ready(h,c)&&h.nativeCalls==1);
        const auto calls=c.arrivalCalls;clockMs+=300;Tick(c);assert(c.arrivalCalls==calls); // never asked again once loaded
        std::puts("load channel: twin arrival placement holds Loaded without a second native load PASS");
    }
    for(unsigned scenario=0;scenario<10;++scenario){
        Fresh();Endpoint local{{},0};local.identity=Identity();Use(local);
        if(scenario==0){Config::Get().multiplayerAlpha=true;
            assert(!strcmp(LoadChannelReplayStart(),"requires_offline_no_alpha_lobby_or_peers"));
            Config::Get().multiplayerAlpha=false;assert(!local.nativeCalls);continue;}
        assert(!strcmp(LoadChannelReplayStart(),"started_offline_native_load_barrier"));
        if(scenario==1){LoadChannelLocalTick(false,false);assert(!local.nativeCalls&&!LoadChannelRead().replayActive);continue;}
        if(scenario==2){LoadChannelLocalTick(true,true);assert(!local.nativeCalls&&LoadChannelRead().restartRequired);continue;}
        if(scenario==3){LoadChannelLocalTick(true,false,true);assert(!local.nativeCalls&&!LoadChannelRead().replayActive);continue;}
        if(scenario==4){LoadChannelReplayStop();LoadChannelLocalTick(true,false);assert(!local.nativeCalls);continue;}
        LoadChannelLocalTick(true,false); // Encoded Hello -> parsed Prepare.
        assert(!local.nativeCalls&&loadStorage.phase==LoadPhase::Preparing);
        // An external sender cannot impersonate the local-only authority.
        lw::Message forged;forged.kind=lw::Kind::Abort;forged.hostNonce=loadStorage.replayHostNonce;
        forged.clientNonce=loadStorage.localNonce;forged.sequence=1;forged.identity=local.identity;
        uint8_t bytes[lw::Bytes];assert(lw::Encode(forged,bytes,sizeof(bytes)));
        assert(LoadChannelReceive(LoadReplayHost,bytes,sizeof(bytes))&&loadStorage.phase==LoadPhase::Preparing);
        LoadChannelLocalTick(true,false); // Encoded Ready -> parsed Commit.
        assert(!local.nativeCalls&&loadStorage.phase==LoadPhase::Loading);
        LoadChannelLocalTick(true,false);assert(local.nativeCalls==1&&LoadChannelRead().replayNativeRequested);
        // The synthetic host chooses the loot seed exactly as a real host does.
        assert(local.lootArms==1&&local.lootArmed==loot_seed::Choose(loadStorage.replayHostNonce,loadStorage.localNonce,1));
        if(scenario==5){LoadChannelReplayStop();LoadChannelLocalTick(true,false);
            assert(local.nativeCalls==1&&LoadChannelRead().restartRequired&&!LoadChannelRead().replayBarrierComplete);continue;}
        if(scenario==6){clockMs+=LoadTimeoutMs+1;LoadChannelLocalTick(true,false);
            assert(!LoadChannelRead().replayActive&&LoadChannelRead().restartRequired&&!LoadChannelRead().replayWorldReady);continue;}
        if(scenario==7){LoadChannelTick(1,nullptr,0,true,false);
            assert(!LoadChannelRead().replayActive&&LoadChannelRead().restartRequired);continue;}
        clockMs+=RetryMs;LoadChannelLocalTick(true,false);assert(local.nativeCalls==1); // Duplicate Commit cannot reload.
        local.generation+=scenario==8?2:1;LoadChannelLocalTick(true,false);
        assert(!LoadChannelRead().replayWorldReady); // A generation change alone is not readback.
        local.worldReady=true;clockMs+=250;LoadChannelLocalTick(true,false);
        if(scenario==8){assert(!LoadChannelRead().replayActive&&!LoadChannelRead().replayBarrierComplete);continue;}
        assert(LoadChannelRead().replayWorldReady&&!LoadChannelGameplayReady());
        LoadChannelLocalTick(true,false);const auto report=LoadChannelRead();
        assert(!report.replayActive&&report.replayBarrierComplete&&report.replayWorldReady&&report.replayNativeRequested);
        assert(report.replayFromGeneration==3&&report.replayLoadedGeneration==4&&!report.restartRequired);
        assert(local.lootFinishes==1&&!local.lootCancels);
        assert(!report.enabled&&!LoadChannelGameplayReady()&&local.nativeCalls==1&&packets.empty());
        assert(!strcmp(LoadChannelReplayStart(),"requires_completed_native_player_retirement_for_reload"));
    }
    {Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        for(auto* e:{&h,&c}){Use(*e);LoadChannelReset();Save(*e);e->retiredSerial=91;e->retiredGeneration=e->generation;e->worldReady=false;}
        Prepare(h,c);assert(h.catalogReserves==1&&c.catalogReserves==1);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);auto commit=Take(2,lw::Kind::Commit);Deliver(c,commit);Tick(c);
        assert(h.nativeCalls==2&&c.nativeCalls==2&&h.catalogCommits==1&&c.catalogCommits==1);
        Deliver(c,commit);Tick(c);assert(c.nativeCalls==2&&c.catalogCommits==1);
        ++h.generation;++c.generation;h.worldReady=c.worldReady=true;h.catalogFinish=c.catalogFinish=false;
        Tick(h);Tick(c);assert(!h.storage.localLoaded&&!c.storage.localLoaded&&!h.storage.stats.gameplayReady);
        assert(h.catalogFinishes==1&&c.catalogFinishes==1);
        h.catalogFinish=c.catalogFinish=true;clockMs+=250;Tick(h);Tick(c);
        assert(h.storage.stats.catalogReady&&c.storage.stats.catalogReady);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);
        Deliver(h,Take(1,lw::Kind::Active));Tick(h);assert(h.storage.stats.gameplayReady&&c.storage.stats.gameplayReady);
        Use(h);LoadChannelReset();assert(LoadChannelRead().nativeLoadCount==2&&loadStorage.processConsumed);
        assert(!strcmp(LoadChannelEnable(true),"requires_completed_native_player_retirement_for_reload"));
        h.retiredGeneration=h.generation;assert(!strcmp(LoadChannelEnable(true),"requires_completed_native_player_retirement_for_reload")); // Same serial never refunds.
    }
    {Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        for(auto* e:{&h,&c}){Use(*e);LoadChannelReset();Save(*e);e->retiredSerial=91;e->retiredGeneration=e->generation;e->worldReady=false;}
        // Catalogs that cannot be reserved no longer end anything: the load goes on and the next copy gets its own.
        c.catalogAllowed=false;Prepare(h,c);assert(!c.storage.stats.restartRequired&&c.storage.carryRefused&&!c.storage.stats.catalogReserved&&!c.catalogCommits);
        Use(c);LoadChannelReset();assert(!strcmp(LoadChannelEnable(true),"armed"));   // nor does it keep this process from the next friend
    }
    std::puts("load local replay: 10 offline production-client ingress/ownership/lifecycle scenarios PASS (no Steam send)");

    // --- host -> client CHSV01 transfer ----------------------------------------
    const auto hostSave=TechComms(91),clientSave=TechComms(17);
    unsigned transferScenarios=0;
    {++transferScenarios; // Client with a different save: full transfer, native substitution, disarm.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);
        assert(lw::SameBuild(h.storage.identity,c.storage.identity)&&h.storage.identity!=c.storage.identity);
        StartTransfer(h,c);assert(h.imageReads==1&&!strcmp(c.storage.stats.transferRole,"client")&&TransferState(c,"receiving_host_checkpoint"));
        Tick(h);assert(CountFrames(2,ct::Kind::Chunk)==TransferChunksPerTick); // paced
        StreamAll(h,c);
        assert(c.storage.receive.staged&&c.stages==1&&c.storage.identity==h.storage.identity&&c.storage.stats.transferVerified);
        assert(TransferState(c,"host_checkpoint_verified_waiting_for_prepare")&&c.storage.stats.transferChunksDone==32);
        assert(!c.storage.stats.transferDuplicates&&c.storage.stats.transferAttempts==1&&!c.storage.receive.assembly.active);
        assert(c.storage.stats.transferSha256[0]&&!strcmp(c.storage.stats.transferSha256,h.storage.stats.transferSha256));
        assert(c.storage.stats.transferLocalSha256[0]&&strcmp(c.storage.stats.transferLocalSha256,c.storage.stats.transferSha256));
        // Staged but not armed: a native read of the game's own is never substituted.
        NativeRead(c);assert(c.nativeRead==int(clientSave.size())&&c.native==clientSave);
        BarrierAfterTransfer(h,c);
        assert(c.nativeCalls==1&&c.arms==1&&c.image.armed&&TransferState(c,"native_load_armed_with_host_checkpoint"));
        assert(TransferState(h,"peer_adopted_host_checkpoint")&&h.storage.stats.transferVerified&&h.storage.serve.bytes.empty());assert(testImagesKept[0]&&testImagesKept[1]);
        NativeRead(h);NativeRead(c);
        assert(h.native==hostSave&&!h.image.reads&&c.native==hostSave&&c.nativeRead==2097152&&c.image.delivered&&c.image.reads==1);
        FinishLoads(h,c);
        assert(Ready(h,c)&&c.finishes==1&&c.image.finished&&c.image.bytes.empty()&&!c.image.staged&&!c.storage.receive.staged);
        assert(c.storage.stats.transferNativeServed&&TransferState(c,"native_world_ready_with_host_checkpoint"));
        // Disarmed afterwards: native and identity reads are this account's own again.
        NativeRead(c);assert(c.native==clientSave);
        Use(c);lw::Identity after;assert(!strcmp(CheckpointIdentityRead(after),"verified")&&after==LocalIdentity(c)&&after!=h.storage.identity);Save(c);
        assert(h.nativeCalls==1&&c.nativeCalls==1&&!h.stages&&!h.arms);
    }
    {++transferScenarios; // Client without any supported CHSV01: zero-checkpoint Hello, empty own read.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,{});
        assert(!lw::HasCheckpoint(c.storage.identity)&&c.storage.stats.enabled);
        StartTransfer(h,c);StreamAll(h,c);assert(c.storage.receive.staged&&!c.storage.stats.transferLocalSha256[0]);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);
        assert(c.nativeRead==2097152&&c.native==hostSave&&!c.image.original);
        FinishLoads(h,c);assert(Ready(h,c)&&c.storage.stats.transferNativeServed);
    }
    {++transferScenarios; // Out-of-order and duplicate chunks; tail traffic after adoption.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);
        std::vector<Packet> chunks;for(unsigned guard=0;guard<16&&chunks.size()<32;++guard){Tick(h);for(auto& p:TakeFrames(2,ct::Kind::Chunk))chunks.push_back(p);}
        assert(chunks.size()==32&&!c.storage.receive.staged&&TransferState(h,"host_checkpoint_streamed_waiting_for_peer"));
        for(size_t n=0;n<chunks.size();++n){Deliver(c,chunks[chunks.size()-1-n]);if(n==3){Deliver(c,chunks[chunks.size()-1-n]);Deliver(c,chunks.back());}}
        assert(c.storage.receive.staged&&c.storage.stats.transferDuplicates==2&&!c.storage.stats.transferRejected);
        Deliver(c,chunks.front());assert(c.storage.stats.transferLate==1&&c.storage.receive.staged);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);assert(c.native==hostSave);FinishLoads(h,c);assert(Ready(h,c));
    }
    for(int way=0;way<5;++way){++transferScenarios; // As datagrams (net/image_stream.h): as asked for; the way is dead; the host has them off; the friend is an older one; one piece in 50 gets through.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);Config::Get().imageDatagrams=way!=3;
        Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Hello);Deliver(c,TakeFrame(2,ct::Kind::Offer));
        const auto want=TakeStream(1);assert(want.size()==(way!=3?1u:0u));for(auto& p:want)Deliver(h,p);
        Config::Get().imageDatagrams=way!=2;Deliver(h,TakeFrame(1,ct::Kind::Fetch));
        size_t pieces=0,chunks=0;const auto began=clockMs;
        for(unsigned guard=0;guard<600&&!c.storage.receive.staged;++guard){clockMs+=16;
            Tick(h);for(auto& p:TakeStream(2)){++pieces;if(way==4?pieces%50==0:way!=1&&guard%9!=4)Deliver(c,p);}      // some frames' pieces are lost
            for(auto& p:TakeFrames(2,ct::Kind::Chunk)){++chunks;Deliver(c,p);}
            Tick(c);for(auto& p:TakeStream(1))if(way!=1)Deliver(h,p);assert(!c.storage.stats.restartRequired);}
        assert(c.storage.receive.staged&&(way==0?pieces&&!chunks:chunks==32&&(way==1||way==4)==(pieces!=0)));
        if(way==1||way==4)assert(h.storage.datagramsFailed==1&&!h.storage.serve.stream.active);
        if(way==4)assert(clockMs-began>=image_stream::kJudgeMs&&clockMs-began<TransferStallMs);
        if(way==1)assert(clockMs-began>=image_stream::kDeadMs&&clockMs-began<TransferStallMs);                // the host itself goes back to the reliable way, before the friend asks again
        assert(c.storage.stats.transferAttempts==1);TakeStream(1);TakeStream(2);Config::Get().imageDatagrams=true;
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);assert(c.native==hostSave);FinishLoads(h,c);assert(Ready(h,c));
    }
    {++transferScenarios; // Wrong hash: one payload byte corrupted in transit.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);
        for(unsigned guard=0;guard<16&&!c.storage.stats.restartRequired;++guard){Tick(h);
            for(auto p:TakeFrames(2,ct::Kind::Chunk)){if(Frame(p).index==5)p.bytes[ct::HeaderBytes+100]^=0x40;Deliver(c,p);}}
        assert(c.storage.stats.restartRequired&&State(c,"transferred_checkpoint_hash_mismatch_restart_required"));
        assert(!c.stages&&!c.image.staged&&!c.storage.receive.assembly.active&&c.storage.receive.assembly.bytes.empty());
        assert(TransferState(c,"aborted")&&!c.nativeCalls&&c.storage.identity==LocalIdentity(c));
    }
    {++transferScenarios; // The host's own save changed after arming: it never serves other bytes.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);h.save.back()^=1;
        Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Hello));
        assert(h.storage.stats.restartRequired&&State(h,"local_checkpoint_changed_before_transfer")&&!CountFrames(2,ct::Kind::Offer));
    }
    {++transferScenarios; // A truncated chunk stalls the stream; the retry resumes at the hole.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);
        for(unsigned guard=0;guard<16&&!h.storage.serve.streamed;++guard){Tick(h);
            for(auto p:TakeFrames(2,ct::Kind::Chunk)){if(Frame(p).index==9)p.bytes.resize(p.bytes.size()-1);Deliver(c,p);}}
        assert(h.storage.serve.streamed&&!c.storage.receive.staged&&c.storage.receive.assembly.received==31);
        assert(c.storage.receive.assembly.FirstMissing()==9&&c.storage.stats.rejected>=1);
        clockMs+=TransferStallMs;Tick(c);assert(!CountFrames(1,ct::Kind::Fetch)); // not stalled yet
        clockMs+=1;Tick(c);const auto fetch=TakeFrame(1,ct::Kind::Fetch);
        assert(Frame(fetch).attempt==2&&Frame(fetch).index==9&&c.storage.stats.transferAttempts==2);
        Deliver(h,fetch);StreamAll(h,c);
        assert(c.storage.receive.staged&&c.storage.stats.transferDuplicates+c.storage.stats.transferLate==3);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);assert(c.native==hostSave);FinishLoads(h,c);assert(Ready(h,c));
    }
    {++transferScenarios; // Every chunk lost: bounded retries, then restart required.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);
        for(unsigned attempt=1;attempt<=TransferMaxFetches;++attempt){
            for(unsigned guard=0;guard<16&&!h.storage.serve.streamed;++guard){Tick(h);TakeFrames(2,ct::Kind::Chunk);}
            clockMs+=TransferStallMs+1;Tick(c);
            if(attempt<TransferMaxFetches)Deliver(h,TakeFrame(1,ct::Kind::Fetch));
        }
        assert(c.storage.stats.restartRequired&&State(c,"checkpoint_transfer_stalled_restart_required")&&!c.stages);
        assert(!CountFrames(1,ct::Kind::Fetch)&&c.storage.stats.transferAttempts==TransferMaxFetches);
    }
    {++transferScenarios; // Peer leaves mid-transfer (either side).
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);
        Tick(h);for(auto& p:TakeFrames(2,ct::Kind::Chunk))Deliver(c,p);
        assert(c.storage.receive.assembly.received==4&&!h.storage.serve.bytes.empty());
        Use(c);LoadChannelRemove(1);Save(c);Use(h);LoadChannelRemove(2);Save(h);
        assert(c.storage.stats.restartRequired&&State(c,"peer_left_restart_required")&&!c.storage.receive.assembly.active);
        assert(c.storage.receive.assembly.bytes.empty()&&!c.stages&&!c.image.staged&&TransferState(c,"aborted"));
        assert(h.storage.stats.restartRequired&&h.storage.serve.bytes.empty()&&TransferState(h,"aborted"));
        Tick(h);assert(!CountFrames(2,ct::Kind::Chunk)); // a retired host streams nothing
    }
    {++transferScenarios; // Host leaves after adoption, before Commit: the staged image is revoked.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);StreamAll(h,c);
        assert(c.image.staged);Use(c);LoadChannelRemove(1);Save(c);
        assert(!c.image.staged&&c.image.bytes.empty()&&!c.storage.receive.staged&&c.releases>=2);
        Use(c);lw::Identity own;assert(!strcmp(CheckpointIdentityRead(own),"verified")&&own==LocalIdentity(c));Save(c);
        NativeRead(c);assert(c.native==clientSave&&c.nativeRead==int(clientSave.size()));
    }
    {++transferScenarios; // WorldReady without the substituted read is refused.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);StreamAll(h,c);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c,false); // the read never reached the exact native site
        assert(c.native==clientSave);
        h.generation++;c.generation++;h.worldReady=c.worldReady=true;Tick(c);
        assert(c.storage.stats.restartRequired&&State(c,"transferred_checkpoint_native_read_unproved_restart_required")&&!c.storage.localLoaded);
    }
    {++transferScenarios; // No FileRead hook: the native load is never dispatched without its substitution.
        Fresh();Endpoint h{{},1},c{{},2};c.hookInstalled=false;ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);StreamAll(h,c);
        BarrierAfterTransfer(h,c);
        assert(c.arms==1&&!c.nativeCalls&&c.storage.stats.restartRequired&&State(c,"transferred_checkpoint_native_read_arm_failed_restart_required"));
        Deliver(h,Take(1,lw::Kind::Abort));assert(h.storage.stats.restartRequired&&State(h,"peer_aborted_restart_required"));
    }
    {++transferScenarios; // Another version of the mod: no Offer, no image read; the friend is told why, the host goes on waiting and takes it in once it has the same one.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave,9);Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Hello));
        assert(!h.storage.stats.restartRequired&&State(h,"waiting_for_matching_peer")&&h.storage.stats.versionDiffersAt&&!CountFrames(2,ct::Kind::Offer)&&!h.imageReads);
        Deliver(c,Take(2,lw::Kind::Busy));assert(c.storage.stats.hostBusyWhy==lw::BusyVersion&&c.storage.stats.hostBusyAt&&!c.storage.stats.restartRequired);
        for(int i=0;i<3;++i){clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);}assert(!h.storage.stats.restartRequired&&h.storage.phase==LoadPhase::Waiting);
        packets.clear();Endpoint updated{{},2};ArmSave(updated,clientSave);StartTransfer(h,updated);StreamAll(h,updated);assert(updated.storage.receive.staged&&!h.storage.stats.restartRequired);
    }
    const auto hubSave=TechHub(61);
    {++transferScenarios; // Host's checkpoint in another session level (MSSV03: TECH_HUB), the client's own save TECH_COMMS:
        // the host offers it, the client verifies its own installed TECH_HUB archive and adopts the host's level with the image.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hubSave);ArmSave(c,clientSave);
        assert(h.level==&TestHub()&&c.level==&Comms()&&h.storage.identity.archive==TestHub().canonical);
        assert(lw::SameRuntime(h.storage.identity,c.storage.identity)&&!lw::SameBuild(h.storage.identity,c.storage.identity));
        StartTransfer(h,c);assert(c.level==&Comms()&&TransferState(c,"receiving_host_checkpoint")); // not adopted before the image
        StreamAll(h,c);
        assert(c.storage.receive.staged&&c.stages==1&&c.level==&TestHub()&&c.storage.identity==h.storage.identity&&!c.storage.stats.restartRequired);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);assert(h.native==hubSave&&c.native==hubSave);
        FinishLoads(h,c);assert(Ready(h,c)&&c.storage.stats.transferNativeServed&&c.level==&TestHub()&&h.level==&TestHub());
    }
    {++transferScenarios; // The same, but this installation's TECH_HUB archive is not one the manifest accepts: refused by
        // name on the offer, nothing fetched or staged, the active level unchanged; the host keeps waiting.
        Fresh();Endpoint h{{},1},c{{},2};c.hubInstalled=false;ArmSave(h,hubSave);ArmSave(c,clientSave);
        Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Hello);Deliver(c,TakeFrame(2,ct::Kind::Offer));
        assert(c.storage.stats.restartRequired&&State(c,"host_level_archive_unsupported_here")&&!CountFrames(1,ct::Kind::Fetch));
        assert(!c.stages&&!c.image.staged&&c.level==&Comms()&&c.storage.identity==LocalIdentity(c));
        assert(!h.storage.stats.restartRequired&&State(h,"waiting_for_matching_peer"));
    }
    {++transferScenarios; // Another module is refused whatever the levels, and the host waits on.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hubSave);ArmSave(c,clientSave,9);Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Hello));
        assert(!h.storage.stats.restartRequired&&h.storage.stats.versionDiffersAt&&HasPacket(2,lw::Kind::Busy)&&!CountFrames(2,ct::Kind::Offer)&&!h.imageReads);
    }
    {++transferScenarios; // An offer announcing TECH_HUB's archive whose image is a TECH_COMMS save is never staged.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);
        h.storage.identity.archive=TestHub().canonical;h.storage.fileIdentity=h.storage.identity;
        StartTransfer(h,c);StreamAll(h,c);
        assert(c.storage.stats.restartRequired&&State(c,"transferred_checkpoint_level_differs_from_host_archive"));
        assert(!c.image.staged&&c.level==&Comms());
    }
    {++transferScenarios; // A client whose own save is in TECH_HUB joins a TECH_COMMS host: the host's level is adopted back.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,TechHub(5));assert(c.level==&TestHub());
        StartTransfer(h,c);StreamAll(h,c);assert(c.storage.receive.staged&&c.level==&Comms()&&c.storage.identity==h.storage.identity);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);FinishLoads(h,c);assert(Ready(h,c)&&c.native==hostSave);
    }
    {++transferScenarios; // A host without CHSV01 keeps today's re-armed identity failure, then serves.
        Fresh();Endpoint h{{},1},c{{},2};h.fromSave=true;Use(h);Config::Get().mode="host";
        assert(!strcmp(LoadChannelEnable(true),"unsupported_or_missing_tech_comms_CHSV01")&&!LoadChannelRead().enabled);
        Config::Get().mode="off";Save(h); // a lobby-elected host learns its role on the first tick
        ArmSave(h,{});ArmSave(c,clientSave);Tick(h);
        assert(!h.storage.stats.enabled&&!h.storage.stats.restartRequired&&State(h,"unsupported_or_missing_tech_comms_CHSV01"));
        Tick(c);Deliver(h,Take(1,lw::Kind::Hello));assert(h.storage.stats.rejected==1&&!CountFrames(2,ct::Kind::Offer));
        h.save=hostSave;Use(h);assert(!strcmp(LoadChannelEnable(true),"armed"));Save(h);
        clockMs+=RetryMs;Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Hello);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);FinishLoads(h,c);assert(Ready(h,c)&&c.native==hostSave);
    }
    {++transferScenarios; // Transport backpressure and refused enqueues keep the chunk order.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);StartTransfer(h,c);
        h.queued=int(TransferBacklogBytes)+1;Tick(h);assert(!CountFrames(2,ct::Kind::Chunk));
        h.queued=0;Tick(h);h.sendAllowed=false;Tick(h);h.sendAllowed=true;Tick(h);
        auto chunks=TakeFrames(2,ct::Kind::Chunk);assert(chunks.size()==8&&Frame(chunks[4]).index==4&&Frame(chunks[7]).index==7);
        for(auto& p:chunks)Deliver(c,p);StreamAll(h,c);assert(c.storage.receive.staged&&!c.storage.stats.transferDuplicates);
    }
    {++transferScenarios; // Repeated Hellos: one image read, one Fetch, no re-offer once streaming.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,clientSave);
        Tick(h);Tick(c);clockMs+=RetryMs;Tick(c);clockMs+=RetryMs;Tick(c);DeliverAll(h,1,lw::Kind::Hello);
        assert(CountFrames(2,ct::Kind::Offer)==3&&h.imageReads==1);
        for(auto& p:TakeFrames(2,ct::Kind::Offer))Deliver(c,p);assert(CountFrames(1,ct::Kind::Fetch)==1);
        Deliver(h,TakeFrame(1,ct::Kind::Fetch));clockMs+=RetryMs;Tick(c);DeliverAll(h,1,lw::Kind::Hello);
        assert(!CountFrames(2,ct::Kind::Offer)&&h.imageReads==1);
        StreamAll(h,c);BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);FinishLoads(h,c);assert(Ready(h,c)&&c.native==hostSave);
    }
    {++transferScenarios; // Identical saves: the ordinary barrier, untouched by the transfer path.
        Fresh();Endpoint h{{},1},c{{},2};ArmSave(h,hostSave);ArmSave(c,hostSave);
        Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Hello));assert(!CountFrames(2,ct::Kind::Offer)&&!h.imageReads);
        Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        Deliver(c,Take(2,lw::Kind::Commit));Tick(c);assert(!c.arms&&c.nativeCalls==1);
        NativeRead(c);assert(c.native==hostSave&&!c.image.reads);FinishLoads(h,c);
        assert(Ready(h,c)&&!c.finishes&&!c.stages&&!strcmp(c.storage.stats.transferRole,"none")&&!strcmp(h.storage.stats.transferRole,"none"));
    }
    {++transferScenarios; // The offline local barrier replays only this account's own checkpoint.
        Fresh();Endpoint local{{},0};local.fromSave=true;Use(local);
        assert(!strcmp(LoadChannelReplayStart(),"unsupported_or_missing_tech_comms_CHSV01")&&!LoadChannelRead().enabled&&!local.nativeCalls);
        // Transfer frames are never accepted by the offline replay.
        local.save=hostSave;assert(!strcmp(LoadChannelReplayStart(),"started_offline_native_load_barrier"));
        ct::Frame offer;offer.kind=ct::Kind::Offer;offer.hostNonce=5;offer.clientNonce=loadStorage.localNonce;offer.size=2097152;
        offer.chunkCount=32;offer.identity=loadStorage.identity;offer.identity.checkpoint[0]^=1;const auto bytes=ct::Encode(offer);
        const auto rejected=LoadChannelRead().rejected;
        assert(LoadChannelReceive(LoadReplayHost,bytes.data(),unsigned(bytes.size()))&&LoadChannelRead().rejected==rejected+1&&!loadStorage.receive.assembly.active);
        LoadChannelReplayStop();
    }
    std::printf("load checkpoint transfer: %u two-endpoint host->client CHSV01 scenarios PASS (chunks, hash, resume, peer loss, native read scope)\n",transferScenarios);

    // --- session guards: saves vs loads while Playing, newest slot, Conclude ---
    unsigned guardScenarios=0;
    using checkpoint_state::Raw;
    {++guardScenarios; // A checkpoint save (request byte, CHSV write, PROGRESSION write) never ends Playing, on either side.
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);
        const Raw steps[]={Raw{.saveRequest=1},Raw{.state=checkpoint_state::kCheckpointWrite},
            Raw{.state=checkpoint_state::kProgressionWrite},Raw{}};
        for(const auto& r:steps){h.raw=r;c.raw=r;clockMs+=50;Tick(h);Tick(c);}
        assert(Ready(h,c)&&!h.storage.stats.restartRequired&&!c.storage.stats.restartRequired);
        assert(h.storage.stats.nativeSavesSeen==1&&c.storage.stats.nativeSavesSeen==1&&!strcmp(h.storage.stats.saveActivity,"idle"));
        // A save error dialog (0x1C), a settings write and a mission re-save stay benign; the next save counts again.
        for(uint32_t state:{0x1Cu,uint32_t(checkpoint_state::kSettingsWrite),0u,uint32_t(checkpoint_state::kMissionResave),0u}){
            h.raw=Raw{.state=state};clockMs+=50;Tick(h);}
        assert(Ready(h,c)&&h.storage.stats.nativeSavesSeen==3&&!h.storage.stats.nativeLoadsSeen);
    }
    {++guardScenarios; // A native LOAD (state 0x10) while Playing still ends the session at once, before any generation change.
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        c.raw=Raw{.state=checkpoint_state::kLoad};Tick(c);
        assert(c.storage.stats.restartRequired&&State(c,"uncoordinated_local_load_restart_required")&&c.storage.stats.nativeLoadsSeen==1);
        Deliver(h,Take(1,lw::Kind::Abort));assert(h.storage.stats.restartRequired&&!h.storage.stats.concluded&&!c.storage.stats.concluded);
    }
    {++guardScenarios; // A load the native refused while its catalog was down (+0x404C) only shows a dialog: no world change.
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);
        h.raw=Raw{.refusedLoad=1};Tick(h);assert(Ready(h,c));h.raw={};Tick(h);assert(Ready(h,c)&&!h.storage.stats.restartRequired);
    }
    {++guardScenarios; // The coordinated load itself still waits for an idle save manager.
        Fresh();Endpoint h{{},1},c{{},2};h.raw=Raw{.state=checkpoint_state::kCheckpointWrite};
        Prepare(h,c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        assert(!h.nativeCalls&&!h.storage.localReady&&!h.storage.stats.restartRequired);
        h.raw={};Tick(h);assert(h.nativeCalls==1);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);assert(c.nativeCalls==1);
    }
    {++guardScenarios; // checkpoint_slot=auto: the host's current (newest) slot is identity, served bytes and native load.
        Fresh();Endpoint h{{},1},c{{},2};h.currentSlot=0;
        ArmSave(h,hostSave);ArmSave(c,clientSave);
        assert(h.sessionSlot==0&&h.storage.slot==0&&h.storage.stats.checkpointSlot==0&&!strcmp(h.storage.stats.slotReason,"native_current_slot"));
        assert(c.sessionSlot==1&&c.storage.slot==1);
        StartTransfer(h,c);StreamAll(h,c);BarrierAfterTransfer(h,c);
        assert(h.loadedSlot==0&&c.loadedSlot==1&&c.armedSlot==1);
        NativeRead(h);NativeRead(c);FinishLoads(h,c);assert(Ready(h,c)&&c.native==hostSave);
        // The client's own newest file can be CHSV00 too: the substitution follows its pinned slot.
        Fresh();Endpoint h2{{},1},c2{{},2};c2.currentSlot=0;ArmSave(h2,hostSave);ArmSave(c2,clientSave);
        StartTransfer(h2,c2);StreamAll(h2,c2);BarrierAfterTransfer(h2,c2);assert(c2.loadedSlot==0&&c2.armedSlot==0);
        NativeRead(h2);NativeRead(c2);FinishLoads(h2,c2);assert(Ready(h2,c2)&&c2.native==hostSave);
    }
    {++guardScenarios; // auto waits (bounded) for the native catalog, then falls back to CHSV01; a pinned slot never waits.
        Fresh();armAttempted=false;Endpoint h{{},1};h.catalogReady=false;h.currentSlot=-1;h.identity=Identity();Use(h);
        assert(!strcmp(LoadChannelEnable(true),"waiting_for_native_save_catalog")&&!LoadChannelRead().enabled);
        clockMs+=checkpoint_slot::kCatalogWaitMs-1;assert(!strcmp(LoadChannelEnable(true),"waiting_for_native_save_catalog"));
        h.catalogReady=true;h.currentSlot=0;assert(!strcmp(LoadChannelEnable(true),"armed")&&loadStorage.slot==0);Save(h);
        Fresh();armAttempted=false;Endpoint late{{},1};late.catalogReady=false;late.currentSlot=-1;late.identity=Identity();Use(late);
        assert(!strcmp(LoadChannelEnable(true),"waiting_for_native_save_catalog"));clockMs+=checkpoint_slot::kCatalogWaitMs;
        assert(!strcmp(LoadChannelEnable(true),"armed")&&loadStorage.slot==1&&late.sessionSlot==1);
        assert(!strcmp(LoadChannelRead().slotReason,"native_slot_unknown_fell_back_to_chsv01"));Save(late);
        // An even or odd tick count at the first attempt never skips the wait.
        Fresh();clockMs=101;armAttempted=false;Endpoint odd{{},1};odd.catalogReady=false;odd.currentSlot=-1;odd.identity=Identity();Use(odd);
        assert(!strcmp(LoadChannelEnable(true),"waiting_for_native_save_catalog"));Save(odd);
        Fresh();armAttempted=false;Endpoint pinned{{},1};pinned.catalogReady=false;pinned.currentSlot=0;pinned.identity=Identity();Use(pinned);
        Config::Get().checkpointSlot="1";assert(!strcmp(LoadChannelEnable(true),"armed")&&loadStorage.slot==1);
        Config::Get().checkpointSlot="auto";Save(pinned);
        // Twin save capture: the kept save's slot wins over the native catalog, without waiting.
        Fresh();armAttempted=false;Endpoint twin{{},1};twin.catalogReady=false;twin.currentSlot=-1;twin.capturedSlot=0;
        twin.identity=Identity();Use(twin);assert(!strcmp(LoadChannelEnable(true),"armed")&&loadStorage.slot==0&&twin.sessionSlot==0);Save(twin);
    }
    {++guardScenarios; // A deliberate end (level exit) sends Conclude, not Abort; both endpoints report concluded.
        Fresh();Endpoint h{{},1},c{{},2};Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelConclude("level_exit_reached"));Save(h);
        assert(h.storage.stats.restartRequired&&h.storage.stats.concluded&&State(h,"level_exit_reached")&&!HasPacket(2,lw::Kind::Abort));
        Deliver(c,Take(2,lw::Kind::Conclude));
        assert(c.storage.stats.restartRequired&&c.storage.stats.concluded&&State(c,"peer_concluded_session_no_relaunch"));
        assert(!c.storage.stats.gameplayReady&&!h.storage.stats.gameplayReady);
        Use(h);assert(!LoadChannelConclude("again"));Save(h); // already ended: nothing left to conclude
        Use(c);LoadChannelReset();assert(LoadChannelRead().concluded);Save(c); // survives the session's channel reset
        // A Conclude the transport refused is retried from the frozen packet, exactly like Abort.
        Fresh();Endpoint h2{{},1},c2{{},2};Complete(h2,c2);packets.clear();h2.sendAllowed=false;
        Use(h2);assert(LoadChannelConclude("level_exit_reached"));Save(h2);assert(packets.empty()&&h2.storage.abortPending);
        h2.sendAllowed=true;clockMs+=100;Tick(h2);Deliver(c2,Take(2,lw::Kind::Conclude));assert(c2.storage.stats.concluded);
        // Not before admission: nothing to conclude while disabled.
        Fresh();Endpoint idle{{},1};Use(idle);assert(!LoadChannelConclude("level_exit_reached"));
    }
    std::printf("load session guards: %u scenarios PASS (saves keep Playing, loads end it, newest CHSV slot, Conclude without relaunch)\n",guardScenarios);
    // --- [net] checkpoint = MSSVnn / twin checkpoint_file: a source that is not the slot file ---
    unsigned sourceScenarios=0;
    const auto missionSave=TechComms(43);
    {++sourceScenarios; // Host on MSSV04, client on its own CHSV01: transfer to the client, both load slot 1, both served the mission bytes.
        Fresh();Config::Get().mode="host";Config::Get().checkpointSlot="MSSV04";
        Endpoint h{{},1},c{{},2};h.mission=missionSave;ArmSave(h,hostSave);
        Config::Get().mode="client";Config::Get().checkpointSlot="1";ArmSave(c,clientSave);
        assert(h.sourceName=="MSSV04.ais"&&h.sessionSlot==1&&h.storage.selfServe&&!strcmp(h.storage.stats.checkpointSource,"MSSV04.ais"));
        assert(!strcmp(h.storage.stats.slotReason,"configured_mission_save")&&!strcmp(h.storage.stats.sourceState,"armed_own_source"));
        assert(!c.storage.selfServe&&!strcmp(c.storage.stats.sourceState,"slot_file"));
        StartTransfer(h,c);StreamAll(h,c);assert(c.storage.receive.staged);
        BarrierAfterTransfer(h,c);
        // The host staged its own mission bytes and armed its slot-1 read; the client its received image.
        assert(h.stages==1&&h.arms==1&&h.armedSlot==1&&h.loadedSlot==1&&c.loadedSlot==1&&c.armedSlot==1);
        assert(h.savesBlocked&&h.storage.stats.sourceSavesBlocked&&!c.savesBlocked);
        {   // Its campaign's saves cannot be protected from it: that save is not loaded, and nothing of it is within the game's reach.
            auto was=packets;Endpoint h2{{},1},c2{{},2};h2.mission=missionSave;packets.clear();Config::Get().mode="host";Config::Get().checkpointSlot="MSSV04";ArmSave(h2,hostSave);
            Config::Get().mode="client";Config::Get().checkpointSlot="1";ArmSave(c2,clientSave);Config::Get().mode="host";StartTransfer(h2,c2);StreamAll(h2,c2);testGuardStands=false;
            Tick(c2);DeliverAll(h2,1,lw::Kind::Hello);Tick(h2);if(HasPacket(2,lw::Kind::Prepare)){Deliver(c2,Take(2,lw::Kind::Prepare));Tick(c2);}DeliverAll(h2,1,lw::Kind::Ready);Tick(h2);
            assert(!h2.nativeCalls&&!h2.stages&&h2.session.empty()&&h2.storage.stats.restartRequired);testGuardStands=true;packets=was;}
        NativeRead(h);NativeRead(c);assert(h.native==missionSave&&c.native==missionSave);
        FinishLoads(h,c);assert(Ready(h,c)&&h.storage.stats.sourceServed&&c.storage.stats.transferNativeServed);
        assert(!strcmp(h.storage.stats.sourceState,"native_world_ready_with_own_source")&&h.finishes==1);
        Config::Get().mode="off";Config::Get().checkpointSlot="auto";
    }
    {++sourceScenarios; // Both on the same MSSV04 (identical bytes): no transfer, each serves its own mission save.
        Fresh();Config::Get().checkpointSlot="MSSV04";
        Endpoint h{{},1},c{{},2};h.mission=c.mission=missionSave;ArmSave(h,hostSave);ArmSave(c,clientSave);
        Tick(h);BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);FinishLoads(h,c);
        assert(Ready(h,c)&&!CountFrames(2,ct::Kind::Offer)&&h.stages==1&&c.stages==1&&h.arms==1&&c.arms==1);
        assert(h.native==missionSave&&c.native==missionSave&&h.storage.stats.sourceServed&&c.storage.stats.sourceServed);
        Config::Get().checkpointSlot="auto";
    }
    {++sourceScenarios; // The self-served read must happen: a load that read nothing never becomes ready.
        Fresh();Config::Get().checkpointSlot="MSSV04";
        Endpoint h{{},1},c{{},2};h.mission=c.mission=missionSave;ArmSave(h,hostSave);ArmSave(c,clientSave);
        Tick(h);BarrierAfterTransfer(h,c);NativeRead(c);h.generation++;c.generation++;h.worldReady=c.worldReady=true;Tick(h);
        assert(h.storage.stats.restartRequired&&State(h,"configured_checkpoint_native_read_unproved_restart_required"));
        Config::Get().checkpointSlot="auto";
    }
    {++sourceScenarios; // A host refuses a mission save that is not TECH_COMMS, or missing, by name; nothing else is loaded.
        Fresh();Config::Get().mode="host";Config::Get().checkpointSlot="MSSV03";
        Endpoint h{{},1};h.fromSave=true;h.save=hostSave;h.mission=std::vector<uint8_t>(4096,7);Use(h);
        assert(!strcmp(LoadChannelEnable(true),"configured_checkpoint_not_tech_comms")&&!LoadChannelRead().enabled);Save(h);
        Endpoint m{{},1};m.fromSave=true;m.save=hostSave;Use(m);
        assert(!strcmp(LoadChannelEnable(true),"configured_checkpoint_missing")&&!LoadChannelRead().enabled);Save(m);
        // A joining client with an unusable mission save still receives the host's checkpoint.
        Config::Get().mode="client";Endpoint c{{},2};c.fromSave=true;c.save=clientSave;Use(c);
        assert(!strcmp(LoadChannelEnable(true),"armed")&&!loadStorage.selfServe&&!strcmp(LoadChannelRead().sourceState,"no_own_source_expects_transfer"));
        Save(c);Config::Get().mode="off";Config::Get().checkpointSlot="auto";
    }
    {++sourceScenarios; // Twin captured file: the host serves it from disk through the same substitution.
        Fresh();Config::Get().checkpointSlot="1";
        Endpoint h{{},1},c{{},2};h.twinFile="C:\\AIMP-Twin\\captured-saves\\m30\\CHSV00.ais";h.mission=missionSave;
        ArmSave(h,hostSave);ArmSave(c,clientSave);
        assert(h.sourcePath==h.twinFile&&h.sourceName.empty()&&!strcmp(h.storage.stats.slotReason,"twin_checkpoint_file"));
        StartTransfer(h,c);StreamAll(h,c);BarrierAfterTransfer(h,c);NativeRead(h);NativeRead(c);FinishLoads(h,c);
        assert(Ready(h,c)&&h.native==missionSave&&c.native==missionSave&&h.storage.stats.sourceServed);
        Config::Get().checkpointSlot="auto";
    }
    std::printf("load checkpoint source: %u scenarios PASS (MSSVnn and twin file through the CHSV01 slot substitution, refusals by name)\n",sourceScenarios);
}
// --- Host keeps its running world (load_wire HostStays, game/fresh_checkpoint.h) ---
namespace {
// The serializer's 1 MiB image of the host's live world: a supported header,
// contents unlike any CHSV file here.
std::vector<uint8_t> LiveImage(uint8_t seed){auto image=TechComms(seed);image.resize(0x100000);return image;}
void JoinRunningHost(Endpoint& h,Endpoint& c,bool sameSave){
    Config::Get().joinImage="auto";
    h.generation=5;h.worldReady=true;c.generation=0;
    ArmSave(h,TechComms(1));ArmSave(c,sameSave?TechComms(1):std::vector<uint8_t>{});
    Tick(h);Tick(c);
}
}
void HostStaysTests(){
    using namespace aimp;
    {   // The fresh image's token (fresh_checkpoint_image.h ChooseToken): the restored token while it names a live
        // Checkpoint; after a carried transition (it names the level left behind) the live level's first; an
        // unreadable list keeps the restored token; nothing usable refuses.
        namespace fci=fresh_checkpoint_image;const uint32_t restored[2]={0x7fd2b983,0x1f318d6c};uint32_t out[2]{};
        std::vector<fci::TokenPair> live(3);live[0].v[0]=5;live[0].v[1]=6;live[1].v[0]=restored[0];live[1].v[1]=restored[1];live[2].v[0]=9;
        assert(fci::ChooseToken(restored,live,out)==-1&&out[0]==restored[0]&&out[1]==restored[1]);
        live.erase(live.begin()+1);assert(fci::ChooseToken(restored,live,out)==0&&out[0]==5&&out[1]==6);
        assert(fci::ChooseToken(restored,{},out)==-1&&out[0]==restored[0]);
        const uint32_t none[2]={0,0};assert(fci::ChooseToken(none,{},out)==-2&&fci::ChooseToken(none,live,out)==0);
        std::vector<fci::TokenPair> empty(2);assert(fci::ChooseToken(restored,empty,out)==-2);
        // A mission's own checkpoint plays its opening when it is restored: the quiet one of the level stands in. A save station's stays.
        std::vector<fci::TokenPair> airport(3);airport[0].v[0]=0xE055A7EF;airport[0].v[1]=0x5F472BEB;airport[1].v[0]=0x097DB420;airport[1].v[1]=0xE5CE2E1D;
        airport[2].v[0]=restored[0];airport[2].v[1]=restored[1];
        assert(fci::ChooseToken(airport[0].v,airport,out)==1&&out[0]==0x097DB420&&out[1]==0xE5CE2E1D);
        assert(fci::ChooseToken(restored,airport,out)==-1&&out[0]==restored[0]);
        assert(fci::ChooseToken(airport[1].v,airport,out)==1&&fci::ChooseToken(none,airport,out)==1);
        // The friend's place in the image: the player's record is found by its own 16 bytes, once, inside the used part.
        {std::vector<uint8_t> bytes(fci::ImageBytes,0x11);const uint8_t key[fci::PlaceBytes]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16};uint32_t at=0;
         const uint32_t used=4000,first=fci::BodyOffset+100,last=fci::BodyOffset+used-fci::PlaceBytes;
         assert(fci::FindPlace(bytes.data(),fci::ImageBytes,used,key,at)==0);
         std::memcpy(bytes.data()+last+1,key,fci::PlaceBytes);assert(fci::FindPlace(bytes.data(),fci::ImageBytes,used,key,at)==0);   // reaches past the used bytes
         std::memset(bytes.data()+last+1,0x11,fci::PlaceBytes);std::memcpy(bytes.data()+last,key,fci::PlaceBytes);
         assert(fci::FindPlace(bytes.data(),fci::ImageBytes,used,key,at)==1&&at==last);
         std::memcpy(bytes.data()+fci::BodyOffset-20,key,fci::PlaceBytes);assert(fci::FindPlace(bytes.data(),fci::ImageBytes,used,key,at)==1);   // the header is not looked at
         std::memcpy(bytes.data()+first,key,fci::PlaceBytes);assert(fci::FindPlace(bytes.data(),fci::ImageBytes,used,key,at)==2);
         assert(!fci::FindPlace(bytes.data(),fci::ImageBytes,fci::ImageBytes,key,at)&&!fci::FindPlace(bytes.data(),fci::ImageBytes,15,key,at)&&!fci::FindPlace(nullptr,fci::ImageBytes,used,key,at));}
        // The second MiB is the host file's; a mission save has none, and its image goes out alone.
        Fresh();const auto image=LiveImage(9);const auto file=TechComms(1);std::vector<uint8_t> mission(file.begin(),file.begin()+0x100000),composed;
        assert(fci::Compose(image.data(),uint32_t(image.size()),file,composed)&&composed.size()==0x200000);
        assert(fci::Compose(image.data(),uint32_t(image.size()),mission,composed)&&composed==image);
        mission.pop_back();assert(!fci::Compose(image.data(),uint32_t(image.size()),mission,composed)&&composed.empty());
    }
    {   // A client joins a host already playing generation 5: the host serializes
        // its live world, offers that image, opens a HostStays barrier and never
        // loads; the client loads exactly the composed image (live MiB + the host's
        // CHSV tail) and the host resumes in generation 5.
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,true);
        DeliverAll(h,1,lw::Kind::Hello);
        assert(h.freshRequests==1&&h.freshGeneration==5&&h.freshKey==c.storage.localNonce&&!CountFrames(2,ct::Kind::Offer));
        Tick(h);assert(!CountFrames(2,ct::Kind::Offer)); // still serializing
        h.freshResult="ready";h.freshImage=LiveImage(9);Tick(h);
        auto offer=Frame(TakeFrame(2,ct::Kind::Offer));
        std::vector<uint8_t> expected=LiveImage(9);const auto file=TechComms(1);expected.insert(expected.end(),file.begin()+0x100000,file.end());
        lw::Digest digest;TestHash(expected.data(),expected.size(),digest);
        assert(offer.size==0x200000&&offer.identity.checkpoint==digest&&lw::SameBuild(offer.identity,LocalIdentity(h)));
        assert(!std::strcmp(h.storage.stats.joinImage,"fresh")&&h.storage.stats.freshBuilds==1);
        Tick(h);assert(!testWaitAsked);      // a host that was already playing is not stopped for a friend who joins
        Deliver(c,Packet{1,2,ct::Encode(offer)});Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        assert(c.storage.receive.staged&&c.storage.identity.checkpoint==digest);
        // A repeated Hello with the client's old identity does not rebuild.
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1&&h.storage.hostStays);
        Tick(h);auto prepare=Take(2,lw::Kind::Prepare);lw::Message m;
        assert(lw::Decode(prepare.bytes.data(),unsigned(prepare.bytes.size()),m)&&m.flags==lw::HostStays&&m.generation==5&&m.sequence==1);
        Deliver(c,prepare);assert(c.storage.hostStays);Tick(c);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        assert(!h.nativeCalls&&!h.bootstrapCalls&&!h.catalogReserves&&!h.lootArms&&State(h,"native_checkpoint_loading"));
        Deliver(c,Take(2,lw::Kind::Commit));Tick(c);assert(c.nativeCalls==1&&c.bootstrapCalls==1&&c.arms==1);
        // The host does not resume before the client loaded.
        Tick(h);assert(!HasPacket(2,lw::Kind::Resume)&&!h.bootstrapCalls);
        NativeRead(c);assert(c.nativeRead==int(expected.size())&&std::equal(expected.begin(),expected.end(),c.native.begin()));
        c.generation++;c.worldReady=true;Tick(c);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);assert(h.bootstrapCalls==1&&!h.nativeCalls);
        auto resume=Take(2,lw::Kind::Resume);assert(lw::Decode(resume.bytes.data(),unsigned(resume.bytes.size()),m)&&m.generation==5&&m.flags==lw::HostStays);
        Deliver(c,resume);Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.generation==5&&h.storage.stats.generation==5&&c.storage.stats.generation==1);
        assert(c.storage.stats.transferNativeServed&&!h.nativeCalls&&h.storage.stats.nativeLoadCount==0);
        // Ordinary play continues; the host's generation never changed.
        clockMs+=1000;Tick(h);Tick(c);assert(Ready(h,c));
        // No point chosen: no JoinArrival frame; the client's load still ran the join placement (which
        // returns at once without a point), never the twin placement.
        assert(!h.storage.stats.arrivalsSent&&!c.arrivalOffers&&c.joinPlacements>=1&&!c.arrivalCalls&&!h.arrivalWant);
    }
    // The host dies while its friend is on its way in, and stands in its last save, another world.
    const auto offered=[](Endpoint& h,Endpoint& c,uint8_t seed){h.freshResult="ready";h.freshImage=LiveImage(seed);Tick(h);Deliver(c,TakeFrame(2,ct::Kind::Offer));
        Deliver(h,TakeFrame(1,ct::Kind::Fetch));h.freshResult="pending";};
    const auto hello=[](Endpoint& h,Endpoint& c){clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);};
    const auto finish=[&](Endpoint& h,Endpoint& c,uint32_t world){           // from a staged image to both playing
        hello(h,c);assert(h.storage.hostStays);Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        Deliver(c,Take(2,lw::Kind::Commit));Tick(c);NativeRead(c);c.generation++;c.worldReady=true;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.generation==world&&h.storage.stats.generation==world&&h.storage.fresh.generation==world);};
    for(const bool adopted:{false,true}){      // the old image is still on its way, or the friend has it already: it gets one of the world that is
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,true);DeliverAll(h,1,lw::Kind::Hello);offered(h,c,9);
        if(adopted)StreamAll(h,c);
        assert(c.storage.receive.staged==adopted&&h.freshRequests==1);
        testGameOver=true;hello(h,c);                                                                        // dying: no barrier with that world
        assert(!h.storage.hostStays&&!HasPacket(2,lw::Kind::Prepare)&&h.freshRequests==1&&!std::strcmp(h.storage.stats.freshState,"waiting_for_the_hosts_last_save"));
        Deliver(c,Take(2,lw::Kind::Busy));assert(c.storage.stats.hostBusyWhy==lw::BusyClearing&&c.storage.phase==LoadPhase::Waiting);
        testGameOver=false;h.generation=6;Tick(h);assert(!h.storage.fresh.ready&&!h.storage.serve.client);packets.clear();
        hello(h,c);assert(h.freshRequests==2&&h.freshGeneration==6&&!h.storage.hostStays);
        offered(h,c,10);StreamAll(h,c);assert(c.storage.receive.staged);finish(h,c,6);
        assert(!c.storage.stats.retries||c.storage.stats.retries==joinable::kAttempts);assert(!c.storage.stats.restartRequired&&!h.storage.stats.restartRequired);
    }
    for(const bool cut:{false,true}){   // The image is withdrawn in the middle of a stream of datagrams: it ends there, and its pieces, still on the way, are none
        // of the next image's, which comes as datagrams too, or, when the way is cut meanwhile, by the reliable channel.
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,true);DeliverAll(h,1,lw::Kind::Hello);Config::Get().imageDatagrams=true;
        h.freshResult="ready";h.freshImage=LiveImage(9);Tick(h);Deliver(c,TakeFrame(2,ct::Kind::Offer));
        for(auto& p:TakeStream(1))Deliver(h,p);Deliver(h,TakeFrame(1,ct::Kind::Fetch));h.freshResult="pending";clockMs+=100;Tick(h);
        const auto old=TakeStream(2);assert(!old.empty()&&h.storage.serve.stream.active);Deliver(c,old.front());assert(c.storage.receive.stream.arrived==1);
        Tick(c);clockMs+=30;Tick(c);const auto oldWords=TakeStream(1);assert(!oldWords.empty());            // the friend's word on the old pieces, late as well
        testGameOver=true;hello(h,c);Deliver(c,Take(2,lw::Kind::Busy));testGameOver=false;h.generation=6;Tick(h);
        assert(!h.storage.serve.client&&!h.storage.serve.stream.active);packets.clear();clockMs+=100;Tick(h);assert(TakeStream(2).empty());
        hello(h,c);offered(h,c,10);for(auto& p:old)Deliver(c,p);assert(c.storage.receive.stream.arrived==0&&!c.storage.receive.staged);
        assert(h.storage.serve.stream.active);for(auto& p:oldWords)Deliver(h,p);assert(h.storage.serve.stream.arrived==0);     // the host streams again, for the same friend
        const auto way=CarryAll(h,c,cut,old);
        assert(c.storage.receive.staged&&c.storage.stats.transferAttempts==1&&h.storage.datagramsFailed==(cut?1u:0u)&&(cut?!way.pieces&&way.chunks:way.pieces&&!way.chunks));
        assert(cut?way.ms>=image_stream::kDeadMs&&way.ms<TransferStallMs:way.ms<image_stream::kDeadMs);
        packets.clear();finish(h,c,6);assert(!c.storage.stats.restartRequired&&!h.storage.stats.restartRequired);
    }
    for(const bool dispatched:{false,true}){   // the barrier is open: the friend's load runs to its end, then the same game asks again
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,true);DeliverAll(h,1,lw::Kind::Hello);offered(h,c,9);StreamAll(h,c);
        hello(h,c);Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));
        c.storage.stats.retries=0;const auto nonce=c.storage.localNonce;
        if(dispatched)Tick(c);
        assert(c.storage.phase==LoadPhase::Loading&&c.storage.stats.loadRequested==dispatched);
        h.generation=6;Tick(h);assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired);
        Deliver(c,Take(2,lw::Kind::Abort));assert(c.storage.lostWhileLoading&&!c.storage.stats.restartRequired);
        Tick(c);NativeRead(c);c.generation++;c.worldReady=true;Tick(c);
        assert(c.nativeCalls==1&&c.storage.phase==LoadPhase::Draining&&c.storage.transition.retry&&c.storage.stats.retries==1&&!c.storage.stats.restartRequired);
        Retire(c);Tick(c);assert(c.storage.phase==LoadPhase::Waiting&&c.storage.localNonce!=nonce);
        Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&h.generation==6);
    }
    {   // Mission 1's opening (net/opening_policy.h) in a world the host already plays (a New Game): the friend asks before the first
        // film, during both and in the waking scene, is told every time, and gets the image once the host's player is its own again.
        Fresh();openingPolicy=opening::Policy{};testHostBusy=testHostMovie=false;
        Endpoint h{{},1},c{{},2};h.world={opening::kOpenings[0].leaf,opening::kOpenings[0].parent,false};JoinRunningHost(h,c,true);
        const auto drop=[&]{packets.erase(std::remove_if(packets.begin(),packets.end(),[](const Packet& p){return p.to==2;}),packets.end());};
        const auto asks=[&](int seconds,uint32_t why){for(int i=0;i<seconds;++i){clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);
            Deliver(c,Take(2,lw::Kind::Busy));drop();assert(!h.freshRequests&&c.storage.stats.hostBusyWhy==why&&c.storage.phase==LoadPhase::Waiting);}};
        asks(2,lw::BusyOpening);assert(h.storage.stats.openingAskedAt);
        h.worldHalt=0x10;asks(200,lw::BusyFilm);h.worldHalt=0;testHostBusy=true;asks(1,lw::BusyOpening);h.worldHalt=0x10;asks(200,lw::BusyFilm);
        // The waking scene is longer than HostBusyWaitMs; the time before the films does not count towards that either.
        h.worldHalt=0;asks(28,lw::BusyOpening);testHostBusy=false;asks(3,lw::BusyOpening);
        assert(!h.storage.stats.freshFailures&&!h.storage.stats.restartRequired&&!c.storage.stats.restartRequired&&!testWaitAsked);
        unsigned more=0;while(!h.freshRequests&&more<5){++more;clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);}
        assert(h.freshRequests==1&&more<=3&&!h.storage.stats.openingAskedAt);
        // From the image on the host's world waits for this friend, as at a level's start (net/load_wait.h).
        h.freshResult="ready";h.freshImage=LiveImage(9);h.arrivalChosen=true;Tick(h);Tick(h);assert(testWaitAsked);
        // Over for good in this world: another friend later is served at once.
        Use(h);assert(!OpeningHolds(clockMs));testHostBusy=true;assert(!OpeningHolds(clockMs+1000));testHostBusy=false;Save(h);
        testWaitAsked=false;
    }
    {   // The host's session save IS the opening (MSSV01, or the CHSV of a game just begun): at the title it loads it alone, through
        // the same slot read; the friend waits, may even leave meanwhile, and joins the world.
        auto save=TechComms(1);std::memcpy(save.data()+opening::TokenOffset,&opening::kOpenings[0].leaf,4);std::memcpy(save.data()+opening::TokenOffset+4,&opening::kOpenings[0].parent,4);
        for(const bool mission:{false,true}){
            Fresh();openingPolicy=opening::Policy{};Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
            if(mission){Config::Get().mode="host";Config::Get().checkpointSlot="MSSV01";h.mission=save;h.mission.resize(0x100000);ArmSave(h,TechComms(3));
                Config::Get().mode="off";Config::Get().checkpointSlot="auto";}
            else ArmSave(h,save);
            ArmSave(c,TechComms(2));Tick(h);Tick(c);
            DeliverAll(h,1,lw::Kind::Hello);assert(!CountFrames(2,ct::Kind::Offer)&&!HasPacket(2,lw::Kind::Prepare));
            Deliver(c,Take(2,lw::Kind::Busy));assert(c.storage.stats.hostBusyWhy==lw::BusyOpening);
            h.saveReady=false;Tick(h);assert(!h.nativeCalls);h.saveReady=true;Tick(h);assert(h.nativeCalls==1&&!std::strcmp(h.storage.stats.openingLoad,"loading"));
            assert(h.arms==unsigned(mission)&&h.savesBlocked==mission);
            // The friend goes and comes back while the level loads: nothing ends here.
            Use(h);LoadChannelRemove(2);LoadChannelTick(1,nullptr,0,true,false);Save(h);assert(!h.storage.stats.restartRequired&&h.storage.phase==LoadPhase::Waiting);
            NativeRead(h);if(mission)assert(std::equal(h.mission.begin(),h.mission.end(),h.native.begin()));
            for(int i=0;i<27;++i){clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);assert(!CountFrames(2,ct::Kind::Offer)&&!HasPacket(2,lw::Kind::Prepare));}
            h.world={opening::kOpenings[0].leaf,opening::kOpenings[0].parent,false};h.generation=1;
            // Its player stands in the level, held by nothing, long before the load is done (6 s on the twins): not free yet.
            for(const uint32_t halt:{0u,0x1u}){h.worldHalt=halt;for(int i=0;i<8;++i){clockMs+=1000;packets.clear();Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);
                Deliver(c,Take(2,lw::Kind::Busy));assert(!h.freshRequests&&c.storage.stats.hostBusyWhy==lw::BusyOpening&&!std::strcmp(h.storage.stats.opening,"loading"));}}
            h.worldHalt=0;h.worldReady=true;clockMs+=1000;Tick(h);h.worldHalt=0x10;
            for(int i=0;i<40;++i){clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);assert(!h.freshRequests);}   // the films
            assert(!std::strcmp(h.storage.stats.openingLoad,"loaded")&&h.storage.stats.sourceServed==mission&&h.nativeCalls==1);
            h.worldHalt=0;for(int i=0;i<8&&!h.freshRequests;++i){clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);}
            assert(h.freshRequests==1&&h.freshGeneration==1&&!h.storage.stats.restartRequired&&!h.storage.stats.freshFailures&&!h.storage.stats.nativeLoadCount);
        }
        // Its player begins another game in the menu first: that one stands.
        Fresh();openingPolicy=opening::Policy{};Endpoint h{{},1},c{{},2};h.generation=c.generation=0;ArmSave(h,save);ArmSave(c,TechComms(2));Tick(h);Tick(c);
        DeliverAll(h,1,lw::Kind::Hello);h.generation=1;h.worldReady=true;Tick(h);assert(!h.nativeCalls&&!std::strcmp(h.storage.stats.openingLoad,"own_world"));
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1);
        // A native refusal: the old barrier, no lost session.
        Fresh();openingPolicy=opening::Policy{};Endpoint h2{{},1},c2{{},2};h2.generation=c2.generation=0;h2.nativeResult="native_load_refused";ArmSave(h2,save);ArmSave(c2,TechComms(2));
        Tick(h2);Tick(c2);DeliverAll(h2,1,lw::Kind::Hello);Tick(h2);assert(!std::strcmp(h2.storage.stats.openingLoad,"failed")&&!h2.storage.stats.restartRequired);
        clockMs+=1000;Tick(c2);DeliverAll(h2,1,lw::Kind::Hello);assert(CountFrames(2,ct::Kind::Offer)==1);
        openingPolicy=opening::Policy{};
    }
    {   // The joining client's arrival beside the host (game/join_arrival.h): the host wants a point from
        // the image request until the client resumed and sends its newest one in every Prepare/Commit/Resume
        // (load_wire JoinArrival); the client takes the newest, and its Loaded waits for the placement.
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,true);
        h.arrivalChosen=true;h.arrivalPoint[0]=4.5f;h.arrivalPoint[1]=13.8f;h.arrivalPoint[2]=-21.f;c.arrivalCalls=0;
        DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.arrivalWant);
        h.freshResult="ready";h.freshImage=LiveImage(9);Tick(h);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.arrivalWant);
        auto prepare=Take(2,lw::Kind::Prepare);lw::Message m;
        assert(prepare.bytes.size()==lw::ArrivalBytes&&lw::Decode(prepare.bytes.data(),unsigned(prepare.bytes.size()),m)&&
               m.flags==(lw::HostStays|lw::JoinArrival)&&m.arrival[0]==4.5f&&m.arrival[1]==13.8f&&m.arrival[2]==-21.f);
        Deliver(c,prepare);assert(c.arrivalOffered&&c.arrivalResets==1&&c.offeredPoint[2]==-21.f&&c.storage.stats.arrivalsReceived==1);
        Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        // The host moved: the next frame carries the newer point.
        auto commit=Take(2,lw::Kind::Commit);assert(lw::Decode(commit.bytes.data(),unsigned(commit.bytes.size()),m)&&m.arrival[0]==4.5f);
        while(HasPacket(2,lw::Kind::Commit))Take(2,lw::Kind::Commit);
        h.arrivalPoint[0]=6.f;clockMs+=1100;Tick(h);
        auto again=Take(2,lw::Kind::Commit);assert(lw::Decode(again.bytes.data(),unsigned(again.bytes.size()),m)&&m.arrival[0]==6.f);
        // The client's own frames never carry one.
        Deliver(c,commit);Tick(c);assert(c.offeredPoint[0]==4.5f&&c.nativeCalls==1);
        Deliver(c,again);Tick(c);assert(c.offeredPoint[0]==6.f&&c.nativeCalls==1);
        for(const auto& p:packets)if(p.to==1&&!IsStream(p,1))assert(p.bytes.size()==lw::Bytes);
        NativeRead(c);c.generation++;c.worldReady=true;c.joinHold=true;
        Tick(c);clockMs+=300;Tick(c);assert(!HasPacket(1,lw::Kind::Loaded)&&c.joinPlacements>=1&&!c.arrivalCalls);
        c.joinHold=false;clockMs+=300;Tick(c);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        auto resume=Take(2,lw::Kind::Resume);assert(lw::Decode(resume.bytes.data(),unsigned(resume.bytes.size()),m)&&(m.flags&lw::JoinArrival));
        Deliver(c,resume);Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&!c.arrivalCalls&&h.storage.stats.arrivalsSent>=3);
        // Playing: the host stops choosing, and its Resume carries no point.
        packets.clear();const auto sent=h.storage.stats.arrivalsSent;
        for(int i=0;i<3;++i){clockMs+=1000;Tick(h);assert(!h.arrivalWant);}
        assert(HasPacket(2,lw::Kind::Resume)&&h.storage.stats.arrivalsSent==sent);
        for(const auto& p:packets)assert(p.bytes.size()==lw::Bytes);
        // A first admission (both load) never asks for or carries a point.
        Fresh();Config::Get().joinImage="file";Endpoint h2{{},1},c2{{},2};h2.arrivalChosen=true;Complete(h2,c2);
        assert(!h2.storage.stats.arrivalsSent&&!c2.arrivalOffers&&!c2.joinPlacements&&c2.arrivalCalls>=1&&!h2.arrivalWant);
        Config::Get().joinImage="auto";
    }
    {   // [net] arrival_spread: a first admission (both load) whose client stands beside the host. The host's
        // Prepare/Commit say Spread; it wants a point only once its own load is done and sends it with the next
        // Commit (JoinArrival); the faster client's Loaded waits for it, then runs the join placement (never the
        // twin placement).
        Fresh();Config::Get().joinImage="file";Config::Get().arrivalSpread=true;Endpoint h{{},1},c{{},2};
        h.arrivalChosen=true;h.arrivalPoint[0]=2.f;h.arrivalPoint[1]=1.f;h.arrivalPoint[2]=3.f;
        Arm(h);Arm(c);Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Hello));Tick(h);
        auto prepare=Take(2,lw::Kind::Prepare);lw::Message m;
        assert(prepare.bytes.size()==lw::Bytes&&lw::Decode(prepare.bytes.data(),unsigned(prepare.bytes.size()),m)&&m.flags==lw::Spread);
        assert(h.storage.spread&&h.storage.stats.spread&&!h.arrivalWant);
        Deliver(c,prepare);assert(c.storage.spread&&c.storage.stats.spread&&!c.storage.hostStays);Tick(c);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);assert(h.nativeCalls==1);
        // The client's own frames never carry Spread or a point.
        for(const auto& p:packets)if(p.to==1){assert(lw::Decode(p.bytes.data(),unsigned(p.bytes.size()),m)&&!m.flags);}
        auto commit=Take(2,lw::Kind::Commit);assert(lw::Decode(commit.bytes.data(),unsigned(commit.bytes.size()),m)&&m.flags==lw::Spread);
        Deliver(c,commit);Tick(c);assert(c.nativeCalls==1);
        // The client loads first: no point yet, so no Loaded and no placement at all.
        c.generation++;c.worldReady=true;clockMs+=300;Tick(c);clockMs+=1000;Tick(c);
        assert(!HasPacket(1,lw::Kind::Loaded)&&!c.arrivalCalls&&!c.joinPlacements);
        // The host loads, then wants a point; its next Commit carries it.
        h.generation++;h.worldReady=true;clockMs+=300;Tick(h);clockMs+=300;Tick(h);assert(h.arrivalWant&&h.storage.localLoaded);
        while(HasPacket(2,lw::Kind::Commit))Take(2,lw::Kind::Commit);
        clockMs+=1100;Tick(h);
        auto withPoint=Take(2,lw::Kind::Commit);
        assert(withPoint.bytes.size()==lw::ArrivalBytes&&lw::Decode(withPoint.bytes.data(),unsigned(withPoint.bytes.size()),m)&&
               m.flags==(lw::Spread|lw::JoinArrival)&&m.arrival[0]==2.f&&m.arrival[2]==3.f);
        Deliver(c,withPoint);assert(c.arrivalOffered&&c.offeredPoint[0]==2.f&&c.storage.stats.arrivalsReceived==1);
        c.joinHold=true;clockMs+=300;Tick(c);assert(!HasPacket(1,lw::Kind::Loaded)&&c.joinPlacements>=1&&!c.arrivalCalls);
        c.joinHold=false;clockMs+=300;Tick(c);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        auto resume=Take(2,lw::Kind::Resume);assert(lw::Decode(resume.bytes.data(),unsigned(resume.bytes.size()),m)&&(m.flags&lw::Spread));
        Deliver(c,resume);Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&!c.arrivalCalls&&h.storage.stats.arrivalsSent>=1);
        clockMs+=1000;Tick(h);assert(!h.arrivalWant);
        // No point from the host: the client gives up after its bounded wait and keeps the spawn point.
        Fresh();Endpoint h3{{},1},c3{{},2};
        Arm(h3);Arm(c3);Tick(h3);Tick(c3);Deliver(h3,Take(1,lw::Kind::Hello));Tick(h3);Deliver(c3,Take(2,lw::Kind::Prepare));Tick(c3);
        Deliver(h3,Take(1,lw::Kind::Ready));Tick(h3);Deliver(c3,Take(2,lw::Kind::Commit));Tick(c3);
        c3.generation++;c3.worldReady=true;clockMs+=300;Tick(c3);assert(!HasPacket(1,lw::Kind::Loaded));
        clockMs+=SpreadPointWaitMs+300;Tick(c3);assert(HasPacket(1,lw::Kind::Loaded)&&!c3.joinPlacements&&!c3.arrivalCalls&&c3.storage.spreadGaveUp);
        // A twin instance with its own [twin] arrival keeps that placement.
        Fresh();Endpoint h4{{},1},c4{{},2};c4.twinArrival=true;h4.arrivalChosen=true;
        Arm(h4);Arm(c4);Tick(h4);Tick(c4);Deliver(h4,Take(1,lw::Kind::Hello));Tick(h4);Deliver(c4,Take(2,lw::Kind::Prepare));Tick(c4);
        Deliver(h4,Take(1,lw::Kind::Ready));Tick(h4);Deliver(c4,Take(2,lw::Kind::Commit));Tick(c4);
        c4.generation++;c4.worldReady=true;clockMs+=300;Tick(c4);assert(HasPacket(1,lw::Kind::Loaded)&&c4.arrivalCalls>=1&&!c4.joinPlacements);
        // A host-stays barrier never says Spread (its own arrival already).
        Config::Get().joinImage="auto";
        Fresh();Endpoint h5{{},1},c5{{},2};JoinRunningHost(h5,c5,true);DeliverAll(h5,1,lw::Kind::Hello);
        h5.freshResult="ready";h5.freshImage=LiveImage(9);Tick(h5);
        Deliver(c5,TakeFrame(2,ct::Kind::Offer));Deliver(h5,TakeFrame(1,ct::Kind::Fetch));StreamAll(h5,c5);
        Tick(c5);DeliverAll(h5,1,lw::Kind::Hello);Tick(h5);
        auto p5=Take(2,lw::Kind::Prepare);assert(lw::Decode(p5.bytes.data(),unsigned(p5.bytes.size()),m)&&m.flags==lw::HostStays&&!h5.storage.spread);
        Config::Get().arrivalSpread=false;
        // Off: no Spread, the twin placement as before.
        Fresh();Config::Get().joinImage="file";Endpoint h6{{},1},c6{{},2};h6.arrivalChosen=true;Complete(h6,c6);
        assert(!h6.storage.stats.spread&&!c6.storage.stats.spread&&!h6.storage.stats.arrivalsSent&&!c6.joinPlacements&&c6.arrivalCalls>=1);
        Config::Get().joinImage="auto";
        // Wire: Spread only on host barrier frames, never with HostStays; JoinArrival needs one of them.
        lw::Message w;w.kind=lw::Kind::Commit;w.hostNonce=1;w.clientNonce=2;w.sequence=1;w.lootSeed=3;w.identity=Identity();w.flags=lw::Spread;
        uint8_t b[lw::MaxBytes];assert(lw::Encode(w,b,sizeof(b)));
        w.flags=lw::Spread|lw::JoinArrival;assert(lw::Encode(w,b,sizeof(b))&&lw::Decode(b,lw::ArrivalBytes,m)&&m.flags==w.flags);
        w.flags=lw::Spread|lw::HostStays;assert(!lw::Encode(w,b,sizeof(b)));
        w.flags=lw::Spread;w.kind=lw::Kind::Loaded;assert(!lw::Encode(w,b,sizeof(b)));
        w.flags=lw::JoinArrival;w.kind=lw::Kind::Commit;assert(!lw::Encode(w,b,sizeof(b)));
    }
    {   // [net] rejoin_inventory: a friend the host kept an inventory for gets it in its fresh image request;
        // another peer, or the knob off, gets the host's (no inventory in the request).
        Fresh();Config::Get().rejoinInventory=true;Endpoint h{{},1},c{{},2};h.keptPeer=2;h.keptRevision=17;JoinRunningHost(h,c,true);
        DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1&&h.freshWithInventory==1&&h.freshInventoryRevision==17);
        Fresh();Endpoint h2{{},1},c2{{},2};h2.keptPeer=9;JoinRunningHost(h2,c2,true);
        DeliverAll(h2,1,lw::Kind::Hello);assert(h2.freshRequests==1&&!h2.freshWithInventory);
        // [net] friend_items_with_save: after a load of a save the friend has what it had at it, else its newest, else the host's.
        testFriendSaves=true;
        for(const auto source:{friend_saves::Source::Save,friend_saves::Source::Newest,friend_saves::Source::None}){
            testSource=source;freshFromSave=0;Fresh();Endpoint h4{{},1},c4{{},2};h4.keptPeer=2;h4.keptRevision=17;JoinRunningHost(h4,c4,true);
            DeliverAll(h4,1,lw::Kind::Hello);assert(h4.freshRequests==1&&h4.freshWithInventory==(source!=friend_saves::Source::None)&&freshFromSave==(source==friend_saves::Source::Save));}
        testFriendSaves=false;
        Config::Get().rejoinInventory=false;
        Fresh();Endpoint h3{{},1},c3{{},2};h3.keptPeer=2;h3.keptRevision=17;JoinRunningHost(h3,c3,true);
        DeliverAll(h3,1,lw::Kind::Hello);assert(h3.freshRequests==1&&!h3.freshWithInventory);
    }
    {   // A host playing another session level (its MSSV03 TECH_HUB world) and a client whose own save is
        // TECH_COMMS: the fresh image names TECH_HUB, the client verifies that level's archive and adopts it.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=5;h.worldReady=true;c.generation=0;
        ArmSave(h,TechHub(1));ArmSave(c,TechComms(2));Tick(h);Tick(c);
        auto live=TechHub(8);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;
        DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(h.freshRequests==1&&CountFrames(2,ct::Kind::Offer)==1);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        assert(c.storage.receive.staged&&c.level==&TestHub()&&c.storage.identity==h.storage.fresh.identity);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;c.worldReady=true;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.storage.hostStays&&!h.nativeCalls&&c.storage.stats.transferNativeServed&&c.level==&TestHub()&&h.level==&TestHub());
    }
    {   // A host that went into TECH_HUB alone (a level exit, or a save of that level loaded from the menu) before it
        // opened the session, while its session CHSV file still names TECH_COMMS. Arming activates the file's level;
        // the fresh image names the live one: TECH_HUB becomes the host's active level before anything is offered
        // (before the fix: Compose refused the image as not the active level's, on every Hello), the offer carries
        // TECH_HUB's archive, the client (own save TECH_COMMS) adopts that level, and both are admitted in TECH_HUB
        // while the host keeps its world.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=7;h.worldReady=true;c.generation=0;
        ArmSave(h,TechComms(1));ArmSave(c,TechComms(2));assert(h.level==&Comms()&&c.level==&Comms());
        assert(h.storage.fileIdentity.archive==ArchiveOf(Comms()));
        Tick(h);Tick(c);
        auto live=TechHub(8);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;
        DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1&&h.level==&Comms()); // nothing activated before the image
        Tick(h);assert(h.servedLevelChecks==1&&h.level==&TestHub()&&!std::strcmp(h.storage.stats.freshState,"fresh_image_offered"));
        auto offer=Frame(TakeFrame(2,ct::Kind::Offer));
        std::vector<uint8_t> expected=live;const auto file=TechComms(1);expected.insert(expected.end(),file.begin()+0x100000,file.end());
        lw::Digest digest;TestHash(expected.data(),expected.size(),digest);
        assert(offer.identity.archive==TestHub().canonical&&offer.identity.checkpoint==digest&&lw::SameBuild(offer.identity,BuildOf(h,TestHub())));
        Deliver(c,Packet{1,2,ct::Encode(offer)});Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        assert(c.storage.receive.staged&&c.level==&TestHub()&&c.storage.identity==h.storage.fresh.identity);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);assert(!h.storage.stats.restartRequired&&h.level==&TestHub());
        Deliver(c,Take(2,lw::Kind::Commit));Tick(c);NativeRead(c);
        assert(c.nativeRead==int(expected.size())&&std::equal(expected.begin(),expected.end(),c.native.begin()));
        c.generation++;c.worldReady=true;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.storage.hostStays&&!h.nativeCalls&&h.storage.stats.generation==7&&c.storage.stats.transferNativeServed);
        assert(h.level==&TestHub()&&c.level==&TestHub());
        clockMs+=1000;Tick(h);Tick(c);assert(Ready(h,c)&&h.level==&TestHub());
    }
    {   // The reverse: the host's session file is a TECH_HUB save (arming activates TECH_HUB) but its live world is
        // TECH_COMMS. The live level wins: TECH_COMMS is served under its own archive and both are admitted there.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=4;h.worldReady=true;c.generation=0;
        ArmSave(h,TechHub(1));ArmSave(c,TechComms(2));assert(h.level==&TestHub());Tick(h);Tick(c);
        h.freshResult="ready";h.freshImage=LiveImage(6);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        assert(h.level==&Comms());auto offer=Frame(TakeFrame(2,ct::Kind::Offer));assert(offer.identity.archive==ArchiveOf(Comms()));
        Deliver(c,Packet{1,2,ct::Encode(offer)});Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        assert(c.storage.receive.staged&&c.level==&Comms());
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;c.worldReady=true;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.level==&Comms()&&c.level==&Comms()&&!h.nativeCalls);
    }
    {   // A live level this installation cannot host (its archive is not one the manifest accepts): refused by name
        // on that Hello and retried on a later one, never offered, never a restart; the active level stays.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=7;h.worldReady=true;c.generation=0;
        h.hubInstalled=false;ArmSave(h,TechComms(1));ArmSave(c,TechComms(2));Tick(h);Tick(c);
        auto live=TechHub(8);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;
        DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        assert(h.servedLevelChecks==1&&h.level==&Comms()&&!CountFrames(2,ct::Kind::Offer)&&!h.storage.stats.restartRequired);
        assert(!std::strcmp(h.storage.stats.freshState,"host_world_level_archive_unsupported")&&h.storage.stats.freshFailures==1);
        assert(!h.storage.fresh.ready&&lw::SameBuild(h.storage.identity,h.storage.fileIdentity));
        // A non-session or unregistered live level is refused the same way.
        Fresh();Endpoint h2{{},1},c2{{},2};h2.generation=7;h2.worldReady=true;c2.generation=0;
        ArmSave(h2,TechComms(1));ArmSave(c2,TechComms(2));Tick(h2);Tick(c2);
        auto other=TechComms(8);std::memset(other.data()+32,0,64);std::memcpy(other.data()+32,"Production\\HAB_Airport",23);other.resize(0x100000);
        h2.freshResult="ready";h2.freshImage=other;DeliverAll(h2,1,lw::Kind::Hello);Tick(h2);
        assert(h2.level==&Comms()&&!CountFrames(2,ct::Kind::Offer)&&!std::strcmp(h2.storage.stats.freshState,"host_world_level_not_registered"));
    }
    {   // A client that already holds an identical CHSV file is not trusted with
        // it: a playing host still serves its fresh image. And a client whose
        // Resume shows a new host generation fails (the host must have stayed).
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,true);
        h.freshResult="ready";h.freshImage=LiveImage(3);
        DeliverAll(h,1,lw::Kind::Hello);Tick(h);assert(CountFrames(2,ct::Kind::Offer)==1);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);
        Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;c.worldReady=true;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        auto resume=Take(2,lw::Kind::Resume);lw::Message m;assert(lw::Decode(resume.bytes.data(),unsigned(resume.bytes.size()),m));
        m.generation=6;uint8_t bytes[lw::Bytes];assert(lw::Encode(m,bytes,sizeof(bytes)));
        Deliver(c,Packet{1,2,{bytes,bytes+sizeof(bytes)}});
        assert(c.storage.stats.restartRequired&&State(c,"host_generation_changed_restart_required"));
    }
    {   // A failed or unavailable serialization is retried on a later Hello, never
        // replaced by the CHSV file while the host plays.
        Fresh();Endpoint h{{},1},c{{},2};JoinRunningHost(h,c,false);
        h.freshResult="save_gate_closed";DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        assert(h.freshRequests==1&&h.storage.stats.freshFailures==1&&!CountFrames(2,ct::Kind::Offer)&&!h.storage.stats.restartRequired);
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1); // retry waits 5 s
        clockMs+=5000;h.freshResult="ready";h.freshImage=LiveImage(4);Tick(c);DeliverAll(h,1,lw::Kind::Hello);
        assert(h.freshRequests==2);Tick(h);assert(CountFrames(2,ct::Kind::Offer)==1&&!h.nativeCalls);
        // A world that is not ready makes a Hello wait; serialization needs it.
        Fresh();Endpoint h2{{},1},c2{{},2};JoinRunningHost(h2,c2,true);h2.worldReady=false;
        DeliverAll(h2,1,lw::Kind::Hello);Tick(h2);assert(!h2.freshRequests&&!CountFrames(2,ct::Kind::Offer)&&!HasPacket(2,lw::Kind::Prepare));
        // ... for as long as it takes: its own file is never offered, and its running world never loaded over. The friend hears why.
        for(int second=0;second<600;++second){clockMs+=1000;if(second==300)h2.raw.state=0x1B;if(second==500)testOwnHealth=0;Tick(c2);DeliverAll(h2,1,lw::Kind::Hello);Tick(h2);
            assert(!h2.freshRequests&&!CountFrames(2,ct::Kind::Offer)&&!HasPacket(2,lw::Kind::Prepare)&&!h2.nativeCalls&&h2.generation==5&&h2.storage.phase==LoadPhase::Waiting&&!h2.storage.stats.restartRequired);
            for(auto i=packets.begin();i!=packets.end();){lw::Message m;if(i->to==2&&lw::Decode(i->bytes.data(),unsigned(i->bytes.size()),m)&&m.kind==lw::Kind::Busy){const auto p=*i;i=packets.erase(i);Deliver(c2,p);i=packets.begin();}else ++i;}
            const auto why=c2.storage.stats.hostBusyWhy;if(second<300)assert(!c2.storage.stats.hostBusyAt);else if(second>302)assert(c2.storage.stats.hostBusyAt&&why==(second<500?lw::BusySaveQuestion:lw::BusyDown));}
        testOwnHealth=100;h2.raw.state=0;h2.worldReady=true;clockMs+=1000;Tick(c2);DeliverAll(h2,1,lw::Kind::Hello);assert(h2.freshRequests==1&&!h2.nativeCalls);
    }
    {   // A host at the title screen (generation 0) loads with the client as before.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        Complete(h,c);assert(h.nativeCalls==1&&!h.storage.hostStays&&!h.freshRequests&&!std::strcmp(h.storage.stats.joinImage,"file"));
    }
    {   // Client death after an ordinary first admission (both loaded at the title):
        // the host's copy is dead (native contexts require a restart), the host
        // retires only the peer, waits for the copy's retirement, re-arms, and a
        // relaunched client (new nonce) joins the same world from a fresh image.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        Complete(h,c);packets.clear();assert(h.nativeCalls==1);const auto world=h.generation;
        h.save=TechComms(1); // its CHSV file: the fresh image's second MiB
        h.restart=true;h.ownersIdle=false;Tick(h);
        assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired&&h.storage.stats.suspensions==1&&!h.storage.stats.gameplayReady);
        assert(State(h,"peer_suspended_retiring_copy")&&!std::strcmp(h.storage.stats.suspendReason,"native_contexts_require_process_restart"));
        Deliver(c,Take(2,lw::Kind::Abort));assert(c.storage.stats.restartRequired); // the client relaunches
        // Its late frames and the retirement wait never end the host's session.
        clockMs+=1000;Tick(h);assert(h.storage.stats.suspended&&!h.storage.stats.rearms);
        h.restart=false;Tick(h);assert(h.storage.stats.suspended); // owners still busy
        h.ownersIdle=true;Tick(h);
        assert(!h.storage.stats.suspended&&h.storage.stats.rearms==1&&State(h,"waiting_for_matching_peer")&&!h.storage.stats.restartRequired);
        // A relaunched client process (generation 0, a new nonce) joins.
        Endpoint c2{{},2};c2.generation=0;ArmSave(c2,TechComms(1));Tick(c2);
        // A movie on the host: its image waits for the end, however often the client asks (game/movie_relay.h).
        testHostMovie=true;DeliverAll(h,1,lw::Kind::Hello);assert(!h.freshRequests&&!h.storage.stats.restartRequired);
        auto film=Take(2,lw::Kind::Busy);Deliver(c2,film);assert(c2.storage.stats.hostBusyWhy==lw::BusyFilm&&c2.storage.stats.hostBusyAt&&c2.storage.phase==LoadPhase::Waiting);
        testHostMovie=false;
        // So do a film the relay does not know, and a host in its pause menu or another window: never a refusal, however long.
        for(const uint32_t mask:{0x10u,0x1u}){h.worldHalt=mask;lw::Message why;
            for(int i=0;i<400;++i){clockMs+=1000;Tick(c2);Tick(h);DeliverAll(h,1,lw::Kind::Hello);}
            assert(!h.freshRequests&&!h.storage.stats.freshFailures&&!h.storage.stats.restartRequired&&!c2.storage.stats.restartRequired);
            const auto told=Take(2,lw::Kind::Busy);assert(lw::Decode(told.bytes.data(),unsigned(told.bytes.size()),why));(void)why;
            packets.erase(std::remove_if(packets.begin(),packets.end(),[](const Packet& p){return p.to==2;}),packets.end());}
        // [net] wait_for_friend's own halt is no reason: it is asked for only once the image is there.
        assert(image_wait::HoldOf(0x100,false)==image_wait::Hold::None&&image_wait::HoldOf(0,false)==image_wait::Hold::None&&image_wait::HoldOf(0x110,false)==image_wait::Hold::Film&&
            image_wait::HoldOf(0,true)==image_wait::Hold::Film&&image_wait::HoldOf(0x101,false)==image_wait::Hold::Paused);
    // A save being restored, a level that loads: no pause of anybody. A real one stays one: the menu, the map, a question.
    for(const uint32_t load:{0x8u,0x108u,0x8000u,0x8401u,0x8409u})assert(image_wait::HoldOf(load,false)==image_wait::Hold::Loading);
    for(const uint32_t pause:{0x2u,0x401u,0x4000u,0x800u,0x2000u&0x179FFu})assert(!pause||image_wait::HoldOf(pause,false)==image_wait::Hold::Paused);
    assert(image_wait::HoldOf(0x18,false)==image_wait::Hold::Film);
        h.worldHalt=0;
        // Its player in the middle of something: the image waits for that too, but never longer than 20 s.
        // On a platform that moves it waits until that has arrived.
        testPlatformMoves=true;for(int i=0;i<23;++i){clockMs+=1000;Tick(c2);Tick(h);DeliverAll(h,1,lw::Kind::Hello);assert(!h.freshRequests&&!std::strcmp(h.storage.stats.freshState,"waiting_for_the_hosts_platform"));}testPlatformMoves=false;
        testHostBusy=true;unsigned waited=0;
        for(;!h.freshRequests&&waited<40;++waited){clockMs+=1000;Tick(c2);Tick(h);DeliverAll(h,1,lw::Kind::Hello);}
        assert(waited>=20&&waited<=22&&h.freshRequests==1&&h.freshGeneration==world&&!h.storage.stats.restartRequired);testHostBusy=false;
        // The world halts after the image was asked for (a film begins): it stays asked for, and is made in the first frame that runs.
        h.freshResult="pending";h.worldHalt=0x10;for(int i=0;i<200;++i){clockMs+=1000;Tick(h);}
        assert(h.freshRequests==1&&h.storage.fresh.requested&&!h.storage.stats.freshFailures);h.worldHalt=0;
        h.freshResult="ready";h.freshImage=LiveImage(7);Tick(h);
        Deliver(c2,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c2);
        Tick(c2);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        auto prepare=Take(2,lw::Kind::Prepare);lw::Message m;
        assert(lw::Decode(prepare.bytes.data(),unsigned(prepare.bytes.size()),m)&&m.flags==lw::HostStays&&m.sequence==1&&m.clientNonce==c2.storage.localNonce);
        Deliver(c2,prepare);Tick(c2);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        Deliver(c2,Take(2,lw::Kind::Commit));Tick(c2);NativeRead(c2);c2.generation++;c2.worldReady=true;Tick(c2);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c2,Take(2,lw::Kind::Resume));Tick(c2);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c2)&&h.nativeCalls==1&&h.generation==world&&h.storage.stats.generation==world&&c2.storage.stats.transferNativeServed);
        // A second departure: a crash (new nonce Hello while playing) is a replaced
        // process: suspend, re-arm, the next client is served a new fresh image.
        Endpoint c3{{},2};c3.generation=0;ArmSave(c3,TechComms(1));Tick(c3);packets.erase(std::remove_if(packets.begin(),packets.end(),
            [](const Packet& p){return p.to==2;}),packets.end());
        DeliverAll(h,1,lw::Kind::Hello);
        assert(h.storage.stats.suspended&&h.storage.stats.suspensions==2&&!std::strcmp(h.storage.stats.suspendReason,"peer_process_replaced_restart_required"));
        Tick(h);assert(h.storage.stats.rearms==2);clockMs+=1000;Tick(c3);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==2);
    }
    {   // A client crash after a carried level transition (TECH_COMMS -> TECH_HUB). The host keeps its TECH_HUB
        // world while its CHSV file still names TECH_COMMS. The replaced client (its own save TECH_COMMS) is
        // served the live TECH_HUB image under TECH_HUB's archive, adopts that level and loads it; the host's
        // active level never returns to its file's, its generation never changes, and nothing is reloaded.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub"));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(h);Retire(c);Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Ready);Tick(h);assert(h.switches==1);
        Deliver(c,Take(2,lw::Kind::Commit));Tick(c);assert(c.switches==1);
        h.switchState=c.switchState="requested";h.generation++;c.generation++;
        Tick(h);Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&IsTransitionState(h,"carried")&&h.level==&TestHub()&&c.level==&TestHub());
        assert(h.storage.fileIdentity==HubIdentity()); // the TECH_COMMS file no longer describes the host's world
        const auto world=h.generation;const auto loads=h.storage.stats.nativeLoadCount;const auto imageReads=h.imageReads;
        // The client crashes; the relaunched process (generation 0, own TECH_COMMS save) says Hello.
        packets.clear();Endpoint c2{{},2};c2.generation=0;ArmSave(c2,TechComms(1));Tick(c2);assert(c2.level==&Comms());
        DeliverAll(h,1,lw::Kind::Hello);
        assert(h.storage.stats.suspended&&!std::strcmp(h.storage.stats.suspendReason,"peer_process_replaced_restart_required"));
        Tick(h);assert(h.storage.stats.rearms==1&&State(h,"waiting_for_matching_peer")&&!h.storage.transition.cycle);
        // The Abort that retired the old copy (old client nonce, the host's TECH_HUB identity) reaches the new
        // process, whose identity still names its TECH_COMMS save: not for it, never a mismatch.
        assert(HasPacket(2,lw::Kind::Abort));DeliverAll(c2,2,lw::Kind::Abort);
        assert(!c2.storage.stats.restartRequired&&State(c2,"waiting_for_matching_peer"));
        packets.erase(std::remove_if(packets.begin(),packets.end(),[](const Packet& p){return p.to==2;}),packets.end());
        clockMs+=1000;Tick(c2);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1&&h.freshGeneration==world);
        auto live=TechHub(8);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);
        assert(h.level==&TestHub()&&h.tailReads==1&&h.imageReads==imageReads);
        auto offer=Frame(TakeFrame(2,ct::Kind::Offer));
        std::vector<uint8_t> expected=live;const auto file=TechComms(1);expected.insert(expected.end(),file.begin()+0x100000,file.end());
        lw::Digest digest;TestHash(expected.data(),expected.size(),digest);
        assert(offer.identity.checkpoint==digest&&offer.identity.archive==TestHub().canonical&&lw::SameRuntime(offer.identity,h.storage.fileIdentity));
        Deliver(c2,Packet{1,2,ct::Encode(offer)});Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c2);
        assert(c2.storage.receive.staged&&c2.level==&TestHub()&&c2.storage.identity==h.storage.fresh.identity);
        Tick(c2);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        auto prepare=Take(2,lw::Kind::Prepare);lw::Message m;
        assert(lw::Decode(prepare.bytes.data(),unsigned(prepare.bytes.size()),m)&&m.flags==lw::HostStays&&m.generation==world);
        Deliver(c2,prepare);Tick(c2);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        assert(!h.storage.stats.restartRequired&&!h.storage.stats.suspended&&h.level==&TestHub());
        Deliver(c2,Take(2,lw::Kind::Commit));Tick(c2);NativeRead(c2);
        assert(c2.nativeRead==int(expected.size())&&std::equal(expected.begin(),expected.end(),c2.native.begin()));
        c2.generation++;c2.worldReady=true;Tick(c2);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c2,Take(2,lw::Kind::Resume));Tick(c2);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c2)&&h.generation==world&&h.storage.stats.generation==world&&h.storage.stats.nativeLoadCount==loads);
        assert(h.level==&TestHub()&&c2.level==&TestHub()&&c2.storage.stats.transferNativeServed&&h.storage.hostStays);
        clockMs+=1000;Tick(h);Tick(c2);assert(Ready(h,c2));
    }
    {   // Carry by image ([net] level_transition = image), TECH_COMMS -> TECH_HUB. Hold, announce (image),
        // accept, drain on both; then only the host switches, natively and alone (the copy's catalog carried
        // across, no bootstrap and no loot seed yet); once its new world is ready it keeps it and waits like
        // a rejoin host. The client never switches: it re-arms with a new nonce, adopts the host's fresh
        // TECH_HUB image, loads it beside the host (JoinArrival) and both play on in one session.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        const auto oldClient=c.storage.localNonce;const auto oldHost=h.storage.stats.hostNonce;
        Use(h);const char* why="";assert(LoadChannelTransitionBegin("Production\\TECH_Hub",&why,true));Save(h);
        assert(h.storage.transition.image&&!std::strcmp(h.storage.stats.transitionMode,"image")&&IsTransitionState(h,"announced"));
        auto announce=TakeTransition(2,tw::Kind::Announce);
        {tw::Message m;assert(tw::Decode(announce.bytes.data(),unsigned(announce.bytes.size()),m)&&m.image);}
        Deliver(c,announce);assert(c.storage.transition.image&&IsTransitionState(c,"draining")&&!std::strcmp(c.storage.stats.transitionMode,"image"));
        Deliver(h,TakeTransition(1,tw::Kind::Accept));assert(h.storage.transition.peerAccepted);
        // The client drains and re-arms for the image: no switch, no load, a new nonce, its own level still active.
        Retire(c);Tick(c);
        assert(c.storage.phase==LoadPhase::Waiting&&c.storage.stats.transitionImageWait&&c.switches==0&&c.nativeCalls==1);
        assert(c.storage.localNonce!=oldClient&&!c.storage.stats.hostNonce&&!c.storage.stats.clientNonce&&IsTransitionState(c,"awaiting_image"));
        assert(c.storage.transition.prevClientNonce==oldClient&&c.storage.transition.prevHostNonce==oldHost&&c.level==&Comms());
        // Its Hellos reach a host still draining: proof of life, never "peer process replaced".
        clockMs+=1000;Tick(c);assert(HasPacket(1,lw::Kind::Hello));DeliverAll(h,1,lw::Kind::Hello);
        assert(h.storage.phase==LoadPhase::Draining&&!h.storage.stats.restartRequired&&!h.storage.stats.suspended&&!h.freshRequests);
        // The host drains and switches alone: catalog reserved and committed across its own load.
        Retire(h);const auto hostCalls=h.nativeCalls,hostBoot=h.bootstrapCalls,lootArms=h.lootArms;h.raw.saveRequest=1;Tick(h);
        assert(h.switches==0&&State(h,"level_transition_waiting_for_save_manager")); // its exit's own save still busy
        h.raw={};Tick(h);
        assert(h.switches==1&&h.switchedTo=="Production\\TECH_Hub"&&h.activations==1&&h.nativeCalls==hostCalls+1&&h.bootstrapCalls==hostBoot);
        assert(h.lootArms==lootArms&&h.catalogReserves==1&&h.catalogCommits==1&&IsTransitionState(h,"switching_alone")&&h.level==&TestHub());
        // Requested, not loaded; then a new generation that is not world-ready yet: still switching.
        clockMs+=1000;Tick(h);assert(h.storage.phase==LoadPhase::Draining);
        h.switchState="requested";h.worldReady=false;h.generation++;Tick(h);assert(h.storage.phase==LoadPhase::Draining&&!h.catalogFinishes);
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(!h.freshRequests); // still not its turn
        // Ready: the catalog readback completes, the host keeps the new world and waits for its client.
        h.worldReady=true;Tick(h);
        assert(h.storage.phase==LoadPhase::Waiting&&State(h,"waiting_for_matching_peer")&&IsTransitionState(h,"awaiting_image_client"));
        assert(h.catalogFinishes==1&&h.storage.fileIdentity==HubIdentity()&&!h.storage.stats.hostNonce&&!h.storage.stats.transitioning);
        const auto world=h.generation;h.arrivalChosen=true;h.arrivalPoint[0]=1.5f;h.arrivalPoint[1]=2.f;h.arrivalPoint[2]=-3.f;
        // The client's next Hello: the host serializes its new world and offers that image under TECH_HUB's archive.
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);
        assert(h.freshRequests==1&&h.freshGeneration==world&&h.freshKey==c.storage.localNonce);
        auto live=TechHub(9);live.resize(0x100000);assert(!testWaitAsked&&testLevelEntries>0);h.freshResult="ready";h.freshImage=live;Tick(h);
        Tick(h);assert(testWaitAsked);   // [net] wait_for_friend: the image is made, the host's world stands still from here
        auto offer=Frame(TakeFrame(2,ct::Kind::Offer));assert(offer.identity.archive==TestHub().canonical&&offer.clientNonce==c.storage.localNonce);
        Deliver(c,Packet{1,2,ct::Encode(offer)});Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);
        assert(c.storage.receive.staged&&c.level==&TestHub()&&c.storage.identity==h.storage.fresh.identity);
        // The host-stays barrier: only the client loads (its second native load in this process, the catalog
        // carried across it), at the host's arrival point.
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        auto prepare=Take(2,lw::Kind::Prepare);lw::Message pm;
        assert(lw::Decode(prepare.bytes.data(),unsigned(prepare.bytes.size()),pm)&&(pm.flags&lw::HostStays)&&(pm.flags&lw::JoinArrival));
        assert(pm.clientNonce==c.storage.localNonce&&pm.generation==world);
        Deliver(c,prepare);Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);
        Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        assert(c.nativeCalls==2&&c.switches==0&&c.catalogCommits==1&&c.arrivalOffers>=1&&c.offeredPoint[0]==1.5f&&c.offeredPoint[2]==-3.f);
        NativeRead(c);assert(c.nativeRead>0);
        Tick(h);assert(testWaitAsked);
        c.generation++;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);assert(!testWaitAsked);   // ... until the friend has loaded it
        Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.generation==world&&h.storage.hostStays&&c.storage.stats.transferNativeServed&&c.joinPlacements>=1);
        assert(h.level==&TestHub()&&c.level==&TestHub()&&h.switches==1&&c.switches==0);
        for(const auto* e:{&h,&c}){const auto& s=e->storage.stats;
            assert(s.transitions==1&&s.imageCarries==1&&!std::strcmp(s.transitionState,"carried_by_image")&&!s.transitionImageWait&&!s.restartRequired);}
        assert(!h.storage.transition.image&&!c.storage.transition.image);
        clockMs+=1000;Tick(h);Tick(c);assert(Ready(h,c));
    }
    for(const bool slow:{true,false}){
        // [net] level_together: the client enters the level itself, at the same time; the host's image follows into it. slow: the
        // host is done first, has its image over and prepares the barrier while the client still loads.
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));
        const auto from=c.generation;Retire(c);c.raw.saveRequest=1;Tick(c);
        assert(c.switches==0&&c.storage.phase==LoadPhase::Draining&&State(c,"level_transition_waiting_for_save_manager"));
        c.raw={};Tick(c);
        assert(c.switches==1&&c.switchedTo=="Production\\TECH_Hub"&&c.nativeCalls==1&&c.level==&TestHub()&&c.storage.transition.together);
        assert(c.storage.phase==LoadPhase::Waiting&&c.storage.stats.transitionImageWait&&c.catalogReserves==1&&c.catalogCommits==1);
        assert(c.storage.catalogReservation.nextGeneration==from+2&&IsTransitionState(c,"loading_together"));
        const auto own=[&]{c.switchState="requested";c.generation++;c.worldReady=true;Tick(c);
            assert(!c.storage.transition.together&&c.storage.phase==LoadPhase::Waiting&&c.storage.beforeGeneration==from+1&&!c.storage.stats.restartRequired);};
        const auto arrival=[&](Endpoint& e,bool admitted){Use(e);const auto w=LoadChannelArrival(admitted);Save(e);return w;};
        {const auto w=arrival(c,false);assert(!w.arriving&&!w.halt);}                        // still the old level, then the loading screen
        if(!slow){own();const auto w=arrival(c,false);assert(w.arriving&&w.halt&&!w.admitting);   // [net] arrival_cover: nobody's world
            c.ownersIdle=false;Tick(c);assert(arrival(c,false).arriving&&!arrival(c,false).halt);c.ownersIdle=true;Tick(c);}   // ... stands still only while nothing needs its frames
        {const auto w=arrival(h,false);assert(!w.arriving&&!w.halt&&!w.admitting);}          // never the host
        // The friend asks every second while the host loads; the image is asked for in the first tick after its level stands, fade over.
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(!h.freshRequests);
        Retire(h);Tick(h);assert(h.switches==1);clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);
        level_transition_native::testScreenFades=true;h.switchState="requested";h.generation++;h.worldReady=true;Tick(h);Tick(h);assert(!h.freshRequests);
        level_transition_native::testScreenFades=!slow;if(!slow){clockMs+=1499;Tick(h);assert(!h.freshRequests);clockMs+=1;}   // a fade that does not end: 1.5 s at most
        Tick(h);assert(h.freshRequests==1&&h.freshKey==c.storage.localNonce);level_transition_native::testScreenFades=false;
        const auto world=h.generation;clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1);
        auto live=TechHub(9);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);assert(c.storage.receive.staged);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        if(slow){
            Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);
            assert(c.storage.phase==LoadPhase::Waiting&&!HasPacket(1,lw::Kind::Ready)&&c.nativeCalls==1);   // not before its own level is there
            for(int i=0;i<90;++i){clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);DeliverAll(c,2,lw::Kind::Prepare);}
            assert(!h.storage.stats.restartRequired&&!c.storage.stats.restartRequired&&h.storage.phase==LoadPhase::Preparing);   // the host waits for a slow PC
            own();clockMs+=1000;Tick(h);
        }
        Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);DeliverAll(h,1,lw::Kind::Ready);Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        assert(c.nativeCalls==2&&c.switches==1&&c.catalogReserves==1&&c.catalogCommits==1&&!c.catalogFinishes);   // one reservation for both loads
        assert(testCoverLoads&&level_transition_native::testFadeWatches);{const auto w=arrival(c,false);assert(w.arriving&&!w.halt);}   // covered through the load, never halted in it
        NativeRead(c);assert(c.nativeRead>0);c.generation++;assert(arrival(c,false).arriving);
        c.joinHold=true;c.arrivalOffered=true;Tick(c);assert(!c.catalogFinishes&&arrival(c,false).arriving);c.joinHold=false;   // ... until it stands beside the host
        clockMs+=250;Tick(c);assert(c.catalogFinishes==1);
        Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.generation==world&&c.generation==from+2&&c.storage.stats.transferNativeServed&&IsTransitionState(c,"carried_by_image"));
        {auto w=arrival(c,false);assert(!w.arriving&&!w.halt&&w.admitting);w=arrival(c,true);assert(!w.admitting);w=arrival(h,false);assert(!w.admitting);}
        Config::Get().levelTogether=false;
    }
    for(const int fault:{0,1,2,3}){
        // [net] level_state = shadow: the host's state goes over at its switch, the friend takes it over at its own, and after both loads
        // the two are compared; the image way is the same as without. 1: nothing comes in 1.5 s, 2: it cannot be taken over, 3: it differs.
        namespace nat=level_transition_native;namespace lsn=level_state;
        nat::testShadow=true;nat::testStateFails=fault==2;for(auto& m:nat::testStates)m=nat::TestState{};
        auto& hs=nat::testStates[1];auto& cs=nat::testStates[2];
        hs.written.header.assign(lsn::HeaderBytes,7);hs.written.stream.assign(1436,9);hs.written.table={{1,2,3},{4,5,6}};hs.written.rng=77;
        hs.raw.table=cs.raw.table={{1,2,3},{4,5,6}};if(fault==3)cs.raw.table[1].value=8;
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(c);Tick(c);assert(c.switches==0&&State(c,"level_transition_waiting_for_the_hosts_state")&&!c.storage.stats.restartRequired);
        const auto states=[&](uint64_t to){std::vector<Packet> out;for(auto i=packets.begin();i!=packets.end();){lsn::Message m;
            if(i->to==to&&lsn::Decode(i->bytes.data(),unsigned(i->bytes.size()),m)){out.push_back(*i);i=packets.erase(i);}else ++i;}return out;};
        Retire(h);Tick(h);assert(h.switches==1&&hs.order&&states(2).empty());                        // not before its game thread wrote it
        if(fault!=1){hs.have=true;Tick(h);auto sent=states(2);assert(sent.size()==1);
            auto wrong=sent[0];wrong.bytes[40]^=1;const auto refused=c.storage.stats.rejected;Deliver(c,wrong);assert(c.storage.stats.rejected==refused+1&&c.storage.shadow.on&&!c.storage.shadow.received);
            Deliver(c,sent[0]);assert(cs.given.rng==77&&cs.given.table.size()==2&&cs.given.stream.size()==1436);
        }else{clockMs+=ShadowWaitMs-1;Tick(c);assert(!c.switches);clockMs+=1;}
        Tick(c);assert(c.switches==1&&c.storage.transition.together);
        if(fault==1){hs.have=true;Tick(h);auto late=states(2);assert(late.size()==1);Deliver(c,late[0]);assert(!c.storage.shadow.received&&!c.storage.stats.restartRequired);}
        c.switchState="requested";c.generation++;c.worldReady=true;Tick(c);assert(!c.storage.stats.shadowCompares);DeliverAll(h,1,lw::Kind::Hello);
        h.switchState="requested";h.generation++;h.worldReady=true;Tick(h);auto after=states(2);assert(after.size()==1);
        Deliver(c,after[0]);const auto& s=c.storage.stats;assert(s.shadowCompares==1&&!s.restartRequired&&s.shadowTable==(fault==3?1u:0u));
        assert(!std::strcmp(s.shadowState,fault==0?"same":fault==3?"different":"compared_without_the_hosts_state"));
        Deliver(c,after[0]);assert(c.storage.stats.shadowCompares==1);
        Tick(h);assert(h.freshRequests==1&&c.storage.phase==LoadPhase::Waiting&&c.storage.stats.transitionImageWait);   // the image way goes on as ever
        nat::testShadow=nat::testStateFails=false;Config::Get().levelTogether=false;
    }
    {   // ... and its own switch failing ends the session, as a failed load does.
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));Retire(c);Tick(c);assert(c.switches==1);
        c.switchState="failed:level_entry_not_found";Tick(c);assert(c.storage.stats.restartRequired);
        Config::Get().levelTogether=false;
    }
    for(const bool asked:{false,true}){
        // Clothes and space suits: the host's player is replaced inside the level. The drain is the image carry's; then nobody
        // loads or switches on the host, its generation stays, and the client loads a fresh image of the same level.
        // asked: only the client's script did it; it asks, and the host opens the same cycle.
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();assert(h.level==&TestHub()&&c.level==&TestHub());
        const auto world=h.generation,mine=c.generation;const auto loads=h.nativeCalls,entries=testLevelEntries;
        if(asked){
            Use(c);LoadChannelSwapRequest();LoadChannelSwapRequest();Save(c);Tick(c);Deliver(h,TakeTransition(1,tw::Kind::Request));
            assert(h.storage.stats.swapRequests==1&&!h.storage.stats.transitionRequests&&h.storage.phase==LoadPhase::Playing);
            clockMs+=1000;Tick(c);Deliver(h,TakeTransition(1,tw::Kind::Request));assert(h.storage.stats.swapRequests==1);   // asked again, counted once
            DeliverAll(h,1,lw::Kind::Active);}
        Use(h);const char* why="";assert(LoadChannelSwapBegin(&why));Save(h);
        assert(h.storage.stats.transitioning&&h.storage.stats.transitionSwap&&!std::strcmp(h.storage.stats.transitionMode,"swap"));
        Deliver(c,TakeTransition(2,tw::Kind::Announce));assert(c.storage.transition.swap&&c.storage.stats.transitionSwap);
        Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(c);Tick(c);assert(c.storage.stats.transitionImageWait&&c.switches==0&&!c.storage.transition.together);   // level_together has no level to enter
        Retire(h);h.swapReady=false;Tick(h);assert(!h.swapRuns&&State(h,"player_swap_waits_for_private_objects"));h.swapReady=true;   // the old copy's torch light
        Tick(h);assert(h.swapRuns==1&&h.switches==0&&h.nativeCalls==loads&&!h.catalogReserves&&IsTransitionState(h,"player_swap_running"));
        clockMs+=1000;Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.storage.phase==LoadPhase::Draining&&!h.freshRequests);   // its new player does not stand yet
        h.swapSettled=true;Tick(h);
        assert(h.storage.phase==LoadPhase::Waiting&&IsTransitionState(h,"awaiting_image_client")&&h.generation==world&&testLevelEntries==entries);
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1&&h.freshGeneration==world);
        auto live=TechHub(9);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);Tick(h);
        assert(!testWaitAsked);   // [net] wait_for_friend = 1 is for a level's start: the host plays on
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);assert(c.storage.receive.staged);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.generation==world&&c.generation==mine+1&&h.storage.hostStays&&h.nativeCalls==loads);
        for(const auto* e:{&h,&c})assert(IsTransitionState(*e,"player_swapped")&&!e->storage.stats.transitionSwap&&!e->storage.transition.image&&!e->storage.stats.restartRequired);
        clockMs+=1000;Tick(h);Tick(c);assert(Ready(h,c));Config::Get().levelTogether=false;
    }
    for(const bool running:{false,true}){   // The partner's game is gone in the middle of it: the host keeps its world and waits for it to join again.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelSwapBegin());Save(h);Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));
        if(running){Retire(h);Tick(h);assert(h.swapRuns==1);}
        clockMs+=session_timeouts::kLevelTransitionLoadMs+PeerTimeoutMs+1000;Tick(h);
        assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired&&!h.storage.stats.transitioning&&!h.storage.stats.transitionSwap);
        h.swapSettled=true;Retire(h);Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&!h.storage.transition.swap&&!h.storage.stats.restartRequired);
    }
    for(const bool loaded:{false,true}){   // The host's player Character is another one, whatever made it: only the partner joins again.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        h.worldLoaded=loaded;h.generation++;Tick(h);assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired);
        h.generation++;Retire(h);Tick(h);Tick(h);                                                      // ... and once more while the copy is retired
        assert(h.storage.phase==LoadPhase::Waiting&&h.storage.beforeGeneration==h.generation&&!h.storage.stats.restartRequired&&HasPacket(2,lw::Kind::Abort));
    }
    {   // A host that cannot open the cycle keeps its world: the partner's copy is retired, the partner joins again.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();h.targetVerdict="checkpoint_archive_changed";
        Use(h);const char* why="";assert(!LoadChannelSwapBegin(&why)&&!std::strcmp(why,"checkpoint_archive_changed")&&h.storage.phase==LoadPhase::Playing);LoadChannelAbort("player_swap_cycle_refused");Save(h);
        assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired);
    }
    {   // Carry by image: a failure of the host's own switch ends the session, and the Abort (addressed to the
        // cycle the client left) still reaches the client waiting with its new nonce.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(c);Tick(c);assert(c.storage.stats.transitionImageWait);
        Retire(h);Tick(h);assert(h.switches==1);
        h.switchState="failed:level_entry_not_found";Tick(h);
        assert(h.storage.stats.restartRequired&&State(h,"level_transition_native_switch_failed_restart_required"));
        DeliverAll(c,2,lw::Kind::Abort);
        assert(c.storage.stats.restartRequired&&State(c,"peer_aborted_restart_required")&&!c.storage.stats.transitionImageWait);
        // A client that never hears from the host again is not held by the image wait for ever: Waiting has no
        // peer timeout, so the wait itself is bounded (host level load + image build + transfer).
        Fresh();Endpoint a{{},1},b{{},2};a.generation=b.generation=0;a.fromSave=b.fromSave=true;a.save=b.save=TechComms(1);
        Complete(a,b);packets.clear();
        Use(a);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(a);
        Deliver(b,TakeTransition(2,tw::Kind::Announce));Retire(b);Tick(b);assert(b.storage.stats.transitionImageWait);
        clockMs+=ImageWaitMs;Tick(b);assert(!b.storage.stats.restartRequired);
        clockMs+=1000;Tick(b);assert(b.storage.stats.restartRequired&&State(b,"level_transition_image_wait_timeout_restart_required"));
    }
    {   // Carry by image: a client that refuses the destination ends the session as a level exit, as with carry.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechComms(1);Complete(h,c);packets.clear();c.targetVerdict="level_transition_destination_not_a_session_level";
        Use(h);assert(LoadChannelTransitionBegin("Production\\TECH_Hub",nullptr,true));Save(h);
        Deliver(c,TakeTransition(2,tw::Kind::Announce));assert(c.storage.phase==LoadPhase::Playing);
        Deliver(h,TakeTransition(1,tw::Kind::Refuse));assert(!h.storage.stats.concluded&&!h.storage.stats.restartRequired&&h.storage.transition.alone);
        Deliver(c,Take(2,lw::Kind::Conclude));assert(c.storage.stats.concluded);
        Retire(h);Tick(h);assert(h.switches==1);h.switchState="requested";h.generation++;Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&h.level==&TestHub());
    }
    {   // A client's death (Session noted the dead copy) ends the session on both as
        // in 0.9.6 unless [net] death_rejoin: the host does not suspend.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        Complete(h,c);packets.clear();Use(h);LoadChannelNotePeerDeath();Save(h);h.restart=true;Tick(h);
        assert(!h.storage.stats.suspended&&h.storage.stats.restartRequired&&State(h,"native_contexts_require_process_restart"));
        Deliver(c,Take(2,lw::Kind::Abort));assert(c.storage.stats.restartRequired);
        Fresh();Config::Get().deathRejoin=true;Endpoint h2{{},1},c2{{},2};h2.generation=c2.generation=0;
        Complete(h2,c2);packets.clear();Use(h2);LoadChannelNotePeerDeath();Save(h2);h2.restart=true;Tick(h2);
        assert(h2.storage.stats.suspended&&!h2.storage.stats.restartRequired);Config::Get().deathRejoin=false;
        // The host's own death is never a rejoin, even with death_rejoin (the copy also read player_death_restart_required).
        for(int signal=0;signal<2;++signal){
            Fresh();Config::Get().deathRejoin=true;Endpoint h3{{},1},c3{{},2};h3.generation=c3.generation=0;
            Complete(h3,c3);packets.clear();Use(h3);LoadChannelNotePeerDeath();
            if(signal)testLocalDeathSeen=true;else LoadChannelNoteLocalDeath();
            Save(h3);h3.restart=true;Tick(h3);
            assert(!h3.storage.stats.suspended&&h3.storage.stats.restartRequired&&State(h3,"native_contexts_require_process_restart"));
            Deliver(c3,Take(2,lw::Kind::Abort));assert(c3.storage.stats.restartRequired);
            testLocalDeathSeen=false;Config::Get().deathRejoin=false;
        }
    }
    {   // A copy that does not retire never ends the host's game (for a while it did after 75 s): it says what keeps it,
        // tells a partner that asks, and lets it in as soon as the copy is gone.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        Complete(h,c);packets.clear();h.restart=true;Tick(h);assert(h.storage.stats.suspended);
        Endpoint again{{},2};again.generation=0;Arm(again);again.identity=h.identity;Tick(again);DeliverAll(h,1,lw::Kind::Hello);
        auto busy=Take(2,lw::Kind::Busy);lw::Message bm;assert(lw::Decode(busy.bytes.data(),unsigned(busy.bytes.size()),bm)&&!bm.sequence&&bm.clientNonce==again.storage.localNonce);
        Deliver(again,busy);assert(again.storage.stats.hostBusyAt&&again.storage.stats.hostBusyWhy==lw::BusyClearing&&again.storage.phase==LoadPhase::Waiting&&!again.storage.stats.hostNonce);
        Deliver(c,busy);assert(!c.storage.stats.hostBusyAt);                                       // not for another process
        for(int i=0;i<20;++i){clockMs+=60000;Tick(h);}assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired&&h.storage.phase==LoadPhase::Suspended);
        Use(h);LoadChannelNoteRetirement("scripted_or_falling_body",false);Save(h);Tick(h);assert(!std::strcmp(h.storage.stats.suspendBlocker,"scripted_or_falling_body"));
        h.restart=false;Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&!h.storage.stats.suspended&&!h.storage.stats.restartRequired);
    }
    {   // A body the engine does not let go of: the host plays on, says what helps, and takes the friend in as soon as it is gone. Nobody is
        // ever told that the host has to start its game again.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;Complete(h,c);packets.clear();h.restart=true;Tick(h);
        Use(h);LoadChannelNoteRetirement("partner_copy_body",true);Save(h);h.restart=false;h.ownersIdle=false;for(int i=0;i<5;++i){clockMs+=60000;Tick(h);}
        assert(h.storage.stats.needsLoad&&h.storage.stats.suspended&&!h.storage.stats.restartRequired);
        Endpoint again{{},2};again.generation=0;Arm(again);Tick(again);packets.erase(std::remove_if(packets.begin(),packets.end(),[](const Packet& p){return p.to==2;}),packets.end());
        DeliverAll(h,1,lw::Kind::Hello);Deliver(again,Take(2,lw::Kind::Busy));assert(again.storage.stats.hostBusyWhy==lw::BusyNeedsLoad);
        assert(State(h,"host_needs_a_load"));Use(h);assert(!std::strcmp(LoadChannelFriendWaitsFor(),"partner_copy_body"));
        LoadChannelNoteRetirement("",false);Save(h);h.ownersIdle=true;Tick(h);                 // its own next load, or the body went
        assert(h.storage.phase==LoadPhase::Waiting&&!h.storage.stats.suspended&&!h.storage.stats.needsLoad&&!h.storage.stats.restartRequired);
    }
    {   // The host's own player loads a save: the request waits for the copy to go, runs once, and the host re-arms in its world.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;Complete(h,c);packets.clear();
        Use(h);assert(LoadChannelHoldsOwnLoad());Save(h);Use(c);assert(!LoadChannelHoldsOwnLoad());Save(c);          // only the host's waits
        h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);LoadChannelAbort("host_loads_its_own_save");Save(h);h.ownersIdle=false;Tick(h);Tick(h);
        assert(h.storage.stats.suspended&&State(h,"own_load_waits_for_the_copy")&&!h.ownLoadRuns&&!h.storage.stats.restartRequired);
        Use(h);assert(LoadChannelHoldsOwnLoad());Save(h);
        h.ownersIdle=true;Retire(h);Tick(h);Tick(h);assert(h.ownLoadRuns==1&&State(h,"own_load_running")&&h.storage.phase==LoadPhase::Suspended);
        Use(h);assert(!LoadChannelHoldsOwnLoad());Save(h);                                                            // its own request passes
        h.generation++;Tick(h);Tick(h);Tick(h);
        assert(h.storage.phase==LoadPhase::Waiting&&h.storage.beforeGeneration==h.generation&&!h.storage.stats.restartRequired&&h.ownLoadRuns==1);
    }
    {   // The save it loads is one of another level: that is the level a friend joins from then on, not the one the session was in.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();
        assert(h.level==&TestHub());h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);LoadChannelAbort("host_loads_its_own_save");Save(h);Retire(h);Tick(h);Tick(h);assert(h.ownLoadRuns==1);
        level_transition_native::testLoaded=&Comms();h.generation++;Tick(h);Tick(h);level_transition_native::testLoaded=nullptr;
        assert(h.storage.phase==LoadPhase::Waiting&&h.level==&Comms()&&!h.storage.stats.restartRequired);
    }
    {   // ... and a copy that does not go keeps it waiting for a few seconds only: the host gets its save, not the partner.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;Complete(h,c);packets.clear();
        h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);LoadChannelAbort("host_loads_its_own_save");Save(h);h.ownersIdle=false;Tick(h);assert(!h.ownLoadRuns);
        clockMs+=OwnLoadWaitMs+100;Tick(h);assert(h.ownLoadRuns==1&&h.storage.stats.suspended&&!h.storage.stats.restartRequired);
    }
    for(const int lost:{0,1,2,3}){
        // Game over ([net] host_death_rejoin): the host's last save is held, both drain, only the host loads it, and the client (its
        // game never ends) loads a fresh image of that world. lost: the client is gone 1 before, 2 after the host's load began;
        // 3: nobody is, but the save is mission 1's beginning (net/opening_policy.h): the client waits for that as well.
        Fresh();Config::Get().joinImage="auto";Config::Get().levelTogether=true;Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        h.fromSave=c.fromSave=true;h.save=c.save=TechHub(1);Complete(h,c);packets.clear();const auto world=h.generation,mine=c.generation;
        Use(h);const char* why="";assert(!LoadChannelReloadBegin(&why)&&!std::strcmp(why,"reload_without_a_held_load")&&h.storage.phase==LoadPhase::Playing);Save(h);
        h.ownLoadHeld=true;h.ownLoadSince=clockMs;Use(h);assert(LoadChannelReloadBegin(&why)&&LoadChannelHoldsOwnLoad());Save(h);
        assert(h.storage.stats.transitioning&&h.storage.stats.transitionReload&&!h.storage.stats.transitionSwap&&!std::strcmp(h.storage.stats.transitionMode,"reload"));
        Deliver(c,TakeTransition(2,tw::Kind::Announce));assert(c.storage.transition.swap&&c.storage.transition.reload&&c.storage.stats.transitionReload&&!c.storage.stats.transitionSwap);
        Deliver(h,TakeTransition(1,tw::Kind::Accept));
        Retire(c);Tick(c);assert(c.storage.stats.transitionImageWait&&c.switches==0&&!c.storage.transition.together);
        if(lost==1){   // the host gets its save without the partner's cycle, as when it loads one itself
            h.ownersIdle=false;clockMs+=session_timeouts::kLevelTransitionDrainMs+PeerTimeoutMs+1000;Tick(h);assert(h.storage.stats.suspended&&!h.storage.stats.transitionReload&&!h.ownLoadRuns);
            Tick(h);assert(!h.ownLoadRuns&&State(h,"own_load_waits_for_the_copy"));                                   // counted from the suspension
            h.ownersIdle=true;Retire(h);Tick(h);assert(h.ownLoadRuns==1);h.generation++;Tick(h);Tick(h);Tick(h);
            assert(h.storage.phase==LoadPhase::Waiting&&!h.storage.stats.restartRequired&&!h.storage.transition.reload);Config::Get().levelTogether=false;continue;}
        Retire(h);Tick(h);assert(h.ownLoadRuns==1&&h.switches==0&&h.swapRuns==0&&State(h,"host_reload_running"));Use(h);assert(!LoadChannelHoldsOwnLoad());Save(h);
        clockMs+=1000;Tick(h);Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.storage.phase==LoadPhase::Draining&&!h.freshRequests);
        if(lost==2){
            h.generation++;h.ownersIdle=false;clockMs+=session_timeouts::kLevelTransitionLoadMs+PeerTimeoutMs+1000;Tick(h);assert(h.storage.stats.suspended&&!h.storage.stats.restartRequired);
            h.ownersIdle=true;Tick(h);Tick(h);assert(h.storage.phase==LoadPhase::Waiting&&!h.storage.stats.restartRequired&&h.ownLoadRuns==1);Config::Get().levelTogether=false;continue;}
        h.generation++;for(int i=0;i<3&&h.storage.phase!=LoadPhase::Waiting;++i)Tick(h);
        assert(h.storage.phase==LoadPhase::Waiting&&IsTransitionState(h,"awaiting_image_client")&&h.generation==world+1&&!h.storage.stats.suspended);
        if(lost==3){
            openingPolicy=opening::Policy{};h.world={opening::kOpenings[0].leaf,opening::kOpenings[0].parent,false};testHostBusy=true;
            for(int i=0;i<28;++i){clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);Deliver(c,Take(2,lw::Kind::Busy));
                assert(!h.freshRequests&&c.storage.stats.hostBusyWhy==lw::BusyOpening&&c.storage.phase==LoadPhase::Waiting);}
            testHostBusy=false;for(int i=0;i<6&&!h.freshRequests;++i){clockMs+=1000;Tick(c);Tick(h);DeliverAll(h,1,lw::Kind::Hello);}
        }
        clockMs+=1000;Tick(c);DeliverAll(h,1,lw::Kind::Hello);assert(h.freshRequests==1&&h.freshGeneration==world+1);
        auto live=TechHub(9);live.resize(0x100000);h.freshResult="ready";h.freshImage=live;Tick(h);Tick(h);
        Deliver(c,TakeFrame(2,ct::Kind::Offer));Deliver(h,TakeFrame(1,ct::Kind::Fetch));StreamAll(h,c);assert(c.storage.receive.staged);
        Tick(c);DeliverAll(h,1,lw::Kind::Hello);Tick(h);
        Deliver(c,Take(2,lw::Kind::Prepare));Tick(c);Deliver(h,Take(1,lw::Kind::Ready));Tick(h);Deliver(c,Take(2,lw::Kind::Commit));Tick(c);
        NativeRead(c);c.generation++;Tick(c);Deliver(h,Take(1,lw::Kind::Loaded));Tick(h);Deliver(c,Take(2,lw::Kind::Resume));Tick(c);Deliver(h,Take(1,lw::Kind::Active));Tick(h);
        assert(Ready(h,c)&&h.generation==world+1&&c.generation==mine+1&&h.storage.hostStays);
        for(const auto* e:{&h,&c})assert(IsTransitionState(*e,"reloaded")&&!e->storage.stats.transitionReload&&!e->storage.transition.reload&&!e->storage.stats.restartRequired);
        Config::Get().levelTogether=false;
    }
    {   // The host's own player loads another world, with a partner or while one is being retired: only the partner goes.
        Fresh();Config::Get().joinImage="auto";Endpoint h{{},1},c{{},2};h.generation=c.generation=0;
        Complete(h,c);packets.clear();h.generation++;Tick(h);
        assert(!h.storage.stats.restartRequired&&h.storage.stats.suspended&&HasPacket(2,lw::Kind::Abort));
        Fresh();Endpoint h2{{},1},c2{{},2};h2.generation=c2.generation=0;Complete(h2,c2);packets.clear();
        Use(c2);LoadChannelAbort("client_failed");Save(c2);Deliver(h2,Take(1,lw::Kind::Abort));
        assert(h2.storage.stats.suspended&&!std::strcmp(h2.storage.stats.suspendReason,"peer_aborted_restart_required"));
        h2.ownersIdle=false;h2.generation++;Tick(h2);assert(!h2.storage.stats.restartRequired&&h2.storage.stats.suspended);
        h2.ownersIdle=true;Tick(h2);assert(h2.storage.phase==LoadPhase::Waiting&&h2.storage.beforeGeneration==h2.generation);
        // [net] join_image = file keeps the old contract: any failure ends both.
        Fresh();Endpoint h3{{},1},c3{{},2};h3.generation=c3.generation=0;Complete(h3,c3);Config::Get().joinImage="file";
        h3.restart=true;Tick(h3);assert(h3.storage.stats.restartRequired&&!h3.storage.stats.suspended);
    }
    std::printf("load host-stays: fresh image of the running world, client-only load, host generation kept, retries, title-screen barrier, "
        "peer suspension and rejoin after a death or a replaced process PASS\n");

}
