#include "net/load_channel.h"
#include "net/friend_out.h"
#include "net/load_wire.h"
#include "net/checkpoint_transfer.h"
#include "net/image_stream.h"
#include "net/share_channel.h"
#include "net/transport.h"
#include "net/session.h"
#include "net/session_timeouts.h"
#include "net/joinable_policy.h"
#include "net/drain_policy.h"
#include "net/alive_beat.h"
#include "game/full_player_copy.h"
#include "net/admission_skew.h"
#include "net/level_transition_wire.h"
#include "net/level_transition_native.h"
#include "net/real_level.h"
#include "game/level_exit_policy.h"
#include "game/level_registry.h"
#include "game/checkpoint_control.h"
#include "game/checkpoint_identity.h"
#include "game/checkpoint_slot.h"
#include "game/checkpoint_state.h"
#include "game/fresh_checkpoint.h"
#include "game/movie_relay.h"
#include "net/load_wait.h"
#include "net/arrival_cover.h"
#include "net/image_wait_policy.h"
#include "game/together.h"
#include "net/opening_policy.h"
#include "game/fresh_checkpoint_image.h"
#include "game/join_arrival.h"
#include "game/rejoin_inventory.h"
#include "game/friend_saves.h"
#include "game/restored_scripts.h"
#include "game/save_guard.h"
#include "game/native_health_sync.h"
#include "game/spectate.h"
#include "game/character_spawn.h"
#include "game/full_player_catalog_lifetime.h"
#include "game/full_player_retirement.h"
#include "game/full_player_death.h"
#include "game/player_hiding_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/loot_seed.h"
#include "game/loot_seed_policy.h"
#include "core/log.h"
#include "core/config.h"
#include "core/twin.h"
#include <algorithm>
#include <windows.h>
#include <cstring>
#include <vector>

namespace aimp {namespace {
namespace lw=load_wire;
namespace ct=checkpoint_transfer;
namespace tw=level_transition_wire;
// Draining: a carried level transition retires the admitted cycle on both endpoints (no failure, no
// restart) before the next cycle (sequence+1) prepares, commits and switches level natively.
enum class LoadPhase { Disabled,Waiting,Preparing,Loading,Resuming,Playing,Draining,Failed,Suspended };
// A suspended host waits this long for the old copy's native retirement; past
// it the host keeps playing alone and reports the stuck retirement.
constexpr uint32_t OwnLoadWaitMs=8000;     // the host's own load waits this long at most for the partner's copy to go
constexpr uint32_t SuspendReportMs=5000;   // a suspended host says what keeps the last partner's copy
// Peer silence must outlast either instance's longest stall (session_timeouts.h).
constexpr uint32_t RetryMs=1000,PrepareTimeoutMs=45000,LoadTimeoutMs=120000,PeerTimeoutMs=session_timeouts::kPeerSilenceMs;
// [net] wait_for_friend: a game loading a level says nothing while its main thread is busy (63 s on a loaded PC, twin); silent longer than this while it loads, the host's world goes on.
constexpr uint32_t WaitLoadingSilenceMs=120000;
constexpr uint32_t ComeBackDrainMs=30000;   // a friend that asks again has cleared up by then, or its game starts again after all
// Checkpoint transfer pacing and recovery. Four 64 KiB chunks per tick while
// the transport holds under 512 KiB keeps 2 MiB to a fraction of a second on
// a LAN without flooding a slow Steam relay. A stalled stream is resumed at
// the first missing chunk; the whole transfer has a fixed deadline.
constexpr uint32_t TransferChunksPerTick=4,TransferBacklogBytes=512*1024,TransferStallMs=10000,
    TransferTimeoutMs=120000,TransferMaxFetches=3;
constexpr uint64_t LoadReplayHost=0xfffffffffffffffcULL,LoadReplayClient=0xfffffffffffffffbULL;
constexpr uint32_t LoadReplayWindowMs=135000;
enum class ReplayHostPhase { Hello,Ready,Loaded,Active };
struct ServeState { // Host: the exact verified bytes behind its own identity.
    std::vector<uint8_t> bytes;
    uint64_t client=0;
    uint32_t attempt=0,next=0,started=0,sent=0;
    bool streamed=false;
    image_stream::Sender stream;   // the first attempt as datagrams, for a friend that asked for them (net/image_stream.h)
};
// Host keeping its running world: the fresh image is built for one client
// nonce; `identity` is this build plus the image's digest.
struct FreshState {
    uint64_t client=0;
    uint32_t heldAt=0,heldBy=0;    // since when and by what this world is held while a friend waits for its image
    uint32_t requestedAt=0,busySince=0,fadeSince=0,toldAt=0,retryAt=0,generation=0;
    bool requested=false,ready=false;
    lw::Identity identity;
};
constexpr uint32_t FreshBuildTimeoutMs=45000,FreshRetryMs=5000;
// Carried by image: the client's whole wait for the host's image (the host's level load, the image build,
// a full transfer, with slack for a stalled instance).
constexpr uint32_t ImageWaitMs=session_timeouts::kLevelTransitionLoadMs+FreshBuildTimeoutMs+TransferTimeoutMs;
struct ReceiveState { // Client: reassembly, then the staged image.
    image_stream::Receiver stream;
    ct::Assembly assembly;
    uint32_t attempt=0,started=0,lastProgress=0;
    bool staged=false;
};
// A carried level transition ([net] level_transition = carry; net/level_transition_wire.h).
struct TransitionState {
    bool active=false;      // announced/accepted and not yet arrived
    bool cycle=false;       // the current load cycle commits a native level switch, not a CHSV load
    bool peerAccepted=false;// host: the client accepted the announced destination
    bool switchQueued=false;
    const level_manifest::Manifest* target=nullptr;
    char name[tw::NameBytes]{};
    lw::Identity next;      // the destination's identity (CheckpointTransitionIdentityRead)
    uint32_t fromSequence=0,fromGeneration=0,began=0,drained=0,switched=0,nextAnnounce=0;
    // Carried by image ([net] level_transition = image, wire byte 128): after the drain only the host
    // switches (switchQueued, its own native exit), then it keeps its new world and waits for the
    // client like a rejoin host; the client re-arms (new nonce) and loads the host's fresh image.
    bool image=false;
    bool swap=false;                       // by image, but nobody changes level: the host's player is replaced (game/player_swap.h)
    // By image, and the host's step is its own held load of a save (game over). On the wire a swap: the client drains and waits.
    bool reload=false;
    bool awaitingImage=false;              // both: the drained cycle is gone, the image barrier is next
    uint64_t prevHostNonce=0,prevClientNonce=0; // client: the cycle it left (its Abort/Conclude still count)
    // [net] level_together, client: its own switch into the level runs while the host's does. No Prepare is taken before it is over.
    bool together=false;uint32_t togetherFrom=0,togetherAt=0,togetherMs=0;
    // [net] level_transition = state (net/level_state.h): one load. Both switch as with carry, the friend with the host's state; alike
    // afterwards, this cycle's Loaded/Resume end it. Different: `converted`, both go on as with image (StateToImage).
    bool state=false,converted=false,settle=false,diceOver=false,late=false;uint32_t arrivedAt=0;
    bool entered=false;                    // ... it was made: the world of generation togetherFrom+1 is nobody's (LoadChannelArrival)
    uint64_t imageClient=0;                // host: the nonce the drained client asks with; its image is made as soon as the new world stands
    bool retry=false;                      // client: no level change, its admission failed (LoadChannelRetry)
    uint32_t ownAt=0,ownFrom=0;           // ... seen first at, and the generation it leaves (Waiting: OwnLoadComesFirst)
    bool ownLoad=false;                    // ... and its own player loads a save at the moment: that world comes first
    // The change goes on without waiting for the other game any more (ChangeGoesOn): the host's level is loaded whatever becomes of the
    // friend. proven: the copy's retirement was proven already. abandoned: something of it never ended; it goes with the world.
    bool alone=false,proven=false,abandoned=false;
};
// [net] level_state = shadow (net/level_state.h): what one load would have needed, sent, taken over and compared beside the image way,
// which it never holds up for longer than ShadowWaitMs and never decides. Named by the admitted cycle the change leaves.
struct ShadowState {
    bool on=false,sent=false,received=false,applied=false,compared=false,haveHost=false,haveHere=false,alike=false,restores=false;
    uint64_t hostNonce=0,clientNonce=0;uint32_t sequence=0,waitSince=0;
    level_state::Raw host,here;
    // One load for real: every state this game's new world had, and since when it could be judged (StateDecides).
    level_state::Trace trace;uint32_t readAt=0,judgeSince=0,judged=0;
};
// Host, a level change its friend holds up: the answer to the announcement, its Ready, and a friend whose process is silent.
constexpr uint32_t ChangeAcceptMs=10000,ChangeReadyMs=20000,ChangeSilentMs=6000;
constexpr uint32_t StateReadMs=100;        // the friend's new world is read this often until it is decided
constexpr uint32_t StateLateMs=8000;       // both play for so long: the two are compared once more, for the log alone (StateLate)
constexpr uint32_t StateCatchUpMs=4000;    // so long it may take to have had every value the host's world had when it stood
constexpr uint32_t StateWaitMs=5000;       // ... and with [net] level_transition = state: without it the change goes by image, 10 s more
constexpr uint32_t ShadowWaitMs=1500;      // the friend's own switch waits this long for the host's state
enum class OpeningLoad : uint8_t { Unknown,None,Wanted,Loading,Done,Failed };
struct LoadStorage {
    uint64_t wantsDatagrams=0;    // host: the nonce of a friend that takes its image as datagrams
    uint32_t datagramsFailed=0;   // host: transfers in this game that had to go back to the reliable way; from the second on none is tried any more
    LoadChannelSnapshot stats;
    lw::Identity identity;
    LoadPhase phase=LoadPhase::Disabled;
    uint64_t localNonce=0,self=0;
    uint32_t beforeGeneration=0,peerBeforeGeneration=0,peerGeneration=0,started=0,lastPeerAt=0,nextSend=0,nextReady=0;
    bool ownersIdle=false,peerReady=false,localReady=false,committed=false,peerLoaded=false,
        localLoaded=false,processConsumed=false;
    bool poisoned=false;
    // The barrier's loot seed (game/loot_seed.h): the host's choice, adopted by
    // the client from Prepare, armed on both for this load's pool restore.
    uint32_t lootSeed=0;bool lootArmed=false;
    uint64_t lastCatalogSerial=0;uint32_t loads=1;   // loads: what the next catalog reservation spans (TogetherBegin: 2)
    FullPlayerCatalogLoadReservation catalogReservation{};
    bool replayMode=false,replayInsideTick=false,replayInjecting=false,replayOutbound=false;
    ReplayHostPhase replayHostPhase=ReplayHostPhase::Hello;
    uint64_t replayHostNonce=0;
    uint32_t replayStarted=0,replayNextCommit=0;
    std::array<uint8_t,lw::Bytes> replayPacket{};
    bool abortPending=false;
    uint32_t abortUntil=0,abortNext=0;
    std::array<uint8_t,lw::Bytes> abortPacket{};
    ServeState serve;
    ReceiveState receive;
    unsigned slot=1; // this cycle's checkpoint file, pinned when it arms
    // The cycle's source is not the slot file (a [net] checkpoint = MSSVnn
    // mission save, or a twin captured file): its own bytes are staged as the
    // transferred image and served to this endpoint's slot read too, so both
    // endpoints run the same CHSV01 slot load (game/checkpoint_slot.h).
    bool selfServe=false,selfStaged=false;
    // Host keeps its world (load_wire HostStays): fresh image, no host load.
    FreshState fresh;
    lw::Identity fileIdentity; // host: build + its CHSV file, before any fresh image
    bool hostStays=false,hostBootstrapped=false;
    // [net] arrival_spread (load_wire Spread): a barrier where both load whose client stands beside
    // the host. Client: when its world was ready without a point yet (bounded wait), and given up.
    bool spread=false,spreadGaveUp=false,spreadWaiting=false;uint32_t spreadWaitSince=0;
    uint32_t worldWaitSince=0,worldWaitToldAt=0; // host with a generation whose world is not (yet) ready
    uint32_t suspendedAt=0,suspendGeneration=0,suspendReportAt=0;
    bool carryRefused=false;uint32_t carryWaitSince=0;   // the copy's catalogs do not come along into this load (CarriedCatalogsReady)
    uint32_t askedAt=0;                                  // host: the newest Hello of a friend that wants in
    bool lostWhileLoading=false;                         // client: the host gave the attempt up while this game was loading its image
    bool coverAgain=false;                               // client: one tick without the cover, so that it can begin again
    // The host's own load of a save (Suspended): 0 none, 1 its request waits for the copy to go, 2 it runs.
    unsigned ownLoad=0;uint32_t ownLoadAt=0;
    bool peerDied=false; // the admitted peer's copy died (Session: LoadChannelNotePeerDeath)
    bool localDied=false; // this process's own player died (Session: LoadChannelNoteLocalDeath)
    checkpoint_state::SaveCounter saves; // native saves/loads while Playing
    joinable::ComeBacks comeBacks;       // client: LoadChannelComeBack
    TransitionState transition;
    ShadowState shadow;
    real_level::Watch world;uint32_t worldSentAt=0;        // whether both games are in the same level (real_level.h)
    bool hostElsewhere=false;                              // client, one load: the host's game came out in another level
    // The client's own level exit asked of the host; on the host `nonce`/`serial` name the last request taken (a
    // client that started again counts from 1 under a new nonce).
    struct { char name[tw::NameBytes]{}; uint64_t nonce=0; uint32_t exit=0,serial=0,next=0; bool active=false,swap=false; } exitRequest;
    // A host whose session save is a mission's opening (net/opening_policy.h) loads it alone; the friend joins that world.
    // openingAsked: the client nonce that asked meanwhile; for that friend this host waits as at a level's start (load_wait.h).
    bool openingForItems=false;     // it is loaded alone for the friend's things, not for its films
    OpeningLoad openingLoad=OpeningLoad::Unknown;uint32_t openingFrom=0,openingAt=0;uint64_t openingAsked=0;
};
LoadStorage loadStorage;
int twinStateFault=0;   // LoadChannelTwinOneLoad, once
// The opening of the world this process is in; it outlives the load cycles (a friend that left and comes back). Per generation.
opening::Policy openingPolicy;
// First attempt to arm a load cycle in this process: the bounded wait for the
// native save catalog ([net] checkpoint_slot=auto) runs from here.
uint32_t firstArmAttemptAt=0;bool armAttempted=false;
// A configured source the host cannot use: the refusal it re-arms with (logged once).
const char* sourceRefusal=nullptr;
void FinishLoadReplay(const char* reason,bool complete=false);
uint64_t LoadNonce(){LARGE_INTEGER n;QueryPerformanceCounter(&n);static uint64_t serial=0;
    return (uint64_t(n.QuadPart)^(uint64_t(GetCurrentProcessId())<<32)^(++serial<<16))|1;}
bool IsHost(){return loadStorage.self&&loadStorage.self==loadStorage.stats.host;}
void HexDigest(const lw::Digest& d,char (&out)[65]){
    static const char digits[]="0123456789abcdef";
    if(!ct::NonZero(d)){out[0]=0;return;}
    for(size_t i=0;i<d.size();++i){out[2*i]=digits[d[i]>>4];out[2*i+1]=digits[d[i]&15];}
    out[64]=0;
}
bool SendLoad(lw::Kind kind){
    auto& x=loadStorage;auto& s=x.stats;if(!s.peer)return false;
    lw::Message m;m.kind=kind;m.identity=x.identity;m.generation=CharacterSpawnGeneration();
    m.clientNonce=IsHost()?s.clientNonce:x.localNonce;
    if(kind!=lw::Kind::Hello){m.hostNonce=s.hostNonce;m.sequence=s.sequence;m.lootSeed=x.lootSeed;m.flags=x.hostStays?lw::HostStays:0;}
    // A host keeping its world tells the joining client where to stand (game/join_arrival.h): the
    // newest point it chose beside itself, in every Prepare/Commit/Resume (the client takes the
    // newest one when its native load is done).
    // [net] arrival_spread: a barrier where both load says so (Spread) and carries the point once the host's
    // own load is done and it chose one.
    if(IsHost()&&x.spread&&!x.hostStays&&lw::HostBarrierFrame(kind))m.flags|=lw::Spread;
    if(IsHost()&&(x.hostStays||x.spread)&&lw::HostBarrierFrame(kind)&&
       JoinArrivalHostPoint(m.arrival)){m.flags|=lw::JoinArrival;++s.arrivalsSent;}
    uint8_t bytes[lw::MaxBytes];const unsigned size=lw::Size(m);
    if(!lw::Encode(m,bytes,sizeof(bytes)))return false;
    if(x.replayMode){
        // Only transport is synthetic. Never fall through to Steam, including
        // stop/abort paths outside LocalTick. Native load/readback stay below.
        if(!x.replayInsideTick||s.peer!=LoadReplayHost||x.replayOutbound||size!=lw::Bytes)return false;
        std::memcpy(x.replayPacket.data(),bytes,lw::Bytes);x.replayOutbound=true;
    }else{
        const bool final=lw::Terminal(kind);
        if(final){
            // Keep the exact admitted message if the transport cannot enqueue
            // it yet. Never recapture generation or extend its fixed deadline.
            // (Abort and Conclude never carry an arrival: lw::Bytes long.)
            std::memcpy(x.abortPacket.data(),bytes,lw::Bytes);x.abortPending=true;
            x.abortUntil=GetTickCount()+5000;x.abortNext=GetTickCount()+100;
        }
        if(!SteamTransport::Get().Send(s.peer,bytes,size,P2PSend::Reliable))return false;
        if(final)x.abortPending=false;
    }
    ++s.sent;return true;
}
bool SendTransfer(const ct::Frame& f){
    auto& x=loadStorage;if(x.replayMode||!x.stats.peer)return false;
    const auto bytes=ct::Encode(f);if(bytes.empty())return false;
    if(!SteamTransport::Get().Send(x.stats.peer,bytes.data(),uint32_t(bytes.size()),P2PSend::Reliable))return false;
    ++x.stats.sent;return true;
}
// Any failure or reset revokes the transferred image's identity and native
// read substitution and frees both sides' buffers. Counters stay as evidence.
void ReleaseTransfer(const char* reason){
    auto& x=loadStorage;x.serve={};x.receive={};CheckpointTransferRelease(reason);
}
bool HostCanSuspend(const char* reason);
void SuspendPeer(const char* reason,bool notify);
void StateToImage(const char* why);
void (*stoppingNote)(uint64_t,const char*)=nullptr;   // tells the peer why, ahead of the Abort (feature_recovery.h Stopping)
bool AskAgain(const char* reason);
bool ChangeGoesOn(const char* reason,bool notify);
bool DrainComesBack(const char* reason);
void FailLoad(const char* reason,bool notify=true,lw::Kind notice=lw::Kind::Abort){
    auto& x=loadStorage;if(x.phase==LoadPhase::Failed||x.phase==LoadPhase::Suspended)return;
    // This host is loading a mission's beginning by itself: what a friend does meanwhile, leaving included, is no reason to stop it.
    if(notice==lw::Kind::Abort&&x.phase==LoadPhase::Waiting&&x.openingLoad==OpeningLoad::Loading&&!x.stats.clientNonce){
        ++x.stats.rejected;x.stats.freshState=reason;return;}
    if(notice==lw::Kind::Abort&&AskAgain(reason))return;
    if(notice==lw::Kind::Abort&&ChangeGoesOn(reason,notify))return;
    if(notice==lw::Kind::Abort&&(LoadChannelComeBack(reason)||DrainComesBack(reason)))return;
    // The friend is gone while the host's level loads ([net] level_transition = state): this game goes on into it and serves whoever comes.
    if(notice==lw::Kind::Abort&&!x.replayMode&&IsHost()&&x.phase==LoadPhase::Loading&&x.transition.cycle&&x.transition.state&&x.stats.loadRequested&&!x.localLoaded&&
       x.stats.enabled&&!std::strstr(reason,"native_load_timeout")&&!std::strstr(reason,"switch_failed")){StateToImage(reason);return;}
    if(notify&&stoppingNote&&!x.replayMode&&x.stats.peer)stoppingNote(x.stats.peer,reason);
    // A host that keeps its world loses only the peer (rejoin). A deliberate
    // end (Conclude), its own load or a changed world still end the session.
    if(notice==lw::Kind::Abort&&HostCanSuspend(reason)){
        // Nothing admitted yet (a wrong build, a stale frame): refuse that peer only.
        if(x.phase==LoadPhase::Waiting&&!x.stats.clientNonce){++x.stats.rejected;x.stats.freshState=reason;return;}
        SuspendPeer(reason,notify);return;}
    if(notify&&x.stats.hostNonce&&x.stats.clientNonce)SendLoad(notice);
    // Serving until the client presents the host identity; receiving or
    // staged until WorldReady proved the native read.
    if(x.serve.client||x.receive.assembly.active||x.receive.staged){
        x.stats.transferState="aborted";
        AIMP_WARN("checkpoint transfer: %s ended by %s after %u/%u chunks; transferred image released",
            x.stats.transferRole,reason,x.stats.transferChunksDone,x.stats.transferChunks);
    }
    ReleaseTransfer(reason);
    if(x.fresh.requested)FreshCheckpointCancel();
    if(x.lootArmed){LootSeedCancel(reason);x.lootArmed=false;}
    x.poisoned=true;FullPlayerCatalogLifetimeCancelLoad(x.catalogReservation);
    restored_scripts::joining=false;x.phase=LoadPhase::Failed;x.stats.gameplayReady=false;x.stats.restartRequired=true;x.stats.state=reason;x.stats.transitionImageWait=false;
    if(x.stats.concluded)AIMP_WARN("multiplayer load: %s; the session ended on purpose (no automatic relaunch)",reason);
    else AIMP_WARN("multiplayer load: %s; coordinated process restart required (no host migration/rejoin/save merging)",reason);
}
// --- Host keeps playing when its peer fails (rejoin) -------------------------
bool HostHasWorld();
bool HostCanSuspend(const char* reason){
    const auto& x=loadStorage;const auto& s=x.stats;
    if(x.replayMode||!s.enabled||!IsHost()||s.concluded||!HostHasWorld())return false;
    // The mod never ends or restarts the host's game for what happens in it: not for another
    // player Character, nor for a level its own player loaded. Where the copy went with the old world the host plays on alone
    // (Suspended). Its first load still belongs to both (Loading): there is no world to keep yet.
    const auto generation=CharacterSpawnGeneration();
    switch(x.phase){
    case LoadPhase::Waiting:case LoadPhase::Preparing:break;
    case LoadPhase::Loading:if(!x.hostStays&&!x.localLoaded)return false;break;
    case LoadPhase::Resuming:case LoadPhase::Playing:break;
    // Its player is being replaced inside its own world (game/player_swap.h): that goes on without the partner.
    // So does its own load of a save after a game over: in the old world or in the loaded one it goes on.
    case LoadPhase::Draining:if(!x.transition.reload&&(!x.transition.swap||generation!=x.transition.fromGeneration))return false;break;
    default:return false;
    }
    if(reason&&std::strstr(reason,"checkpoint_changed_during_native_load"))return false;
    // A client's death ends the session on both, as in 0.9.6, unless the
    // experimental [net] death_rejoin retires the dead copy instead.
    if(!Config::Get().deathRejoin&&x.peerDied)return false;
    // The host's own player died (possibly with the copy): never a rejoin.
    if(x.localDied||FullPlayerLocalDeathSeen())return false;
    // A copy that died hiding keeps private hiding graphs until its body is gone:
    // private_hiding_graph.cpp waits for the owner's release (AwaitingOwnerRelease)
    // and hands over nodes another native holder keeps, so it can be suspended too.
    return true;
}
void SuspendPeer(const char* reason,bool notify){
    auto& x=loadStorage;auto& s=x.stats;
    if(notify&&s.hostNonce&&s.clientNonce&&s.peer)SendLoad(lw::Kind::Abort);
    if(x.serve.client||x.receive.assembly.active)s.transferState="aborted";
    ReleaseTransfer(reason);
    if(x.fresh.requested)FreshCheckpointCancel();
    x.fresh={};x.serve={};
    if(x.lootArmed){LootSeedCancel(reason);x.lootArmed=false;}
    FullPlayerCatalogLifetimeCancelLoad(x.catalogReservation);
    s.transitioning=s.transitionSwap=s.transitionReload=false;
    x.phase=LoadPhase::Suspended;s.gameplayReady=false;s.restartRequired=false;s.suspended=true;
    s.state="peer_suspended_retiring_copy";s.suspendReason=reason;++s.suspensions;
    x.suspendedAt=GetTickCount();x.suspendReportAt=0;s.needsLoad=false;x.ownLoad=0;s.suspendBlocker="";s.suspendedMs=0;x.suspendGeneration=CharacterSpawnGeneration();
    AIMP_WARN("multiplayer load: %s; the host keeps its world (generation %u) and retires only the peer's copy; "
        "the barrier re-arms for a rejoin (suspension %u)",reason,CharacterSpawnGeneration(),s.suspensions);
}
// The old copy is retired and nothing native is held: wait for a (new) client.
bool PrepareCatalogLoad();bool CommitCatalogLoad();void FollowLoadedLevel();
void RearmAfterSuspension(){
    auto& x=loadStorage;auto& s=x.stats;
    x.phase=LoadPhase::Waiting;s.suspended=false;s.needsLoad=false;s.state="waiting_for_matching_peer";++s.rearms;
    restored_scripts::joining=false;s.hostNonce=s.clientNonce=0;s.sequence=0;s.hostStays=false;s.gameplayReady=false;s.loadRequested=false;
    s.catalogReserved=s.catalogCommitted=s.catalogReady=false;s.lootSeed=0;s.lootSeedArmed=s.lootSeedApplied=false;
    s.joinImage="file";s.freshState="idle";
    x.hostStays=x.hostBootstrapped=x.spread=false;x.peerReady=x.localReady=x.committed=x.peerLoaded=x.localLoaded=false;
    x.peerBeforeGeneration=x.peerGeneration=0;x.beforeGeneration=CharacterSpawnGeneration();
    x.lootSeed=0;x.lootArmed=false;x.catalogReservation={};x.fresh={};x.serve={};x.receive={};
    x.worldWaitSince=0;x.abortPending=false;x.nextSend=0;x.lastPeerAt=GetTickCount();x.peerDied=false;x.localDied=false;
    // A carried level transition is over (its arrival was admitted): the rejoin barrier is an
    // ordinary host-stays cycle, whose identity is build + fresh image, not the destination level's.
    // (An image carry whose client failed before it loaded the image ends the same way: the next
    // client joins the new level as any rejoin.)
    x.transition={};s.transitionImageWait=s.transitionSwap=s.transitionReload=false;
    if(lw::HasCheckpoint(x.fileIdentity))x.identity=x.fileIdentity;
    AIMP_INFO("multiplayer load: the peer's copy is retired after %u ms; host re-armed for a rejoin (re-arm %u, generation %u)",
        s.suspendedMs,s.rearms,CharacterSpawnGeneration());
}
bool IdentityStillMatches(){
    // A transition cycle's identity is the destination level's, not a checkpoint's.
    if(const auto& t=loadStorage.transition;t.cycle){lw::Identity current;
        return t.target&&!std::strcmp(CheckpointTransitionIdentityRead(*t.target,current),"verified")&&current==loadStorage.identity;}
    // A host keeping its world announces build + fresh image: the build part (of its active level,
    // the live world's) must still be this process's. Its CHSV file is not what it serves and is
    // never read here: it may name another level (a carried transition) and reading it would make
    // that level active under the running world.
    if(loadStorage.hostStays&&IsHost()){lw::Identity current;
        return !std::strcmp(CheckpointBuildIdentityRead(current),"verified")&&lw::SameBuild(current,loadStorage.identity);}
    lw::Identity current;return !std::strcmp(CheckpointIdentityRead(current),"verified")&&current==loadStorage.identity;}
bool CanBeginLoadCycle(){
    const auto& x=loadStorage;if(x.poisoned||x.stats.restartRequired)return false;
    if(!x.processConsumed)return true;
    const auto retired=FullPlayerRetirementRead();
    // No copy was ever built in this world (an attempt that ended before it): nothing to prove; its catalogs just do not come along.
    // One that was built and retired here is proven as before.
    if(x.transition.active&&(!retired.consumedSerial||retired.receipt.owner.generation!=CharacterSpawnGeneration())&&FullPlayerCopyNone())return true;
    return retired.ready&&!retired.active&&!retired.failed&&retired.consumedSerial==retired.receipt.serial&&
        retired.consumedSerial>x.lastCatalogSerial&&retired.receipt.owner.generation==CharacterSpawnGeneration()&&
        FullPlayerEquipmentReuseReady();
}
// The next copy takes over the last one's private catalogs across a load, if they can be proven (Prepare, Commit, Finish). Nothing depends
// on that: without them the new world begins as in a process that never had a copy (FullPlayerCopyStartOver, Session::TickPartnerRest).
// It used to end the session, or to wait for the proof without a limit.
constexpr uint32_t CarryWaitMs=10000;
void GoWithoutCatalogs(const char* why){
    auto& x=loadStorage;auto& s=x.stats;
    FullPlayerCatalogLifetimeCancelLoad(x.catalogReservation);x.catalogReservation={};s.catalogReserved=s.catalogCommitted=s.catalogReady=false;x.carryRefused=true;
    AIMP_WARN("multiplayer load: the copy's catalogs do not come along (%s: %s); the next copy gets its own",why,FullPlayerCatalogLifetimeRead().preparationReason);
}
bool CarriedCatalogsReady(uint32_t generation,uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;
    if(!s.catalogCommitted||s.catalogReady){x.carryWaitSince=0;return true;}
    const bool here=generation==x.catalogReservation.nextGeneration;
    if(here&&FullPlayerCatalogLifetimeFinishLoad(x.catalogReservation)){s.catalogReady=true;x.carryWaitSince=0;return true;}
    if(!x.carryWaitSince)x.carryWaitSince=now?now:1;
    s.state="waiting_native_cross_load_catalog_readback";
    if(here&&uint32_t(now-x.carryWaitSince)<CarryWaitMs)return false;
    const char* refused=FullPlayerCopyStartOver(here?"its catalogs could not be proven in the new world":"another world than the one its catalogs were reserved for");
    if(*refused)return false;
    x.carryWaitSince=0;LoadChannelCopyStartedOver();return true;
}
bool PrepareCatalogLoad(){
    auto& x=loadStorage;auto& s=x.stats;
    if(s.catalogReserved)return true;
    x.carryRefused=false;
    const auto retired=FullPlayerRetirementRead();
    if(!retired.consumedSerial)return !x.processConsumed;
    uintptr_t own=0,shared=0;
    if(!retired.ready||retired.active||retired.failed||retired.consumedSerial!=retired.receipt.serial||
       retired.receipt.owner.generation!=x.beforeGeneration||x.beforeGeneration==UINT32_MAX||
       !FullPlayerEquipmentRetiredCatalog(retired.consumedSerial,own,shared))return false;
    FullPlayerCatalogLoadReservation key{retired.consumedSerial,s.host,s.hostNonce,s.clientNonce,s.sequence,
        x.beforeGeneration,x.beforeGeneration+x.loads,own,shared};
    if(!FullPlayerCatalogLifetimePrepareLoad(key))return false;
    x.catalogReservation=key;s.catalogReserved=true;s.catalogRetirementSerial=key.retiredSerial;return true;
}
bool CommitCatalogLoad(){auto& x=loadStorage;
    if(x.carryRefused)return true;
    if(!x.stats.catalogReserved)return !x.processConsumed&&!FullPlayerRetirementRead().consumedSerial;
    if(x.stats.catalogCommitted)return true;
    if(!FullPlayerCatalogLifetimeCommitLoad(x.catalogReservation))return false;
    x.stats.catalogCommitted=true;return true;
}
// Suspended, and the host's own player loads a save: once the copy is gone its catalogs are reserved for the next world as before
// a level switch (ImageSwitchBegin), the load runs, and the host re-arms in the world it brings. True: nothing else to do now.
bool OwnLoadTick(uint32_t now,bool ownersIdle,bool restartRequired){
    auto& x=loadStorage;auto& s=x.stats;uint32_t heldMs=0;
    if(x.ownLoad<2&&!level_transition_native::OwnLoadWaits(heldMs)){x.ownLoad=0;return false;}
    if(x.ownLoad<2){
        x.ownLoad=1;s.state="own_load_waits_for_the_copy";
        const auto checkpoint=CheckpointRead();
        const bool quiet=!restartRequired&&ownersIdle&&!x.abortPending&&checkpoint.valid&&checkpoint.catalogReady&&!checkpoint.busy&&!checkpoint.pending;
        // From the suspension: a reload's drain that did not end may have held the load for longer than that already.
        const bool title=level_transition_native::OwnLoadTitle(),gone=quiet&&!s.needsLoad;
        if(!quiet&&!s.needsLoad&&(heldMs<(title?friend_out::kCopyMs:OwnLoadWaitMs)||uint32_t(now-x.suspendedAt)<OwnLoadWaitMs))return true;
        // With the copy in it a world is not left for the menu: the next load would stand still for good.
        if(title&&!gone&&level_transition_native::OwnLoadTitleStays(*s.suspendBlocker?s.suspendBlocker:"the partner's copy never goes")){x.ownLoad=0;s.titleRefusedAt=now?now:1;return false;}
        if(title){   // no world follows, so nothing is reserved for one and nothing is waited for; the host re-arms once the copy is gone
            if(!gone)AIMP_WARN("multiplayer load: the way to the title does not wait any longer (%u ms, %s)",heldMs,*s.suspendBlocker?s.suspendBlocker:"the copy never goes");
            level_transition_native::OwnLoadGo(gone?"the partner's copy is gone":"without the partner's copy");x.ownLoad=0;return false;}
        if(quiet&&!s.needsLoad){
            x.beforeGeneration=CharacterSpawnGeneration();
            s.catalogReserved=s.catalogCommitted=s.catalogReady=false;x.catalogReservation={};
            if(!PrepareCatalogLoad()||!CommitCatalogLoad())GoWithoutCatalogs("the host's own load");
        }else AIMP_WARN("multiplayer load: the host's own load does not wait any longer (%u ms, %s)",heldMs,*s.suspendBlocker?s.suspendBlocker:"the copy never goes");
        const bool carried=quiet&&!s.needsLoad;   // the copy is gone, whatever becomes of its catalogs
        const bool started=level_transition_native::OwnLoadGo(carried?"the partner's copy is gone":"without the partner's copy");
        if(!started)AIMP_WARN("multiplayer load: the save manager did not start the host's own load");
        x.processConsumed=true;++s.nativeLoadCount;if(s.catalogCommitted)x.lastCatalogSerial=x.catalogReservation.retiredSerial;
        x.ownLoad=carried?2:0;x.ownLoadAt=now;s.state="own_load_running";return carried;
    }
    const auto generation=CharacterSpawnGeneration();
    if(generation==x.suspendGeneration){   // reading the save; one that never comes leaves the world that stands
        if(uint32_t(now-x.ownLoadAt)<session_timeouts::kLevelTransitionLoadMs)return true;
        AIMP_WARN("multiplayer load: the host's own load brought no new world");x.ownLoad=0;return false;}
    if(!generation||generation==UINT32_MAX||!CheckpointWorldReady(generation))return true;
    if(!CarriedCatalogsReady(generation,now))return true;
    if(!ownersIdle||restartRequired)return true;
    AIMP_INFO("multiplayer load: the host's own load is done after %u ms (generation %u); the partner can join it here",now-x.ownLoadAt,generation);
    FollowLoadedLevel();
    x.suspendGeneration=generation;x.ownLoad=0;x.saves={};RearmAfterSuspension();return true;
}
void ClearLoadCycle(bool completed,bool forceFatal=false){
    auto& x=loadStorage;FullPlayerCatalogLifetimeCancelLoad(x.catalogReservation);
    if(x.fresh.requested)FreshCheckpointCancel();
    CheckpointTransferRelease("load_cycle_cleared");
    if(x.lootArmed)LootSeedCancel("load_cycle_cleared");
    const bool consumed=x.processConsumed;
    const bool poisoned=x.poisoned||x.stats.restartRequired||forceFatal||((x.committed||x.stats.catalogCommitted)&&!completed);
    const auto calls=x.stats.nativeLoadCount;const auto serial=x.lastCatalogSerial;
    const bool concluded=x.stats.concluded;const char* concludeReason=x.stats.concludeReason;
    x={};x.processConsumed=consumed;x.poisoned=poisoned;x.lastCatalogSerial=serial;
    x.stats.nativeLoadCount=calls;x.stats.catalogRetirementSerial=serial;x.stats.restartRequired=poisoned;
    x.stats.concluded=concluded;x.stats.concludeReason=concludeReason;
    x.stats.state=poisoned?"process_restart_required":consumed?"waiting_exact_native_retirement_for_reload":"disabled";
}
void BeginPrepare(){
    auto& x=loadStorage;x.phase=LoadPhase::Preparing;x.stats.state="waiting_for_ready_barrier";x.stats.playedTogether=x.lostWhileLoading=false;
    x.beforeGeneration=CharacterSpawnGeneration();x.started=GetTickCount();x.nextSend=x.nextReady=x.started;
    // [net] arrival_spread: a barrier where both load (the first admission, a carried transition) places
    // the client beside the host as a joining client is (load_wire Spread). The host decides; a client
    // took the Prepare's flag before this.
    if(IsHost())x.spread=!x.hostStays&&!x.replayMode&&Config::Get().arrivalSpread&&!(x.transition.cycle&&x.transition.state);
    x.stats.spread=x.spread;x.spreadGaveUp=x.spreadWaiting=false;x.spreadWaitSince=0;
}
// Client of a Spread barrier, its world ready: the host chooses a point only after its own load, so a
// faster client waits for it (bounded by SpreadPointWaitMs, then it keeps the checkpoint's spawn point);
// with a point, the join placement (settle, one fixed-point native teleport) holds Loaded as a joining
// client's does.
constexpr uint32_t SpreadPointWaitMs=45000;
bool SpreadArrivalReady(uint32_t generation,uint32_t now){
    auto& x=loadStorage;
    if(JoinArrivalClientHasPoint())return JoinArrivalClientReady(generation);
    if(x.spreadGaveUp)return true;
    if(!x.spreadWaiting){x.spreadWaiting=true;x.spreadWaitSince=now;
        AIMP_INFO("multiplayer load: generation %u loaded; waiting up to %u ms for the host's arrival point beside it ([net] arrival_spread)",
            generation,SpreadPointWaitMs);}
    if(uint32_t(now-x.spreadWaitSince)<SpreadPointWaitMs)return false;
    x.spreadGaveUp=true;
    AIMP_WARN("multiplayer load: no arrival point from the host within %u ms; this player keeps the checkpoint's spawn point",SpreadPointWaitMs);
    return true;
}
void SendPhase(){
    auto& x=loadStorage;
    switch(x.phase){
    case LoadPhase::Waiting:if(!IsHost())SendLoad(lw::Kind::Hello);break;
    case LoadPhase::Preparing:
        if(IsHost())SendLoad(lw::Kind::Prepare);
        else SendLoad(x.localReady?lw::Kind::Ready:lw::Kind::Hello);break;
    case LoadPhase::Loading:
        if(IsHost())SendLoad(lw::Kind::Commit);
        else if(x.localLoaded)SendLoad(lw::Kind::Loaded);break;
    case LoadPhase::Resuming:if(IsHost())SendLoad(lw::Kind::Resume);break;
    case LoadPhase::Playing:SendLoad(IsHost()?lw::Kind::Resume:lw::Kind::Active);break;
    default:break;
    }
}
// --- Carried level transition ([net] level_transition = carry) -------------
// Host: Playing -> (held SwitchLevel) Announce -> Draining. Client: Playing -> Announce -> Accept ->
// Draining. Each endpoint leaves Draining once its own copy, channels and native owners retired
// (CanBeginLoadCycle) and, on the host, the client accepted: the next cycle (sequence+1, the
// destination's identity, a fresh loot seed) runs the ordinary barrier, whose Commit activates the
// destination's manifest and switches level natively (Loading). Arrival is the ordinary Loaded ->
// Resume -> Active, after which Session admits both players again in the new level.
bool SendTransition(tw::Kind kind){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(x.replayMode||!s.peer||!t.target)return false;
    tw::Message m;m.kind=kind;m.hostNonce=s.hostNonce;m.clientNonce=s.clientNonce;m.sequence=t.fromSequence;
    m.generation=CharacterSpawnGeneration();m.archive=t.target->canonical;m.image=t.image;m.state=t.state;m.swap=t.swap||t.reload;m.reload=t.reload;
    if(!tw::SetName(m,t.name))return false;
    uint8_t bytes[tw::Bytes];if(!tw::Encode(m,bytes,sizeof(bytes)))return false;
    if(!SteamTransport::Get().Send(s.peer,bytes,sizeof(bytes),P2PSend::Reliable))return false;
    ++s.sent;if(kind==tw::Kind::Announce)++s.transitionAnnounces;return true;
}
// Refuse is sent without adopting anything: the name and digest echo the announcement.
void SendTransitionRefuse(const tw::Message& announced){
    auto& s=loadStorage.stats;if(!s.peer)return;
    tw::Message m=announced;m.kind=tw::Kind::Refuse;m.generation=CharacterSpawnGeneration();
    uint8_t bytes[tw::Bytes];
    if(tw::Encode(m,bytes,sizeof(bytes))&&SteamTransport::Get().Send(s.peer,bytes,sizeof(bytes),P2PSend::Reliable))++s.sent;
}
// --- The shadow run ([net] level_state) --------------------------------------------------------------------------------------
void ShadowBegin(){
    auto& x=loadStorage;auto& s=x.stats;auto& y=x.shadow;const auto& t=x.transition;
    y={};s.shadowState="off";s.shadowTable=s.shadowPool=s.shadowPeople=0;
    level_transition_native::StateForget();   // no order of an earlier change may meet the next switch
    if(!t.state&&(!t.image||t.swap||t.reload||x.replayMode||!Config::Get().levelTogether||!level_transition_native::StateShadow()))return;
    y.on=true;y.hostNonce=s.hostNonce;y.clientNonce=s.clientNonce;y.sequence=t.fromSequence;s.shadowState="waiting_for_the_switch";
}
void ShadowSend(level_state::Message& m){
    auto& x=loadStorage;const auto& y=x.shadow;m.hostNonce=y.hostNonce;m.clientNonce=y.clientNonce;m.sequence=y.sequence;
    const auto bytes=level_state::Encode(m);
    if(bytes.empty()||!SteamTransport::Get().Send(x.stats.peer,bytes.data(),uint32_t(bytes.size()),P2PSend::Reliable)){
        AIMP_WARN("level state: %u bytes could not be sent",unsigned(bytes.size()));return;}
    ++x.stats.sent;
    AIMP_INFO("level state: %s sent, %u bytes",m.kind==level_state::Kind::Frozen?"what the next level takes over":"what this game has after its load",unsigned(bytes.size()));
}
// Host, from its switch until its new level stands: the state its game thread wrote goes out in the next tick.
void ShadowHostTick(){
    auto& x=loadStorage;auto& y=x.shadow;if(!y.on||y.sent)return;
    level_state::Message m;if(!level_transition_native::StateTake(m.frozen))return;
    y.sent=true;x.stats.shadowState="sent";ShadowSend(m);
}
void ShadowHostArrived(){
    auto& x=loadStorage;auto& y=x.shadow;if(!y.on)return;
    if(!y.sent)AIMP_WARN("level state: not written at the switch (%s)",level_transition_native::StateResult());
    // Unreadable: sent empty all the same, the friend must not wait for it; it then differs.
    level_state::Message m;m.kind=level_state::Kind::Raw;if(!level_transition_native::StateRead(m.raw))m.raw=level_state::Raw{};
    ShadowSend(m);
    y.on=false;level_transition_native::StateForget();
}
void ShadowCompare(){
    auto& x=loadStorage;auto& s=x.stats;auto& y=x.shadow;
    if(!y.on||!y.haveHost||!y.haveHere||y.compared)return;
    y.compared=true;const auto report=level_state::Compare(y.host,y.here);
    const auto count=[](const level_state::PartResult& p){return p.missing+p.extra+p.differ;};
    s.shadowTable=count(report.parts[level_state::Table]);s.shadowPeople=count(report.roster);
    s.shadowPool=count(report.parts[level_state::Bag])+count(report.parts[level_state::Items])+count(report.parts[level_state::Collected]);
    s.shadowState=!y.applied?"compared_without_the_hosts_state":report.OneLoad()&&!y.restores?"same":"different";++s.shadowCompares;
    AIMP_INFO("level state: SHADOW RUN of '%s'%s:",x.transition.name,y.applied?"":" (the host's state was NOT taken over: only what both have by themselves)");
    for(const auto& line:level_state::Lines(report))AIMP_INFO("level state:   %s",line.c_str());
    y.host={};y.here={};
}
// Friend, drained: whether its own switch may go now. The host's state is taken over in the same frame.
bool ShadowMayGo(uint32_t now){
    auto& x=loadStorage;auto& y=x.shadow;if(!y.on||y.received)return true;
    if(!y.waitSince)y.waitSince=now?now:1;
    const uint32_t most=x.transition.state?StateWaitMs:ShadowWaitMs;if(uint32_t(now-y.waitSince)<most)return false;
    AIMP_WARN("level state: nothing from the host within %u ms; this game goes on without it",most);return true;
}
// Friend: its own first load is over, its world is still running.
void ShadowClientArrived(){
    auto& x=loadStorage;auto& y=x.shadow;if(!y.on)return;
    const char* result=level_transition_native::StateResult();y.applied=y.received&&!std::strncmp(result,"applied",7);
    if(y.received&&!y.applied)AIMP_WARN("level state: the host's was not taken over: %s",result);
    level_transition_native::StateForget();
    y.haveHere=level_transition_native::StateRead(y.here);ShadowCompare();
}
void StateToImage(const char* why);
// --- The level each game is really in (real_level.h) -------------------------------------------------------------------------------
// At every arrival, and every second while both play. The plan is no proof: a game can restore another level than the one it was sent to.
bool twinWorldApart=false;      // twin-one-load:apart: this side's word names another level, until this session is left
uint32_t WorldId(){const auto* m=level_transition_native::WorldLevel();return m?real_level::Id(m->level):0;}
real_level::Word WorldHere(){return {WorldId(),real_level::Id(active_level::Manifest().level)};}
// This game's world is known and is not the level of the change under way.
bool WorldElsewhere(){
    const auto& t=loadStorage.transition;const auto* m=level_transition_native::WorldLevel();
    return m&&t.target&&m!=t.target;}
// Host, its own load over: the level it came out in is the one it keeps, serves and plays.
void AdoptWorld(){
    auto& x=loadStorage;auto& t=x.transition;const auto* planned=t.target;char name[64];const level_manifest::Manifest* target=nullptr;lw::Identity next;
    if(!WorldElsewhere())return;
    if(!level_transition_native::FollowWorld(name,target,next)){AIMP_WARN("multiplayer load: this game went to %s and is in another level that cannot be shared; a friend waits until it is left",planned->level);return;}
    ++x.stats.worldsElsewhere;
    AIMP_WARN("multiplayer load: this game went to %s and came out in %s: that is the level it keeps and serves the friend an image of",planned->level,target->level);
    t.target=target;t.next=next;strcpy_s(t.name,name);strncpy_s(x.stats.transitionLevel,name,_TRUNCATE);x.stats.transitionTarget=target->level;}
void WorldTick(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;
    if(x.replayMode||x.phase!=LoadPhase::Playing||!s.gameplayReady||x.transition.active||!s.peer||!s.hostNonce||!s.clientNonce){x.worldSentAt=0;x.world.NewCycle();if(x.phase!=LoadPhase::Playing)twinWorldApart=false;return;}
    if(x.worldSentAt&&uint32_t(now-x.worldSentAt)<real_level::EveryMs)return;
    x.worldSentAt=now?now:1;const auto here=WorldHere();s.worldHere=here.world;if(!here.world)return;
    level_state::Message m;m.kind=level_state::Kind::World;m.hostNonce=s.hostNonce;m.clientNonce=s.clientNonce;m.sequence=s.sequence;
    m.world=here.world;m.active=here.active;m.generation=s.generation;if(twinWorldApart)m.world=m.active=real_level::Id("a level nobody is in");const auto bytes=level_state::Encode(m);
    if(!bytes.empty()&&SteamTransport::Get().Send(s.peer,bytes.data(),uint32_t(bytes.size()),P2PSend::Reliable))++s.sent;
}
void WorldHeard(const level_state::Message& m){
    auto& x=loadStorage;auto& s=x.stats;const auto now=GetTickCount();const auto here=WorldHere();s.worldPeer=m.world;
    if(IsHost()||!x.world.Heard({m.world,m.active},here,now))return;      // the friend decides; the host serves whoever asks
    if(!x.world.Repair(now)){static uint32_t said=0;if(!said||uint32_t(now-said)>60000){said=now;
        AIMP_WARN("multiplayer load: the two games still name different levels (host %08X/%08X, here %08X/%08X) after %u repairs; left alone",m.world,m.active,here.world,here.active,x.world.repairs);}return;}
    AIMP_WARN("multiplayer load: the two games are in different levels (the host's world %08X, its tables %08X; this world %08X, its tables %08X): asking for the host's image",m.world,m.active,here.world,here.active);
    if(LoadChannelRetry("the_two_games_are_in_different_levels"))++s.worldRepairs;
    else AIMP_WARN("multiplayer load: the host cannot be asked now (attempt %u of %u)",s.retries,joinable::kAttempts);
}
// Both have played in the new level for a while: what still differs, for the log and the tests alone. By now the doors have come over their
// own channel and the host's dice with its beats.
void StateLate(uint32_t now){
    auto& x=loadStorage;auto& t=x.transition;
    if(!IsHost()||!t.cycle||!t.state||t.late||!t.arrivedAt||x.phase!=LoadPhase::Playing||uint32_t(now-t.arrivedAt)<StateLateMs)return;
    t.late=true;level_state::Message m;m.kind=level_state::Kind::Raw;if(level_transition_native::StateRead(m.raw))ShadowSend(m);
}
void StateLateCompare(const level_state::Raw& host){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;level_state::Raw here;if(t.late||!level_transition_native::StateRead(here))return;
    t.late=true;const auto r=level_state::Compare(host,here);s.lateDiffers=0;
    for(const auto& d:r.table)if(!level_state::NeverTheSame(d.entity)){++s.lateDiffers;
        if(s.lateDiffers<=20)AIMP_INFO("level state: after %u s of play in '%s': %08X:%08X host %08X%s here %08X%s %s",StateLateMs/1000,t.name,d.entity,d.parent,d.host,d.atHost?"":" (none)",
            d.here,d.atHere?"":" (none)",level_state::VariableOf(d.entity));}
    for(unsigned i=1;i<5;++i)if(!r.parts[i].Same()){++s.lateDiffers;AIMP_INFO("level state: after %u s of play in '%s': the %s differs (host %u, here %u)",StateLateMs/1000,t.name,
        level_state::PartName(i),r.parts[i].host,r.parts[i].here);}
    ++s.lateCompares;
    AIMP_INFO("level state: after %u s of play in '%s': %u differences, NPCs host %u here %u",StateLateMs/1000,t.name,s.lateDiffers,r.roster.host,r.roster.here);
}
bool ReceiveLevelState(uint64_t sender,const uint8_t* bytes,unsigned size){
    auto& x=loadStorage;auto& s=x.stats;auto& y=x.shadow;level_state::Message m;
    if(sender&&sender==s.peer&&size==44&&level_state::Decode(bytes,size,m)&&m.kind==level_state::Kind::World){
        if(m.hostNonce!=s.hostNonce||m.clientNonce!=s.clientNonce||m.sequence!=s.sequence||x.phase!=LoadPhase::Playing||x.transition.active){++s.rejected;return true;}
        ++s.received;x.lastPeerAt=GetTickCount();WorldHeard(m);return true;}
    if(IsHost()){   // the friend's world came out different (or it had no state): this game keeps its own and serves an image of it
        const auto& t=x.transition;
        if(!sender||sender!=s.peer||!level_state::Decode(bytes,size,m)||m.kind!=level_state::Kind::Verdict||m.hostNonce!=s.hostNonce||m.clientNonce!=s.clientNonce||
           !t.cycle||!t.state||m.sequence!=t.fromSequence||x.phase!=LoadPhase::Loading||!s.loadRequested){++s.rejected;return true;}
        ++s.received;x.lastPeerAt=GetTickCount();StateToImage("the friend's world is not this one");return true;}
    if(IsHost()||!y.on||!sender||sender!=s.peer||x.phase==LoadPhase::Failed||!level_state::Decode(bytes,size,m)||
       m.hostNonce!=y.hostNonce||m.clientNonce!=y.clientNonce||m.sequence!=y.sequence){++s.rejected;return true;}
    ++s.received;x.lastPeerAt=GetTickCount();
    if(m.kind==level_state::Kind::Verdict){const auto& t=x.transition;     // the host's own game is somewhere else; this one finishes its load first (StateDecides)
        if(t.cycle&&t.state&&x.phase==LoadPhase::Loading&&s.loadRequested)x.hostElsewhere=true;return true;}
    if(m.kind==level_state::Kind::Raw&&x.transition.state&&x.phase==LoadPhase::Playing){StateLateCompare(m.raw);return true;}
    if(m.kind==level_state::Kind::Frozen&&twinStateFault==2){twinStateFault=0;return true;}
    if(m.kind==level_state::Kind::Raw){if(!y.haveHost){if(twinStateFault==1&&x.transition.state&&!m.raw.table.empty()){twinStateFault=0;
        for(auto& r:m.raw.table)if(!level_state::NeverTheSame(r.entity)&&!level_state::ComesLater(level_state::VariableOf(r.entity))){r.value^=0x5A5A0000;break;}}
        y.host=std::move(m.raw);y.haveHost=true;if(!x.transition.state)ShadowCompare();}return true;}
    if(y.received||(x.transition.state?s.loadRequested:x.phase!=LoadPhase::Draining)){AIMP_INFO("level state: the host's came too late for this game's own switch");return true;}
    if(x.transition.state)y.trace.Table(m.frozen.table);     // what it starts from
    y.received=true;y.restores=m.frozen.missionSave[0]||m.frozen.missionSave[1];s.shadowState="received";AIMP_INFO("level state: the host's is here (%u bytes, %u variables)",size,unsigned(m.frozen.table.size()));
    level_transition_native::StateApply(std::move(m.frozen));return true;
}
void EnterDraining(const char* why){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    ShadowBegin();
    x.phase=LoadPhase::Draining;s.gameplayReady=false;s.transitioning=true;s.transitionCycle=false;
    s.state="level_transition_draining";s.transitionState="draining";
    t.began=GetTickCount();t.drained=t.switched=0;t.switchQueued=false;s.grabHolds=false;
    s.transitionFromSequence=t.fromSequence;s.transitionFromGeneration=t.fromGeneration=CharacterSpawnGeneration();
    strncpy_s(s.transitionLevel,t.name,_TRUNCATE);s.transitionTarget=t.target?t.target->level:"";
    s.transitionDrainMs=s.transitionSwitchMs=s.transitionTotalMs=0;
    s.transitionMode=t.reload?"reload":t.swap?"swap":t.image?"image":t.state?"state":"carry";s.transitionImageWait=false;s.transitionSwap=t.swap&&!t.reload;s.transitionReload=t.reload;
    if(t.retry){s.transitionMode="retry";s.transitionSwap=false;
        AIMP_WARN("multiplayer load: not admitted (%s): attempt %u of %u is over; this game keeps running, clears up (load %u, generation %u) and asks the host again",
            why,s.retries,joinable::kAttempts,t.fromSequence,t.fromGeneration);}
    else
    if(t.reload)AIMP_WARN("multiplayer load: game over (%s): draining load %u generation %u in '%s'; the copy and every channel retire, the host "
        "loads its last save, and the client loads a fresh image of that world",why,t.fromSequence,t.fromGeneration,t.name);
    else
    if(t.swap)AIMP_WARN("multiplayer load: the level replaces the player (%s): draining load %u generation %u in '%s'; the copy and every channel retire, "
        "the host's player is replaced, and the client loads a fresh image of the host's world",why,t.fromSequence,t.fromGeneration,t.name);
    else
    if(t.image)AIMP_WARN("multiplayer load: level transition to '%s' (%s) %s, carried by image: draining load %u generation %u; the copy and "
        "every channel retire, then only the host switches and the client loads a fresh image of the host's new world",
        t.name,s.transitionTarget,why,t.fromSequence,t.fromGeneration);
    else AIMP_WARN("multiplayer load: level transition to '%s' (%s) %s%s: draining load %u generation %u; the copy and every channel retire, "
        "then both endpoints switch level together (load %u)",t.name,s.transitionTarget,why,t.state?", one load":"",t.fromSequence,t.fromGeneration,t.fromSequence+1);
}
// Both: the drained endpoint opens the next cycle with the destination's identity.
void StartTransitionCycle(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    t.cycle=true;t.drained=now;s.transitionDrainMs=now-t.began;
    s.sequence=t.fromSequence+1;x.identity=t.next;
    x.lootSeed=s.lootSeed=loot_seed::Choose(s.hostNonce,s.clientNonce,s.sequence);
    x.peerReady=x.localReady=x.committed=x.peerLoaded=x.localLoaded=false;x.peerGeneration=0;
    s.loadRequested=s.catalogReserved=s.catalogCommitted=s.catalogReady=false;s.lootSeedArmed=s.lootSeedApplied=false;
    x.catalogReservation={};x.saves={};
    // This cycle begins in a world that an image may have brought: nobody keeps its world now, and the level's own start is a real one.
    x.hostStays=s.hostStays=x.hostBootstrapped=x.spread=false;x.fresh={};x.serve={};x.receive={};s.joinImage="file";restored_scripts::joining=false;
    // The friend's may become two loads (its world comes out different, the host's image follows): KeepFirst shortens it to one.
    if(t.state&&!IsHost()){x.loads=2;JoinArrivalReset();}
    x.hostElsewhere=false;
    s.transitioning=false;s.transitionCycle=true;s.transitionState="preparing";
    BeginPrepare();
    AIMP_INFO("multiplayer load: level transition: drained in %u ms; load %u prepares the switch to '%s' (identity = level %s + canonical archive)",
        s.transitionDrainMs,s.sequence,t.name,s.transitionTarget);
}
void TransitionArrived(){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(!t.cycle||!t.active)return;
    t.active=false;t.arrivedAt=GetTickCount();++s.transitions;if(t.state)++s.oneLoads;s.transitionState="carried";s.transitionTotalMs=GetTickCount()-t.began;
    // The CHSV file no longer describes this endpoint's world: the destination level's identity
    // replaces it, so a host re-armed for a rejoin never offers (or loads) the file of the level it
    // left; a joining client gets the fresh image of the live level instead.
    x.fileIdentity=x.identity;
    AIMP_WARN("multiplayer load: level transition carried: both endpoints are in '%s' (%s), load %u generation %u, %u ms after the hold "
        "(drain %u ms, switch %u ms); admission follows",t.name,s.transitionTarget,s.sequence,s.generation,s.transitionTotalMs,
        s.transitionDrainMs,s.transitionSwitchMs);
}
// --- One load ([net] level_transition = state) ----------------------------------------------------------------------------------
// The cycle is the carry's. This is its way out: the friend's world came out different, or the host's state never reached it, or the
// friend is lost while the host's level loads. Both leave the cycle for the image way, from the level they are in (or still load).
// Draining once more for a tick, so that Session retires the bootstrap this cycle armed.
void StateDiffersHere(const char* why){
    auto& x=loadStorage;const auto& t=x.transition;
    level_state::Message m;m.kind=level_state::Kind::Verdict;m.hostNonce=x.stats.hostNonce;m.clientNonce=x.stats.clientNonce;m.sequence=t.fromSequence;
    const auto bytes=level_state::Encode(m);
    if(bytes.empty()||!SteamTransport::Get().Send(x.stats.peer,bytes.data(),uint32_t(bytes.size()),P2PSend::Reliable))AIMP_WARN("level state: the verdict could not be sent");else ++x.stats.sent;
    StateToImage(why);
}
// A change of level, not one of clothes, a save's load or another attempt: both leave this world, and nothing in it has to be kept.
bool LevelChange(){const auto& t=loadStorage.transition;return t.active&&!t.swap&&!t.reload&&!t.retry;}
// ... whose own switch this game has not asked its engine for yet.
bool BeforeOwnSwitch(){const auto& x=loadStorage;const auto& t=x.transition;
    return !t.switchQueued&&(x.phase==LoadPhase::Draining||(t.cycle&&(x.phase==LoadPhase::Preparing||(x.phase==LoadPhase::Loading&&!x.stats.loadRequested))));}
// Friend: no change of level, and yet the host's image replaces this world. What is left of the partner's copy here goes with it.
bool ImageReplacesWorld(){const auto& t=loadStorage.transition;return !IsHost()&&t.image&&(t.swap||t.reload||t.retry);}
bool LeavesCopyHere(){return loadStorage.transition.abandoned&&ImageReplacesWorld();}
// A level change never ends with one of the two. The host's exit has been taken: its picture is faded out, its player held,
// and the level's script does not ask twice. Until 0.10.20 a friend lost here took the held exit with it and the host stood in the dark for
// good. So the host goes into its level by itself and serves an image of it, as with [net] level_transition = image,
// to whoever asks then; a friend that is told so (Abort) or cannot go on together enters the level by itself and waits for that image.
bool ChangeGoesOn(const char* reason,bool notify){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;const auto now=GetTickCount();
    if(x.replayMode||!s.enabled||s.concluded||!LevelChange()||!reason)return false;
    const auto is=[&](const char* part){return std::strstr(reason,part)!=nullptr;};
    // This game's own switch does not work, or its world is not the one the change began in: no way on from here.
    for(const char* own:{"switch_failed","manifest_activation","native_load_timeout","level_transition_name","level_exit_hook","already_queued","uncoordinated","generation_changed",
        "checkpoint_changed","twin_checkpoint"})if(is(own))return false;
    const auto generation=CharacterSpawnGeneration();
    if(IsHost()){
        if(!HostHasWorld())return false;
        if(x.phase==LoadPhase::Draining&&t.image&&t.switchQueued){if(!t.alone)AIMP_WARN("multiplayer load: %s; this game's level goes on loading, the friend joins in it",reason);t.alone=true;return true;}
        if(!BeforeOwnSwitch()||generation!=t.fromGeneration)return false;
        if(t.alone){t.began=now;return true;}
        if(notify&&!t.image)SendLoad(lw::Kind::Abort);     // by image the friend waits for this level's image already
        t.alone=t.peerAccepted=true;
    }else{
        bool passing=false;for(const char* r:{"peer_aborted","level_transition_drain","ready_barrier_timeout","native_contexts_require","native_owners_not_quiescent"})passing=passing||is(r);
        if(!passing||!BeforeOwnSwitch())return false;
        if(t.image){t.began=now;return true;}              // it goes by image anyway: the host's Abort says nothing new
        if(notify)SendLoad(lw::Kind::Abort);
    }
    t.proven=t.proven||x.phase!=LoadPhase::Draining;t.settle=t.settle||x.phase!=LoadPhase::Draining;
    if(x.lootArmed){LootSeedCancel(reason);x.lootArmed=false;}
    FullPlayerCatalogLifetimeCancelLoad(x.catalogReservation);x.catalogReservation={};s.catalogReserved=s.catalogCommitted=s.catalogReady=false;
    t.state=t.cycle=false;t.image=t.converted=true;t.began=now;t.fromGeneration=x.beforeGeneration=generation;x.loads=1;x.shadow.on=false;level_transition_native::StateForget();
    x.phase=LoadPhase::Draining;s.gameplayReady=false;s.transitioning=true;s.transitionCycle=false;s.transitionMode="image";
    s.transitionState=IsHost()?"going_alone":"going_by_image";s.state="level_transition_draining";++s.aloneChanges;
    AIMP_WARN("multiplayer load: level transition to '%s': %s; %s",t.name,reason,IsHost()?"this game goes there by itself, the friend joins in the new level":
        "this game goes there by itself and waits for the host's image");
    return true;
}
void StateToImage(const char* why){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;const auto now=GetTickCount();
    AIMP_WARN("multiplayer load: one load is not enough for '%s' (%s): %s",t.name,why,IsHost()?"this game keeps its world and serves the friend an image of it":
        "the host's image follows into this level");
    t.state=false;t.cycle=false;t.active=true;t.image=t.converted=t.settle=t.proven=true;t.began=now;t.fromGeneration=CharacterSpawnGeneration();
    t.switchQueued=IsHost();if(IsHost())t.peerAccepted=true;    // the friend's own switch is over or never happens: DrainTick decides that anew
    x.phase=LoadPhase::Draining;s.gameplayReady=false;s.transitioning=true;s.transitionCycle=false;s.transitionMode="image";s.transitionState="state_differs";
    s.state="level_transition_draining";++s.oneLoadFallbacks;x.shadow.on=false;
}
// Friend, its level loaded: where it stands. Both came out on the level's own arrival point, one inside the other; the friend picks a place
// beside that point on its own floor (the host's rule for a joining friend, game/join_arrival.h) and goes there.
constexpr uint32_t StatePointWaitMs=3000;
bool StateWantsPoint(){
    const auto& x=loadStorage;const auto& t=x.transition;const auto generation=CharacterSpawnGeneration();
    return !x.replayMode&&!IsHost()&&t.cycle&&t.state&&x.phase==LoadPhase::Loading&&x.stats.loadRequested&&!x.localLoaded&&generation&&
        generation==x.beforeGeneration+1&&!JoinArrivalClientHasPoint();
}
bool StateArrivalReady(uint32_t generation,uint32_t now){
    auto& x=loadStorage;
    if(twin::ArrivalConfigured())return twin::ArrivalReady(generation);
    if(!Config::Get().arrivalSpread)return true;
    if(!JoinArrivalClientHasPoint()){
        float point[3];
        if(JoinArrivalHostPoint(point))JoinArrivalClientOffer(point);
        else{
            if(!x.spreadWaitSince)x.spreadWaitSince=now?now:1;
            if(uint32_t(now-x.spreadWaitSince)<StatePointWaitMs)return false;
            if(!x.spreadGaveUp){x.spreadGaveUp=true;AIMP_WARN("multiplayer load: no place beside the arrival point found; this player keeps the level's own");}
            return true;}
    }
    return JoinArrivalClientReady(generation,true);
}
// Friend, in its new level: true once it may stay. False: not known yet, or it goes on by image (the phase says so).
void StateReads(uint32_t now){
    auto& y=loadStorage.shadow;if(!y.received||y.alike||(y.readAt&&uint32_t(now-y.readAt)<StateReadMs))return;
    y.readAt=now?now:1;level_state::Raw here;if(level_transition_native::StateRead(here)){y.trace.Add(std::move(here));y.haveHere=true;}
}
bool StateDecides(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& y=x.shadow;
    if(x.hostElsewhere){x.hostElsewhere=false;StateToImage("the host's game came out in another level");return false;}
    if(WorldElsewhere()){++s.worldsElsewhere;StateDiffersHere("this game came out in another level");return false;}
    if(!y.applied){const char* result=level_transition_native::StateResult();y.applied=y.received&&!std::strncmp(result,"applied",7);
        if(!y.applied){AIMP_WARN("level state: the host's was not taken over: %s",result);StateDiffersHere("the host's state was not taken over");return false;}}
    if(!y.alike){
        if(!y.haveHost||!y.haveHere)return false;      // the host's level still loads
        if(!y.judgeSince)y.judgeSince=now?now:1;
        if(y.compared&&y.judged==y.readAt)return false;
        y.judged=y.readAt;const auto report=y.trace.Judge(y.host);const uint32_t took=now-y.judgeSince;y.compared=true;
        if(!report.OneLoad()&&took<StateCatchUpMs)return false;
        y.alike=report.OneLoad();++s.shadowCompares;s.shadowState=y.alike?"same":"different";s.shadowTable=s.shadowPool=0;
        for(unsigned i=0;i<5;++i){const auto& p=report.parts[i];const uint32_t n=i==level_state::Table?p.missing+p.extra+p.differ-report.clocks:report.passed[i]?0u:p.missing+p.extra+p.differ;
            (i<=level_state::Campaign?s.shadowTable:s.shadowPool)+=n;}
        s.shadowPeople=report.roster.missing+report.roster.extra;
        AIMP_INFO("level state: COMPARED, the only load of '%s', %u ms after both stood, %u readings:",x.transition.name,took,y.trace.snapshots);
        for(const auto& line:level_state::Lines(report))AIMP_INFO("level state:   %s",line.c_str());
        y.host={};y.trace={};
        if(!y.alike){StateDiffersHere("the two worlds differ");return false;}
    }
    if(x.stats.catalogCommitted&&!x.stats.catalogReady&&x.catalogReservation.nextGeneration==x.catalogReservation.oldGeneration+2&&
       FullPlayerCatalogLifetimeKeepFirst(x.catalogReservation))x.catalogReservation.nextGeneration=x.catalogReservation.oldGeneration+1;
    return true;
}
// --- Carried by image ([net] level_transition = image) -----------------------
// The drain is the carry's. Then only the host switches: its own exit, natively and alone (the copy's
// catalog carried across that load exactly as at a carried switch, so the next copy can be built in
// generation+1; no loot seed: the client receives the host's rolled world in the image). Once the new
// world is ready the host keeps it and waits for the client as a rejoin host does (Waiting, HostStays,
// fresh image, JoinArrival). The client re-arms with a new nonce instead of switching: it adopts the
// fresh image (HandleOffer verifies the level's archive here) and loads it, so mission number,
// objectives, doors and pickups are the host's, and it stands beside the host.
void ImageSwitchBegin(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    // The exit archetype's own BeforeSwitchToAmbient save may still be in flight (bounded by the drain).
    const auto checkpoint=CheckpointRead();
    if(!checkpoint.valid||!checkpoint.catalogReady||checkpoint.busy||checkpoint.pending){s.state="level_transition_waiting_for_save_manager";return;}
    x.beforeGeneration=CharacterSpawnGeneration();
    if(t.swap){   // no load: the same world, generation and catalog; the copy is gone, so the script may have its new player
        if(!level_transition_native::SwapReady()){s.state="player_swap_waits_for_private_objects";return;}
        level_transition_native::SwapRun();t.switchQueued=true;t.switched=t.drained=now;s.transitionDrainMs=now-t.began;
        s.state="player_swap_running";s.transitionState="player_swap_running";
        AIMP_INFO("multiplayer load: player swap: drained in %u ms; the host's player is replaced now",s.transitionDrainMs);return;
    }
    s.catalogReserved=s.catalogCommitted=s.catalogReady=false;x.catalogReservation={};
    if(t.reload){   // the level is the save's: FreshTick makes it the active one before it is served
        if(!PrepareCatalogLoad()||!CommitCatalogLoad())GoWithoutCatalogs("game over");
        if(!level_transition_native::OwnLoadGo("game over: the partner's copy is retired")){FailLoad("host_reload_not_started");return;}
        t.switchQueued=true;t.switched=t.drained=now;s.transitionDrainMs=now-t.began;x.processConsumed=true;++s.nativeLoadCount;s.loadRequested=true;
        if(s.catalogCommitted)x.lastCatalogSerial=x.catalogReservation.retiredSerial;
        s.state="host_reload_running";s.transitionState="host_reload_running";
        AIMP_INFO("multiplayer load: game over: drained in %u ms; the host's last save loads now, generation %u -> %u",s.transitionDrainMs,x.beforeGeneration,x.beforeGeneration+1);return;
    }
    if(!PrepareCatalogLoad())GoWithoutCatalogs("level change");
    if(!t.target||!level_transition_native::Activate(*t.target)){FailLoad("level_transition_manifest_activation_refused_restart_required");return;}
    if(!CommitCatalogLoad())GoWithoutCatalogs("level change");
    if(x.shadow.on)level_transition_native::StateCapture();
    const char* queued=level_transition_native::Switch(t.name);
    if(std::strcmp(queued,"switch_queued")){FailLoad(queued);return;}
    t.switchQueued=true;t.switched=t.drained=now;s.transitionDrainMs=now-t.began;
    x.processConsumed=true;++s.nativeLoadCount;s.loadRequested=true;
    if(s.catalogCommitted)x.lastCatalogSerial=x.catalogReservation.retiredSerial;
    s.state="level_transition_host_switching";s.transitionState="switching_alone";
    AIMP_INFO("multiplayer load: level transition by image: drained in %u ms; %s is the active level; the host's own native switch to '%s' "
        "queued alone, generation %u -> %u (the client waits for its image)",s.transitionDrainMs,t.target->level,t.name,x.beforeGeneration,
        x.beforeGeneration+1);
}
// Host, switched alone and its new world ready: keep it, and wait for the client as a rejoin host does.
// Host: its own load (a game over, a save out of the menu) is done. The save names the level, forward or back; everything per level (the
// manifest, the tables, the identity a friend is offered) follows it now and not only when a friend's image is made. A level that is not
// a session level: this player goes on there, a friend that asks is told (BusyElsewhere).
void FollowLoadedLevel(){
    auto& x=loadStorage;auto& t=x.transition;const auto* before=&active_level::Manifest();
    const char* level=level_transition_native::LoadedLevel();
    if(std::strcmp(level,"verified")){AIMP_WARN("multiplayer load: the loaded save's level cannot be shared (%s); this game goes on in it, a friend waits until it is left",level);return;}
    char name[64];const level_manifest::Manifest* target=nullptr;lw::Identity next;
    if(std::strcmp(level_transition_native::Current(name,target,next),"verified"))return;
    if(target!=before)AIMP_WARN("multiplayer load: the loaded save leads from %s to %s; that is the level a friend joins now",before->level,target->level);
    if(t.reload||t.awaitingImage||t.active){t.target=target;t.next=next;strcpy_s(t.name,name);strncpy_s(x.stats.transitionLevel,name,_TRUNCATE);x.stats.transitionTarget=target->level;}
    x.fileIdentity=x.identity=next;
}
void ImageRehost(uint32_t now,uint32_t generation){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    // The CHSV file no longer describes this world: the destination's identity replaces it (as after a
    // carry), so the file of the level left behind is never offered or loaded.
    x.fileIdentity=x.identity=t.next;
    x.phase=LoadPhase::Waiting;s.state="waiting_for_matching_peer";s.transitioning=false;s.transitionImageWait=false;
    s.transitionState="awaiting_image_client";s.generation=generation;
    restored_scripts::joining=false;s.hostNonce=s.clientNonce=0;s.sequence=0;s.hostStays=false;s.gameplayReady=false;s.loadRequested=false;
    s.catalogReserved=s.catalogCommitted=s.catalogReady=false;s.lootSeed=0;s.lootSeedArmed=s.lootSeedApplied=false;
    s.joinImage="file";s.freshState="idle";
    x.hostStays=x.hostBootstrapped=x.spread=false;x.peerReady=x.localReady=x.committed=x.peerLoaded=x.localLoaded=false;
    x.peerBeforeGeneration=x.peerGeneration=0;x.beforeGeneration=generation;
    x.lootSeed=0;x.lootArmed=false;x.catalogReservation={};x.fresh={};x.serve={};x.receive={};x.saves={};
    x.worldWaitSince=0;x.abortPending=false;x.nextSend=0;x.lastPeerAt=now;x.peerDied=x.localDied=false;
    t.active=t.alone=t.abandoned=false;t.awaitingImage=true;t.switchQueued=false;if(!t.swap)LoadWaitLevelEntered();
    AIMP_WARN("multiplayer load: level transition by image: the host is in '%s' (%s), generation %u, %u ms after its switch; it keeps this "
        "world and serves the client a fresh image of it",t.name,s.transitionTarget,generation,s.transitionSwitchMs);
}
void ImageSwitchTick(uint32_t now,bool ownersIdle,bool restartRequired){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(uint32_t(now-t.switched)>session_timeouts::kLevelTransitionLoadMs){FailLoad("native_load_timeout_restart_required");return;}
    ShadowHostTick();
    const auto generation=CharacterSpawnGeneration();
    if(t.swap){
        if(generation!=x.beforeGeneration){FailLoad("uncoordinated_local_load_restart_required");return;}
        if(!level_transition_native::SwapSettled()||!CheckpointWorldReady(generation))return;
        if(!ownersIdle||restartRequired){s.state="level_transition_waiting_for_native_owners";return;}
        s.transitionSwitchMs=now-t.switched;ImageRehost(now,generation);return;
    }
    if(generation==x.beforeGeneration&&t.reload)return;   // reading the save, loading its level
    if(generation==x.beforeGeneration){
        // The queued switch runs in the next frame trigger phase; a refusal there ends the session.
        const char* state=level_transition_native::SwitchState();
        if(!std::strncmp(state,"failed",6)){s.transitionState=state;FailLoad("level_transition_native_switch_failed_restart_required");}
        return;
    }
    if(!generation||generation==UINT32_MAX||!CheckpointWorldSettled(generation,roster_settle::Rule::Quick))return;
    if(!CarriedCatalogsReady(generation,now))return;
    // As a suspended host re-arms: nothing native of the old cycle may still be held.
    if(!ownersIdle||restartRequired){s.state="level_transition_waiting_for_native_owners";return;}
    s.transitionSwitchMs=now-t.switched;
    if(t.reload)FollowLoadedLevel();else AdoptWorld();
    ShadowHostArrived();
    ImageRehost(now,generation);
}
// Client, drained: no switch of its own. A new nonce (the next cycle is a new client process to the
// host's rejoin path); the cycle it left is remembered so its Abort or Conclude still ends the wait.
void ImageAwaitHost(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    t.prevHostNonce=s.hostNonce;t.prevClientNonce=s.clientNonce;
    t.active=false;t.awaitingImage=true;t.drained=now;s.transitionDrainMs=now-t.began;
    ReleaseTransfer("level_transition_image_rearm");
    x.phase=LoadPhase::Waiting;s.state="waiting_for_matching_peer";s.transitioning=false;s.transitionImageWait=true;
    s.transitionState="awaiting_image";
    restored_scripts::joining=false;s.hostNonce=s.clientNonce=0;s.sequence=0;s.hostStays=false;s.gameplayReady=false;s.loadRequested=false;
    s.catalogReserved=s.catalogCommitted=s.catalogReady=false;s.lootSeed=0;s.lootSeedArmed=s.lootSeedApplied=false;
    x.localNonce=LoadNonce();x.hostStays=x.spread=false;x.peerReady=x.localReady=x.committed=x.peerLoaded=x.localLoaded=false;
    x.peerBeforeGeneration=x.peerGeneration=0;x.lootSeed=0;x.lootArmed=false;x.catalogReservation={};
    x.selfServe=x.selfStaged=false;x.saves={};x.nextSend=0;x.lastPeerAt=now;
    if(t.retry){x.nextSend=now+joinable::AttemptPauseMs(s.retries);
        AIMP_INFO("multiplayer load: cleared up in %u ms; asking the host again in %u ms (new client nonce %016llx)",s.transitionDrainMs,
            joinable::AttemptPauseMs(s.retries),static_cast<unsigned long long>(x.localNonce));return;}
    AIMP_WARN("multiplayer load: level transition by image: drained in %u ms; this game does not switch by itself, it waits for the host's "
        "image of '%s' (new client nonce %016llx)",s.transitionDrainMs,t.name,static_cast<unsigned long long>(x.localNonce));
}
// Client, drained, [net] level_together: enter the level as the host does, at the same moment. Its world there is nobody's:
// no copy, no channel; the host's image replaces it as soon as both are there. One catalog reservation covers both loads.
// False: not now (the save manager) or not possible; `failed` ends the session as a failed switch does.
bool TogetherBegin(uint32_t now,bool& failed){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;failed=false;
    const auto checkpoint=CheckpointRead();
    if(!checkpoint.valid||!checkpoint.catalogReady||checkpoint.busy||checkpoint.pending){s.state="level_transition_waiting_for_save_manager";return false;}
    if(!ShadowMayGo(now)){s.state="level_transition_waiting_for_the_hosts_state";return false;}
    const auto from=CharacterSpawnGeneration();x.beforeGeneration=from;
    s.catalogReserved=s.catalogCommitted=s.catalogReady=false;x.catalogReservation={};
    x.loads=2;const bool reserved=PrepareCatalogLoad();x.loads=1;failed=true;
    if(!reserved)GoWithoutCatalogs("level change");
    if(!t.target||!level_transition_native::Activate(*t.target)){FailLoad("level_transition_manifest_activation_refused_restart_required");return false;}
    if(!CommitCatalogLoad())GoWithoutCatalogs("level change");
    const char* queued=level_transition_native::Switch(t.name);
    if(std::strcmp(queued,"switch_queued")){FailLoad(queued);return false;}
    x.processConsumed=true;++s.nativeLoadCount;failed=false;
    const auto reservation=x.catalogReservation;const bool held=s.catalogReserved;
    const bool without=x.carryRefused;ImageAwaitHost(now);x.carryRefused=without;
    x.catalogReservation=reservation;s.catalogReserved=s.catalogCommitted=held;
    t.together=t.entered=true;t.togetherFrom=from;t.togetherAt=now;t.togetherMs=0;s.transitionState="loading_together";
    AIMP_INFO("multiplayer load: level transition: this game enters '%s' together with the host, generation %u -> %u; the host's image follows into it",
        t.name,from,from+1);
    return true;
}
// Client, its own load is done and its world came out different: from here on as with level_together, whose first world is thrown away.
void StateAwaitsImage(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;const auto generation=CharacterSpawnGeneration();
    const auto reservation=x.catalogReservation;const bool held=s.catalogReserved,without=x.carryRefused;const auto before=x.beforeGeneration;
    ImageAwaitHost(now);x.carryRefused=without;x.catalogReservation=reservation;s.catalogReserved=s.catalogCommitted=held;
    x.beforeGeneration=generation;t.entered=true;t.together=false;t.togetherFrom=before;t.togetherMs=t.togetherAt=0;s.transitionState="awaiting_image";
}
// Client, waiting for the image: whether its own switch is over. False when that failed.
bool TogetherTick(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;if(!t.together)return true;
    if(uint32_t(now-t.togetherAt)>session_timeouts::kLevelTransitionLoadMs){FailLoad("native_load_timeout_restart_required");return false;}
    const auto generation=CharacterSpawnGeneration();
    if(generation==t.togetherFrom){const char* state=level_transition_native::SwitchState();
        if(!std::strncmp(state,"failed",6)){s.transitionState=state;FailLoad("level_transition_native_switch_failed_restart_required");return false;}
        return true;}
    if(generation!=t.togetherFrom+1){FailLoad("uncoordinated_local_load_restart_required");return false;}
    // Nobody will play here: that the level has loaded and its list of NPCs holds still for a moment is enough (roster_settle.h).
    if(!CheckpointWorldSettled(generation,roster_settle::Rule::Passing))return true;
    const auto checkpoint=CheckpointRead();if(!checkpoint.valid||checkpoint.busy||checkpoint.pending)return true;
    t.together=false;t.togetherMs=now-t.togetherAt;x.beforeGeneration=generation;x.nextSend=0;s.transitionState="awaiting_image";
    ShadowClientArrived();
    AIMP_INFO("multiplayer load: level transition: this game is in '%s' (generation %u) after %u ms; the host's image can load in place",t.name,generation,t.togetherMs);
    return true;
}
// Both: the image barrier reached Playing (host: Active; client: Resume).
void ImageArrived(){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(!t.image||!t.awaitingImage)return;
    if(const auto& here=active_level::Manifest();!t.target||t.target!=&here){   // the image's level counts, not the one that was announced
        _snprintf_s(t.name,sizeof(t.name),_TRUNCATE,"Production\\%s",here.directory);t.target=&here;
        strncpy_s(s.transitionLevel,t.name,_TRUNCATE);s.transitionTarget=here.level;}
    ++s.transitions;++s.imageCarries;s.transitionSwap=s.transitionReload=false;s.transitionState=t.retry?"admitted_again":t.reload?"reloaded":t.swap?"player_swapped":"carried_by_image";s.transitionTotalMs=GetTickCount()-t.began;s.transitionImageWait=false;
    AIMP_WARN("multiplayer load: level transition carried by image: both endpoints are in '%s' (%s), load %u generation %u, %u ms after the "
        "hold (drain %u ms, host switch %u ms); the client runs the host's world",t.name,s.transitionTarget,s.sequence,s.generation,
        s.transitionTotalMs,s.transitionDrainMs,s.transitionSwitchMs);
    t={};
}
// Draining on both endpoints. False when the phase failed.
void DrainTick(uint32_t now,bool ownersIdle,bool restartRequired){
    auto& x=loadStorage;auto& t=x.transition;
    x.stats.drainHold="";
    if(t.settle){t.settle=false;return;}   // Session retires what the cycle of one load had armed (StateToImage)
    if(t.image&&t.switchQueued){ImageSwitchTick(now,ownersIdle,restartRequired);return;}
    // A load of its own that the engine has begun ends first: asking the host meanwhile would find another world in the middle of the barrier.
    if(t.retry&&!t.ownLoad&&!IsHost()&&CharacterSpawnGeneration()==t.fromGeneration)if(const auto checkpoint=CheckpointRead();checkpoint.valid&&checkpoint.LoadInFlight()){t.ownLoad=true;t.began=now;}
    if(t.retry&&t.ownLoad){
        const auto generation=CharacterSpawnGeneration();
        if(generation==t.fromGeneration&&uint32_t(now-t.began)<=session_timeouts::kLevelTransitionLoadMs){x.lastPeerAt=now;x.stats.state="waiting_for_the_own_load";return;}
        t.ownLoad=false;t.began=now;}
    if(uint32_t(now-t.began)>(t.retry?ComeBackDrainMs:session_timeouts::kLevelTransitionDrainMs)){
        FailLoad(IsHost()&&!t.peerAccepted?"level_transition_not_accepted_restart_required":"level_transition_drain_timeout_restart_required");return;}
    // The host repeats its Announce while draining: until the client accepts, and as the keepalive
    // the client answers with Accept (neither endpoint sends barrier messages while draining).
    if(IsHost()&&!t.alone&&int32_t(now-t.nextAnnounce)>=0){t.nextAnnounce=now+RetryMs;SendTransition(tw::Kind::Announce);}
    if(IsHost()&&!t.peerAccepted){x.stats.transitionState="announced";
        if(LevelChange()&&HostHasWorld()&&uint32_t(now-t.began)>ChangeAcceptMs)FailLoad("level_transition_not_accepted_restart_required");
        return;}
    // The copy's native retirement keeps the remote player's restart latch until its receipt is
    // consumed; that is the drain this phase waits for, not a failure.
    // (Converted: the copy's retirement was proven before the cycle of one load began, and no copy was built since.)
    // (Abandoned: what is left of the copy goes with this world, as before the host's own load of a save, OwnLoadTick.)
    if(!t.abandoned&&(!ownersIdle||restartRequired||(!t.proven&&!CanBeginLoadCycle()))){
        if(ownersIdle)x.stats.drainHold=restartRequired?"the_copys_retirement":"the_copys_receipt";
        x.stats.state="level_transition_draining";return;}
    if(const auto generation=CharacterSpawnGeneration();generation!=t.fromGeneration){
        // A friend on its way back loads the host's image into whatever world its own game is in by then (its player loaded a save meanwhile).
        if(!t.retry||IsHost()){FailLoad("level_transition_generation_changed_while_draining_restart_required");return;}
        if(!generation||generation==UINT32_MAX||!CheckpointWorldReady(generation))return;
        t.fromGeneration=generation;return;}
    if(t.image){if(IsHost())ImageSwitchBegin(now);
        else if(bool failed=false;t.converted&&t.fromGeneration!=x.beforeGeneration)StateAwaitsImage(now);
        else if(t.swap||(!Config::Get().levelTogether&&!t.converted))ImageAwaitHost(now);else TogetherBegin(now,failed);
        return;}
    StartTransitionCycle(now);
}
// Client, nothing native has happened in this cycle yet: a new nonce and another Hello are all it takes to ask again. A host that is
// gone, or that runs another build, is not asked again.
bool AskAgain(const char* reason){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(x.replayMode||!s.enabled||!x.self||!s.host||IsHost()||s.concluded||x.committed||s.loadRequested||t.active||t.together||t.cycle||
       (x.phase!=LoadPhase::Waiting&&x.phase!=LoadPhase::Preparing)||s.retries>=joinable::kAttempts)return false;
    bool passing=false;for(const char* r:{"peer_aborted_restart_required","ready_barrier_timeout_restart_required","peer_timeout_restart_required",
        "checkpoint_transfer_timeout_restart_required","checkpoint_transfer_stalled_restart_required","transferred_checkpoint_hash_mismatch_restart_required",
        "level_transition_image_wait_timeout_restart_required"})passing=passing||!std::strcmp(r,reason);
    // A friend that comes back and loads a save of its own on the way (it had died, or picked one in the menu), or loses the lobby there: that attempt is over, no more.
    if(t.retry)for(const char* r:{"uncoordinated_local_load_restart_required","local_identity_or_generation_changed_before_commit","local_identity_changed_before_ready",
        "authority_or_peer_lost_restart_required"})passing=passing||!std::strcmp(r,reason);
    if(!passing)return false;
    const auto now=GetTickCount();++s.retries;s.retryReason=reason;
    ReleaseTransfer(reason);FullPlayerCatalogLifetimeCancelLoad(x.catalogReservation);if(x.lootArmed){LootSeedCancel(reason);x.lootArmed=false;}
    if(!t.awaitingImage&&lw::HasCheckpoint(x.fileIdentity))x.identity=x.fileIdentity;
    x.phase=LoadPhase::Waiting;s.state="waiting_for_matching_peer";restored_scripts::joining=false;
    s.hostNonce=s.clientNonce=0;s.sequence=0;s.hostStays=false;s.gameplayReady=false;
    s.catalogReserved=s.catalogCommitted=s.catalogReady=false;s.lootSeed=0;s.lootSeedArmed=s.lootSeedApplied=false;
    x.localNonce=LoadNonce();x.hostStays=x.spread=false;x.peerReady=x.localReady=x.peerLoaded=x.localLoaded=false;
    x.peerBeforeGeneration=x.peerGeneration=0;x.lootSeed=0;x.catalogReservation={};x.abortPending=false;
    if(t.awaitingImage)t.drained=now;
    x.lastPeerAt=now;x.nextSend=now+joinable::AttemptPauseMs(s.retries);
    AIMP_WARN("multiplayer load: %s; this game asks the host again (attempt %u of %u, new client nonce %016llx)",reason,s.retries,joinable::kAttempts,
        static_cast<unsigned long long>(x.localNonce));
    return true;
}
// Friend that comes back, Waiting: a load of its own that the engine has begun ends first, as in the drain (DrainTick). True: nothing is asked of the host yet.
bool OwnLoadComesFirst(uint32_t now){
    auto& x=loadStorage;auto& t=x.transition;if(!t.retry||IsHost()||x.phase!=LoadPhase::Waiting)return false;
    const auto generation=CharacterSpawnGeneration();const auto checkpoint=CheckpointRead();
    if(!t.ownLoad){if(!checkpoint.valid||!checkpoint.LoadInFlight())return false;
        t.ownLoad=true;t.ownAt=now;t.ownFrom=generation;ReleaseTransfer("own_load_on_the_way_back");
        AIMP_INFO("multiplayer load: this player loads a save of its own; the host is asked again once that world stands");}
    if(uint32_t(now-t.ownAt)<=session_timeouts::kLevelTransitionLoadMs&&(checkpoint.LoadInFlight()||generation==t.ownFrom||!CheckpointWorldReady(generation))){
        x.lastPeerAt=now;x.stats.state="waiting_for_the_own_load";return true;}
    t.ownLoad=false;x.nextSend=now;x.stats.state="waiting_for_matching_peer";if(t.awaitingImage)t.drained=now;return false;
}
void TickExitRequest(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& r=x.exitRequest;
    if(!r.active)return;
    // The host's announce answered it, or the cycle is over. (transition.image outlives a finished transition.)
    if(IsHost()||x.transition.active||x.phase!=LoadPhase::Playing||!s.peer||!s.hostNonce||!s.clientNonce){r.active=false;return;}
    if(int32_t(now-r.next)<0)return;r.next=now+RetryMs;
    tw::Message m;m.kind=tw::Kind::Request;m.hostNonce=s.hostNonce;m.clientNonce=s.clientNonce;m.sequence=s.sequence;
    m.generation=CharacterSpawnGeneration();m.exit=r.exit;m.request=r.serial;m.swap=r.swap;m.world=WorldId();
    uint8_t b[tw::Bytes];
    if(tw::SetName(m,r.name)&&tw::Encode(m,b,sizeof(b)))SteamTransport::Get().Send(s.peer,b,sizeof(b),P2PSend::Reliable);
}
bool ReceiveTransition(uint64_t sender,const uint8_t* bytes,unsigned size){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;tw::Message m;
    if(x.replayMode||!s.enabled||x.phase==LoadPhase::Failed||!sender||sender!=s.peer||!tw::Decode(bytes,size,m)||
       m.hostNonce!=s.hostNonce||m.clientNonce!=s.clientNonce){++s.rejected;++s.transitionRejected;return true;}
    ++s.transitionReceived;
    if(IsHost()){
        if(m.kind==tw::Kind::Request){
            if(m.sequence!=s.sequence){++s.rejected;++s.transitionRejected;return true;}
            x.lastPeerAt=GetTickCount();++s.received;
            if(t.active||x.phase!=LoadPhase::Playing||(m.clientNonce==x.exitRequest.nonce&&m.request==x.exitRequest.serial))
                return true;   // under way, or a repeat
            x.exitRequest.nonce=m.clientNonce;x.exitRequest.serial=m.request;
            if(m.swap){++s.swapRequests;AIMP_WARN("multiplayer load: the friend's level script replaces its player and this host's does not; this host opens the cycle for both");return true;}
            {const auto* wanted=level_registry::FindByNativeName(m.name);
             if(!level_exit::RequestFits(m.world,WorldId(),wanted?real_level::Id(wanted->level):0)){
                AIMP_WARN("multiplayer load: the friend's exit to '%s' was taken in another level (%08X) than this host is in (%08X): dropped",m.name,m.world,WorldId());return true;}}
            std::memcpy(s.transitionRequestLevel,m.name,sizeof(m.name));s.transitionRequestExit=m.exit;++s.transitionRequests;
            AIMP_WARN("multiplayer load: the friend took the level exit to '%s' (exit %08X); this host takes it for both",m.name,m.exit);
            return true;
        }
        if(!t.active||x.phase!=LoadPhase::Draining||m.sequence!=t.fromSequence||!t.target||m.archive!=t.target->canonical||
           std::strcmp(m.name,t.name)){++s.rejected;++s.transitionRejected;return true;}
        x.lastPeerAt=GetTickCount();++s.received;
        if(m.kind==tw::Kind::Refuse){
            if(HostHasWorld()&&BeforeOwnSwitch()&&!t.alone){SendLoad(lw::Kind::Conclude);if(ChangeGoesOn("level_transition_refused_by_peer",false))return true;}
            s.concluded=true;s.concludeReason="level_transition_refused_by_peer";s.transitionState="refused_by_peer";
            AIMP_WARN("multiplayer load: the other game refused the level transition to '%s'; the session ends as a level exit",t.name);
            FailLoad(s.concludeReason,true,lw::Kind::Conclude);return true;
        }
        if(m.kind==tw::Kind::Accept&&!t.peerAccepted){
            t.peerAccepted=true;x.peerBeforeGeneration=m.generation;
            AIMP_INFO("multiplayer load: level transition to '%s' accepted by the client (its generation %u)",t.name,m.generation);
        }
        return true;
    }
    if(m.kind!=tw::Kind::Announce){++s.rejected;++s.transitionRejected;return true;}
    x.lastPeerAt=GetTickCount();++s.received;
    // A repeated Announce of the transition already accepted: answer again (the first Accept may be late).
    if(t.active&&m.sequence==t.fromSequence&&!std::strcmp(m.name,t.name)){
        if(x.phase==LoadPhase::Draining)SendTransition(tw::Kind::Accept);
        return true;
    }
    if(x.phase!=LoadPhase::Playing||m.sequence!=s.sequence){++s.rejected;++s.transitionRejected;return true;}
    const level_manifest::Manifest* target=nullptr;lw::Identity next;
    char own[64];
    const char* verdict=m.swap?level_transition_native::Current(own,target,next):level_transition_native::Target(m.name,target,next);
    if(!std::strcmp(verdict,"verified")&&(!target||target->canonical!=m.archive))verdict="level_transition_destination_archive_differs";
    if(std::strcmp(verdict,"verified")){
        s.transitionState=verdict;strncpy_s(s.transitionLevel,m.name,_TRUNCATE);
        AIMP_WARN("multiplayer load: level transition to '%s' refused here: %s; the host ends the session as a level exit",m.name,verdict);
        SendTransitionRefuse(m);return true;
    }
    // The host decides how (m.image): this endpoint's own [net] level_transition is not asked.
    t={};t.active=true;t.image=m.image;t.state=m.state;t.swap=m.swap;t.reload=m.reload;t.target=target;t.next=next;t.fromSequence=s.sequence;std::memcpy(t.name,m.name,sizeof(t.name));
    x.peerBeforeGeneration=m.generation;
    EnterDraining("announced by the host");
    SendTransition(tw::Kind::Accept);
    return true;
}
// --- Host -> client checkpoint transfer (Waiting phase only) ---------------
void SendOffer(uint64_t clientNonce){
    auto& x=loadStorage;auto& t=x.serve;
    // Hellos queued before our Offer reached the client do not restart a stream.
    if(t.attempt||t.client!=clientNonce||t.bytes.empty())return;
    ct::Frame f;f.kind=ct::Kind::Offer;f.hostNonce=x.localNonce;f.clientNonce=clientNonce;
    f.size=uint32_t(t.bytes.size());f.chunkCount=ct::ChunkCount(f.size);f.identity=x.identity;
    SendTransfer(f);
}
void OfferCheckpoint(uint64_t clientNonce,const lw::Identity& peer){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.serve;
    if(t.client!=clientNonce){
        // Serve exactly the bytes behind the identity this host announces.
        std::vector<uint8_t> bytes;lw::Digest digest{};
        const char* read=CheckpointImageRead(bytes,digest);
        if(std::strcmp(read,"verified")){FailLoad(read);return;}
        if(digest!=x.identity.checkpoint||bytes.size()<ct::MinImageBytes||bytes.size()>ct::MaxImageBytes){
            FailLoad("local_checkpoint_changed_before_transfer");return;}
        t={};t.bytes=std::move(bytes);t.client=clientNonce;t.started=GetTickCount();
        const auto size=uint32_t(t.bytes.size());
        s.transferRole="host";s.transferState="offering_host_checkpoint";s.transferBytes=size;
        s.transferChunks=ct::ChunkCount(size);s.transferChunksDone=s.transferAttempts=s.transferElapsedMs=0;
        s.transferVerified=s.transferNativeServed=false;
        HexDigest(x.identity.checkpoint,s.transferSha256);HexDigest(peer.checkpoint,s.transferLocalSha256);
        AIMP_INFO("checkpoint transfer: peer %llu (client nonce %016llx) has CHSV01 %s; offering host checkpoint %s, %u bytes sha256=%s in %u chunks of %u",
            static_cast<unsigned long long>(s.peer),static_cast<unsigned long long>(clientNonce),
            s.transferLocalSha256[0]?s.transferLocalSha256:"(none supported)",s.checkpointSource[0]?s.checkpointSource:"CHSV01.ais",
            size,s.transferSha256,s.transferChunks,ct::ChunkBytes);
        ShareJoinImage(t.bytes.data(),t.bytes.size(),true);
    }
    SendOffer(clientNonce);
}
void HandleFetch(const ct::Frame& f){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.serve;
    if(!t.client||f.clientNonce!=t.client||f.hostNonce!=x.localNonce||f.identity!=x.identity||f.size!=t.bytes.size()||
       f.attempt<=t.attempt||f.attempt>TransferMaxFetches){++s.rejected;++s.transferRejected;return;}
    ++s.received;t.attempt=f.attempt;t.next=f.index;t.streamed=false;
    s.transferAttempts=f.attempt;s.transferState="streaming_host_checkpoint";
    t.stream={};
    if(f.attempt==1&&!f.index&&x.wantsDatagrams==t.client&&Config::Get().imageDatagrams&&x.datagramsFailed<2){
        std::vector<uint8_t> blob;const auto size=uint32_t(t.bytes.size());
        for(uint32_t i=0;i<f.chunkCount;++i){ct::Frame c;c.kind=ct::Kind::Chunk;c.hostNonce=x.localNonce;c.clientNonce=t.client;c.attempt=t.attempt;c.size=size;
            c.chunkCount=f.chunkCount;c.index=i;c.length=ct::ChunkLength(size,i);c.identity=x.identity;c.payload=t.bytes.data()+size_t(i)*ct::ChunkBytes;
            image_stream::Append(blob,ct::Encode(c));}
        t.stream.Begin(std::move(blob),t.client,uint32_t(lw::Get(x.identity.checkpoint.data(),4)),GetTickCount());}
    AIMP_INFO("checkpoint transfer: peer %llu fetch attempt %u from chunk %u/%u; streaming %u bytes",
        static_cast<unsigned long long>(s.peer),f.attempt,f.index,f.chunkCount,f.size);
}
void StreamReport(uint32_t now){
    const auto& d=loadStorage.serve.stream;if(!d.active||d.dead)return;
    AIMP_INFO("checkpoint transfer: %u KB as %u datagrams to peer %llu in %u ms: %u sent twice, round trip %u ms (best %u, longest %u), up to %u KB/s",
        unsigned(d.blob.size()/1024),unsigned(d.parts.size()),static_cast<unsigned long long>(loadStorage.stats.peer),now-d.began,d.repeats,d.Rtt(),d.best,d.longest,d.topRate/1024);
}
void ServeTick(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.serve;
    if(!t.attempt||t.streamed)return;
    const auto size=uint32_t(t.bytes.size());const auto count=ct::ChunkCount(size);
    if(auto& d=t.stream;d.active){
        d.Step(now,[&](const std::vector<uint8_t>& b){return SteamTransport::Get().Send(s.peer,b.data(),uint32_t(b.size()),P2PSend::Unreliable);});
        s.transferChunksDone=uint32_t(uint64_t(d.arrived)*count/(d.parts.empty()?1:d.parts.size()));
        if(d.dead){++x.datagramsFailed;
            if(d.slow)AIMP_WARN("checkpoint transfer: the datagrams are too slow (%u of %u arrived in %u ms); the reliable way takes over",d.arrived,unsigned(d.parts.size()),now-d.began);
            else AIMP_WARN("checkpoint transfer: no word about the datagrams for %u ms (%u of %u arrived); the reliable way takes over",image_stream::kDeadMs,d.arrived,unsigned(d.parts.size()));
            d={};}
        else{if(d.done){t.streamed=true;t.next=count;s.transferElapsedMs=now-t.started;s.transferState="host_checkpoint_streamed_waiting_for_peer";
                StreamReport(now);d.active=false;}
            return;}
    }
    const auto link=SteamTransport::Get().QuerySessionState(s.peer);
    if(link.valid&&link.bytesQueued>int(TransferBacklogBytes))return;
    for(uint32_t n=0;n<TransferChunksPerTick&&t.next<count;++n){
        ct::Frame f;f.kind=ct::Kind::Chunk;f.hostNonce=x.localNonce;f.clientNonce=t.client;f.attempt=t.attempt;
        f.size=size;f.chunkCount=count;f.index=t.next;f.length=ct::ChunkLength(size,t.next);f.identity=x.identity;
        f.payload=t.bytes.data()+size_t(t.next)*ct::ChunkBytes;
        if(!SendTransfer(f))break; // Retried next tick with the same index.
        ++t.next;++t.sent;
    }
    s.transferChunksDone=t.next;
    if(t.next<count)return;
    t.streamed=true;s.transferElapsedMs=now-t.started;s.transferState="host_checkpoint_streamed_waiting_for_peer";
    AIMP_INFO("checkpoint transfer: streamed %u chunks (%u bytes) to peer %llu, attempt %u, %u chunk frames sent, %u ms since offer",
        count,size,static_cast<unsigned long long>(s.peer),t.attempt,t.sent,s.transferElapsedMs);
}
// --- Host keeping its running world: fresh image (game/fresh_checkpoint.h) --
// A host already playing a level never reloads for a joining client: it
// serializes its live world in memory, serves that image with the ordinary
// transfer, and opens a barrier in which only the client loads.
// Host with a loaded level (generation != 0; the title screen has none).
bool HostHasWorld(){
    if(!IsHost()||Config::Get().joinImage=="file")return false;
    const auto generation=CharacterSpawnGeneration();
    return generation&&generation!=UINT32_MAX;
}
constexpr uint32_t WorldWaitSayMs=3000,HostBusyWaitMs=20000;
constexpr uint32_t FadeWaitMs=1500;   // a level's own fade-in (0.5 to 2 s)
void ForgetFresh(){
    auto& x=loadStorage;
    if(x.fresh.requested)FreshCheckpointCancel();
    if(x.fresh.ready||x.fresh.requested)x.serve={};
    x.fresh={};if(lw::HasCheckpoint(x.fileIdentity))x.identity=x.fileIdentity;
}
void RequestFresh(uint64_t clientNonce,uint32_t now);
bool OpeningLoadHolds();
bool OpeningHolds(uint32_t now);
// Host, back in its own new world after a drain by image: the friend has asked with its new nonce already (once a second, while this
// game loaded). Its image is asked for in the first tick that can, not at its next Hello.
void ImageForTheWaitingClient(uint32_t now){
    auto& x=loadStorage;auto& t=x.transition;
    if(!t.image||!t.awaitingImage||!t.imageClient||x.fresh.requested||x.fresh.ready||x.stats.clientNonce||!HostHasWorld())return;
    if(OpeningLoadHolds()||OpeningHolds(now)||!CheckpointWorldSettled(CharacterSpawnGeneration(),roster_settle::Rule::Quick))return;
    RequestFresh(t.imageClient,now);
}
// Tells a client that asks to join why it waits (load_wire Busy*).
void TellBusy(uint64_t clientNonce,uint32_t why){
    auto& x=loadStorage;lw::Message busy;busy.kind=lw::Kind::Busy;busy.hostNonce=x.localNonce;busy.clientNonce=clientNonce;busy.sequence=why;
    busy.generation=CharacterSpawnGeneration();busy.identity=x.identity;uint8_t b[lw::Bytes];
    if(lw::Encode(busy,b,sizeof(b)))SteamTransport::Get().Send(x.stats.peer,b,lw::Size(busy),P2PSend::Reliable);
}
image_wait::Hold HostHold(){return image_wait::HoldOf(level_transition_native::WorldHalt(),MovieRelayHoldsImage());}
bool OpeningLoadHolds();
// Host: whether this world is still in a mission's opening. Not at a level change, whose friend is in the opening too.
bool OpeningHolds(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;
    // A game over's own load (reload) is the exception: the save it loads may be that opening again, for the host alone.
    if(x.replayMode||x.transition.cycle||(x.transition.awaitingImage&&!x.transition.reload)){s.opening="none";return false;}
    opening::In in;in.now=now;in.generation=CharacterSpawnGeneration();in.world=level_transition_native::OpeningWorld(in.generation,now);
    if(x.transition.reload)in.world.young=false;   // read from a save: its checkpoint is known already
    in.loading=in.generation&&in.generation!=UINT32_MAX&&!CheckpointWorldReady(in.generation);
    in.stands=HostHold()!=image_wait::Hold::None;in.busy=JoinArrivalHostBusy();
    const char* before=openingPolicy.state;const bool holds=openingPolicy.Step(in);s.opening=openingPolicy.state;
    if(std::strcmp(before,s.opening)&&(openingPolicy.pending||openingPolicy.over))AIMP_INFO("multiplayer load: the mission's opening: %s (generation %u)",s.opening,in.generation);
    return holds;
}
// ... and a friend asks to join meanwhile: it is told so on every Hello (one a second).
void TellOpening(uint64_t clientNonce,uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;x.lastPeerAt=now;x.worldWaitSince=0;++s.received;++s.openingHeld;x.openingAsked=clientNonce;
    if(!s.openingAskedAt){s.openingAskedAt=now?now:1;AIMP_INFO("multiplayer load: a friend asks to join %s",x.openingForItems?"while this host loads its save; it waits and is let in as soon as that world stands":"during the mission's opening; it waits and is let in as soon as this player can move");}
    s.freshState="waiting_for_the_missions_opening";
    // A loading level halts the world as the pause menu does: nobody paused anything.
    const auto hold=OpeningLoadHolds()||!std::strcmp(s.opening,"loading")?image_wait::Hold::None:HostHold();
    TellBusy(clientNonce,hold==image_wait::Hold::Film?lw::BusyFilm:hold==image_wait::Hold::Paused?lw::BusyPaused:x.openingForItems&&OpeningLoadHolds()?lw::BusyClearing:lw::BusyOpening);
}
// A host at the title whose session save plays an opening: true while it loads that save alone (OpeningLoadTick). Loaded by both,
// the save gives both the films, and neither can admit the other in a world that stands still. Everything else keeps the old
// barrier: a save that opens nothing, [net] join_image = file, a process that already carries a copy's catalogs.
bool OpeningLoadHolds(){
    auto& x=loadStorage;auto& s=x.stats;
    if(x.replayMode||!IsHost()||x.phase!=LoadPhase::Waiting||x.transition.active||x.transition.awaitingImage)return false;
    if(x.openingLoad==OpeningLoad::Unknown){
        if(Config::Get().joinImage=="file"||CharacterSpawnGeneration()||x.processConsumed||FullPlayerRetirementRead().consumedSerial||
           !lw::HasCheckpoint(x.identity)){x.openingLoad=OpeningLoad::None;return false;}
        std::vector<uint8_t> bytes;lw::Digest digest{};
        const bool read=!std::strcmp(CheckpointImageRead(bytes,digest),"verified")&&digest==x.identity.checkpoint;
        const bool opens=read&&opening::SaveOpens(bytes.data(),unsigned(bytes.size()));
        // A save that knows this friend (game/friend_saves.h): loaded by both, the friend would have the host's things. Its own come with an
        // image of the loaded world.
        x.openingForItems=read&&!opens&&Config::Get().rejoinInventory&&FriendSavesHolds(bytes.data(),bytes.size(),s.peer);
        x.openingLoad=opens||x.openingForItems?OpeningLoad::Wanted:OpeningLoad::None;
        if(x.openingForItems){s.openingLoad="wanted";
            AIMP_INFO("multiplayer load: %s has the friend's own things: this host loads it first and the friend joins its world with them",s.checkpointSource);}
        else if(x.openingLoad==OpeningLoad::Wanted){s.openingLoad="wanted";
            AIMP_INFO("multiplayer load: %s is the beginning of a mission, with its films: this host loads it alone and the friend joins its world after them",s.checkpointSource);}
    }
    return x.openingLoad==OpeningLoad::Wanted||x.openingLoad==OpeningLoad::Loading;
}
// This host is about to load a save that is not in its account's newest slot (a mission's, a kept one): from the first moment its bytes are within the game's
// reach nothing may be written into the campaign any more. False: that cannot be made sure, and the save is not loaded.
bool GuardForeignSave(){
    auto& s=loadStorage.stats;
    if(!save_guard::Blocked()){save_guard::SetBlocked(true);s.sourceSavesBlocked=true;
        AIMP_WARN("multiplayer load: playing %s, not this account's own checkpoint slot: Steam Cloud saves are off for this "
            "game process (your CHSV00/CHSV01 campaign saves stay as they are)",s.checkpointSource);}
    if(save_guard::Install())return true;
    AIMP_ERR("multiplayer load: %s is not loaded: the campaign's saves could not be protected from it",s.checkpointSource);return false;
}
// Host, Waiting. As if its player had picked the save in the menu: no barrier, no bootstrap, no seed. Nothing here ends the session:
// what fails leaves the host where it is, and the old barrier takes over.
void OpeningLoadTick(uint32_t now,bool ownersIdle){
    auto& x=loadStorage;auto& s=x.stats;
    const auto finish=[&](OpeningLoad to,const char* state){x.openingLoad=to;s.openingLoad=state;};
    const auto fail=[&](const char* why){AIMP_WARN("multiplayer load: the mission's opening is not loaded alone: %s",why);
        CheckpointTransferRelease(why);x.selfStaged=false;finish(OpeningLoad::Failed,"failed");};
    const auto generation=CharacterSpawnGeneration();
    if(x.openingLoad==OpeningLoad::Wanted){
        if(generation){finish(OpeningLoad::Done,"own_world");return;}      // its player was faster in the menu
        const auto checkpoint=CheckpointRead();
        if(!ownersIdle||!checkpoint.valid||!checkpoint.catalogReady||checkpoint.busy||checkpoint.pending)return;
        if(x.selfServe){       // a mission save goes through the CHSV01 read, as in the barrier (Loading)
            std::vector<uint8_t> bytes;lw::Digest digest{};
            if(std::strcmp(CheckpointImageRead(bytes,digest),"verified")||digest!=x.identity.checkpoint){fail("configured_checkpoint_changed_before_load");return;}
            if(!GuardForeignSave()){fail("campaign_saves_not_protected");return;}
            if(Config::Get().sessionSaves)save_guard::SessionBegin(bytes.data(),bytes.size());
            const char* staged=CheckpointTransferStage(x.identity,std::move(bytes));
            if(std::strcmp(staged,"staged")){fail(staged);return;}
            x.selfStaged=true;s.sourceState="own_source_staged";
            if(!CheckpointTransferArmLoad(generation,generation+1,x.slot)){fail("native_read_arm_failed");return;}
        }
        const char* result=CheckpointLoadSlot(x.slot);
        if(std::strcmp(result,"native_load_requested")){fail(result);return;}
        x.openingFrom=generation;x.openingAt=now;finish(OpeningLoad::Loading,"loading");
        if(x.selfStaged)s.sourceState="native_load_armed_with_own_source";
        AIMP_INFO("multiplayer load: this host loads %s alone; the friend waits",s.checkpointSource);
        return;
    }
    if(x.openingLoad!=OpeningLoad::Loading)return;
    const bool late=uint32_t(now-x.openingAt)>LoadTimeoutMs;
    if(generation==x.openingFrom){if(late)fail("native_load_timeout");return;}
    if(!CheckpointWorldReady(generation)&&!late)return;
    if(x.selfStaged){
        x.selfStaged=false;
        // The world stands either way and is this host's: a read that was not ours only means another save of its own.
        if(CheckpointTransferLoadFinish(generation)){s.sourceServed=true;s.sourceState="native_world_ready_with_own_source";}
        else{CheckpointTransferRelease("opening_native_read_unproved");s.sourceState="opening_native_read_unproved";
            AIMP_WARN("multiplayer load: the world of generation %u was not read from %s",generation,s.checkpointSource);}
    }
    finish(OpeningLoad::Done,"loaded");
    AIMP_INFO("multiplayer load: %s is loaded (generation %u, %u ms); the friend is let in once its opening is over",s.checkpointSource,generation,now-x.openingAt);
}
void RequestFresh(uint64_t clientNonce,uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& f=x.fresh;
    if(f.client!=clientNonce)ForgetFresh();
    f.client=clientNonce;
    // Mid-film the script waits for an end output only this game's film fires, and no halted world can be serialized: no image
    // until the world runs again, and the friend knows why.
    const auto hold=HostHold();
    if(!f.ready&&hold!=image_wait::Hold::None){
        f.busySince=0;   // held before a film is not held after it
        if(!f.toldAt||uint32_t(now-f.toldAt)>=1000){f.toldAt=now?now:1;TellBusy(clientNonce,hold==image_wait::Hold::Film?lw::BusyFilm:hold==image_wait::Hold::Loading?lw::BusyClearing:lw::BusyPaused);}
        if(!f.requested){const auto mask=level_transition_native::WorldHalt();
            if(!f.heldAt)f.heldAt=now?now:1;
            if(std::strcmp(s.freshState,image_wait::State(hold))||mask!=f.heldBy)AIMP_INFO("checkpoint transfer: the friend's image waits: %s (the world is held by %05X)",image_wait::State(hold),mask);
            f.heldBy=mask;
            s.freshState=image_wait::State(hold);}
        return;}
    if(f.heldAt){AIMP_INFO("checkpoint transfer: the host's world runs again after %u ms (last held by %05X)",now-f.heldAt,f.heldBy);f.heldAt=f.heldBy=0;}
    if(f.ready||f.requested||int32_t(now-f.retryAt)<0)return;
    // The image holds this player as it is now, and the friend's own player is loaded from it: taken while the host worked a door
    // brace, the friend appeared fastened to it. Bounded: a long scene must not keep the friend out.
    // Not at a level change, where both are in the level's own opening.
    if(!x.transition.cycle&&!s.transitionImageWait&&JoinArrivalHostBusy()){
        if(!f.busySince){f.busySince=now?now:1;AIMP_INFO("checkpoint transfer: the host's player is in the middle of something; the friend's image waits for it (%u ms at most)",HostBusyWaitMs);}
        if(uint32_t(now-f.busySince)<HostBusyWaitMs){s.freshState="waiting_for_the_hosts_player_to_be_free";return;}
    }
    // The small lift and the trolley of the last mission: the friend's own would be seconds behind on the way, its body here beside the host's and without a floor, and it
    // fell (twin tow_ride_rejoin: 40 m apart, then 111 m for 20 s). 23 s at most, by the platform's own clock.
    if(!x.transition.cycle&&!s.transitionImageWait&&TogetherPlatformMoves()){
        if(std::strcmp(s.freshState,"waiting_for_the_hosts_platform"))AIMP_INFO("checkpoint transfer: the host rides a platform; the friend's image waits until it has arrived");
        s.freshState="waiting_for_the_hosts_platform";return;}
    // At a level change the image follows the level's start at once: one made while the level still fades in starts a fade on the
    // friend's screen that nothing ends (player_swap_policy.h Blackout, which is the friend's own guard against it).
    if(x.transition.image&&x.transition.awaitingImage&&level_transition_native::ScreenFades()){
        if(!f.fadeSince)f.fadeSince=now?now:1;
        if(uint32_t(now-f.fadeSince)<FadeWaitMs){s.freshState="waiting_for_the_levels_fade_in";return;}
        AIMP_INFO("checkpoint transfer: the level still fades in after %u ms; the friend's image is made all the same",now-f.fadeSince);
    }else if(f.fadeSince){AIMP_INFO("checkpoint transfer: the friend's image waited %u ms for the level's fade-in",now-f.fadeSince);f.fadeSince=0;}
    f.generation=CharacterSpawnGeneration();
    // [net] rejoin_inventory: a friend this host already played with (the same peer: its copy's newest
    // accepted equipment state, game/rejoin_inventory.h) joins again with its own inventory, not the host's.
    // [net] friend_items_with_save: in a world loaded from a save it is what the friend had at that save (game/friend_saves.h), until it has
    // played in it.
    FullPlayerEquipmentState own;FreshCheckpointFromSave condition;auto source=friend_saves::Source::None;
    if(Config::Get().rejoinInventory&&!x.replayMode){
        if(FriendSavesOn()){friend_saves::Friend kept;source=FriendSavesFor(s.peer,kept);own=kept.bag;condition={kept.health,kept.maximum};}
        else if(RejoinInventoryFor(s.peer,own))source=friend_saves::Source::Newest;
    }
    const bool friendInventory=source!=friend_saves::Source::None,fromSave=source==friend_saves::Source::Save;
    if(!FreshCheckpointRequest(f.generation,clientNonce,friendInventory?&own:nullptr,fromSave?&condition:nullptr)){
        f.retryAt=now+FreshRetryMs;++s.freshFailures;s.freshState="fresh_checkpoint_unavailable";return;}
    f.requested=true;f.requestedAt=now;s.freshState="serializing_live_world";
    AIMP_INFO("checkpoint transfer: peer %llu (client nonce %016llx) joins a running world (generation %u); serializing a fresh image%s",
        static_cast<unsigned long long>(s.peer),static_cast<unsigned long long>(clientNonce),f.generation,
        fromSave?" with what the friend had at the save this world comes from":friendInventory?" with the friend's own kept inventory":"");
}
void FreshTick(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;auto& f=x.fresh;
    if(!f.requested||f.ready)return;
    std::vector<uint8_t> image;const char* state=FreshCheckpointTake(f.client,image);
    if(!std::strcmp(state,"pending")){
        if(HostHold()!=image_wait::Hold::None)f.requestedAt=now?now:1;   // halted since it was asked for: made in the first frame that runs
        if(uint32_t(now-f.requestedAt)<=FreshBuildTimeoutMs)return;
        FreshCheckpointCancel();state="fresh_checkpoint_build_timeout";
    }
    auto refuse=[&](const char* why){
        f.requested=false;f.retryAt=now+FreshRetryMs;++s.freshFailures;s.freshState=why;
        AIMP_WARN("checkpoint transfer: fresh image for client nonce %016llx refused: %s; retried on its next Hello",
            static_cast<unsigned long long>(f.client),why);};
    if(std::strcmp(state,"ready")){refuse(state);return;}
    if(CharacterSpawnGeneration()!=f.generation){refuse("host_generation_changed_during_serialization");return;}
    // The image names the level the host is really in. Arming activated its session checkpoint file's
    // level, which is another one when the host played, switched or loaded into another level alone
    // before it opened the session: that live level becomes the active level now (verified as a loading
    // endpoint's own save is), before any channel is armed, so the identity, doors, pickups, hiding and
    // the Alien tables this host serves are the live level's. A level that cannot host is refused by name.
    if(const char* level=CheckpointServedLevelActivate(image.data(),unsigned(image.size()));std::strcmp(level,"verified")){
        TellBusy(f.client,lw::BusyElsewhere);refuse(level);return;}
    // The second MiB (other levels' state) is the host's own CHSV tail. That file may name another
    // level than the live world (a carried level transition): it is read without changing the
    // active level, and the image's identity is the live world's level, never the file's.
    std::vector<uint8_t> file,bytes;lw::Digest fileDigest{},digest{};
    if(std::strcmp(CheckpointFileTailRead(file),"verified")||!CheckpointSha256(file.data(),file.size(),fileDigest)){
        refuse("host_checkpoint_file_unreadable");return;}
    if(!fresh_checkpoint_image::Compose(image.data(),uint32_t(image.size()),file,bytes)){refuse("fresh_image_compose_refused");return;}
    if(!CheckpointSha256(bytes.data(),bytes.size(),digest)){refuse("fresh_image_hash_failed");return;}
    // Build identity of the active level (the live one): the image is a supported image of it (Compose), so a client
    // adopts exactly the level the host plays (HandleOffer verifies that level's archive there).
    lw::Identity build;
    if(std::strcmp(CheckpointBuildIdentityRead(build),"verified")||!lw::SameRuntime(build,x.fileIdentity)){
        refuse("host_build_identity_unavailable");return;}
    f.identity=build;f.identity.checkpoint=digest;f.ready=true;f.requested=false;
    x.identity=f.identity;
    auto& t=x.serve;t={};t.bytes=std::move(bytes);t.client=f.client;t.started=now;
    const auto size=uint32_t(t.bytes.size());
    s.joinImage="fresh";s.freshState="fresh_image_offered";++s.freshBuilds;s.freshGeneration=f.generation;s.freshBuildMs=now-f.requestedAt;
    s.transferRole="host";s.transferState="offering_host_fresh_image";s.transferBytes=size;
    s.transferChunks=ct::ChunkCount(size);s.transferChunksDone=s.transferAttempts=s.transferElapsedMs=0;
    s.transferVerified=s.transferNativeServed=false;
    HexDigest(digest,s.transferSha256);HexDigest(fileDigest,s.transferLocalSha256);
    char imageLevel[lw::CheckpointLevelBytes]{},fileLevel[lw::CheckpointLevelBytes]{};
    lw::CheckpointLevel(t.bytes.data(),size,imageLevel);lw::CheckpointLevel(file.data(),unsigned(file.size()),fileLevel);
    AIMP_INFO("checkpoint transfer: fresh image of generation %u ready in %u ms: %u bytes sha256=%s, level %s (host CHSV file sha256=%s, "
        "level %s, second MiB); offering it in %u chunks",
        f.generation,s.freshBuildMs,size,s.transferSha256,imageLevel,s.transferLocalSha256,fileLevel,s.transferChunks);
    ShareJoinImage(t.bytes.data(),t.bytes.size(),true);
    SendOffer(f.client);
}
// A Hello reaching a host that keeps its world. The client either still has
// its own (or no) checkpoint: build/offer the fresh image; or presents exactly
// the fresh identity it adopted: open the host-stays barrier.
void HostFreshHello(const lw::Message& m,uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;
    if(!lw::HasCheckpoint(x.fileIdentity))x.fileIdentity=x.identity;
    if(x.fresh.ready&&x.fresh.client==m.clientNonce&&m.identity==x.fresh.identity){
        s.hostNonce=x.localNonce;s.clientNonce=m.clientNonce;s.sequence=++s.admissions;
        x.lootSeed=s.lootSeed=loot_seed::Choose(s.hostNonce,s.clientNonce,s.sequence);
        x.peerBeforeGeneration=m.generation;x.hostStays=s.hostStays=true;x.hostBootstrapped=false;BeginPrepare();
        s.transferVerified=x.serve.client==m.clientNonce;s.transferElapsedMs=now-x.serve.started;
        s.transferState="peer_adopted_host_fresh_image";StreamReport(now);     // its last word and this one often come together
        AIMP_INFO("checkpoint transfer: peer %llu now presents the host's fresh image sha256=%s (%u ms after the offer); "
            "host-stays barrier %u opens (the host keeps generation %u)",
            static_cast<unsigned long long>(s.peer),s.transferSha256,s.transferElapsedMs,s.sequence,x.beforeGeneration);
        x.serve={};x.nextSend=0;return;
    }
    RequestFresh(m.clientNonce,now);
    if(x.fresh.ready)SendOffer(m.clientNonce);
}
uint32_t ImageTag(const lw::Identity& id){uint32_t tag=0;std::memcpy(&tag,id.checkpoint.data(),4);return tag;}
bool ReceiveTransfer(uint64_t sender,const uint8_t* bytes,unsigned size);
void SendFetch(){
    auto& x=loadStorage;auto& r=x.receive;
    ct::Frame f;f.kind=ct::Kind::Fetch;f.hostNonce=r.assembly.hostNonce;f.clientNonce=x.localNonce;f.attempt=r.attempt;
    f.size=r.assembly.size;f.chunkCount=r.assembly.count;f.identity=r.assembly.identity;
    f.index=r.assembly.FirstMissing();if(f.index>=f.chunkCount)f.index=0;
    SendTransfer(f); // A lost enqueue is retried by the stall timer.
}
void HandleOffer(const ct::Frame& f){
    auto& x=loadStorage;auto& s=x.stats;auto& r=x.receive;
    if(f.clientNonce!=x.localNonce||f.identity.checkpoint==x.identity.checkpoint){++s.rejected;++s.transferRejected;return;}
    ++s.received;
    if(r.assembly.SameOffer(f))return; // Repeated for every Hello we sent before it arrived.
    if(f.identity.archive!=x.identity.archive){
        // The host's checkpoint is in another level than this account's own save. Adopt it only
        // if this installation runs that level exactly as the host does: a registered session
        // level whose installed archive its manifest accepts (the same check the host's own
        // identity passed). Anything else stays fatal, by name.
        lw::Identity level;const char* verdict=CheckpointLevelIdentityRead(f.identity.archive,level);
        if(!std::strcmp(verdict,"verified")&&!lw::SameBuild(level,f.identity))verdict="host_level_identity_differs_here";
        if(std::strcmp(verdict,"verified")){
            ++s.rejected;++s.transferRejected;
            AIMP_WARN("checkpoint transfer: the host's checkpoint is in another level than this save, and this installation cannot "
                "run that level as the host does: %s",verdict);
            FailLoad(verdict);return;
        }
        if(!r.assembly.active)AIMP_INFO("checkpoint transfer: the host's checkpoint is in another level than this account's save; "
            "this installation's archive of that level matches its canonical manifest, so the host's level is adopted with its checkpoint");
    }
    if(r.staged){
        // A replacement host process offers a different checkpoint: the
        // adopted image no longer describes the authority.
        CheckpointTransferRelease("host_offered_a_different_checkpoint");r.staged=false;
    }
    if(!r.assembly.Begin(f)){++s.rejected;++s.transferRejected;return;}
    const auto now=GetTickCount();r.attempt=1;r.started=r.lastProgress=now;
    char local[65];HexDigest(x.identity.checkpoint,local);
    s.transferRole="client";s.transferState="receiving_host_checkpoint";s.transferBytes=f.size;s.transferChunks=f.chunkCount;
    s.transferChunksDone=s.transferDuplicates=s.transferElapsedMs=0;s.transferAttempts=1;
    s.transferVerified=s.transferNativeServed=false;
    HexDigest(f.identity.checkpoint,s.transferSha256);std::memcpy(s.transferLocalSha256,local,sizeof(local));
    AIMP_INFO("checkpoint transfer: local CHSV01 %s differs from host sha256=%s; requesting %u bytes in %u chunks (memory only)",
        local[0]?local:"(none supported)",s.transferSha256,f.size,f.chunkCount);
    if(Config::Get().imageDatagrams){
        r.stream.Begin(x.localNonce,ImageTag(f.identity));
        image_stream::Frame want;want.client=x.localNonce;const auto bytes=image_stream::Encode(want);
        SteamTransport::Get().Send(s.peer,bytes.data(),uint32_t(bytes.size()),P2PSend::Reliable);}
    SendFetch();
}
void AdoptTransferredCheckpoint(){
    auto& x=loadStorage;auto& s=x.stats;auto& r=x.receive;
    const auto host=r.assembly.identity;const auto size=r.assembly.size;const auto count=r.assembly.count;
    const auto duplicates=r.assembly.duplicates,rejected=r.assembly.rejected;
    lw::Digest digest{};
    if(!CheckpointSha256(r.assembly.bytes.data(),r.assembly.bytes.size(),digest)||digest!=host.checkpoint){
        char got[65];HexDigest(digest,got);
        AIMP_WARN("checkpoint transfer: reassembled %u bytes hash to %s, host announced %s",size,got[0]?got:"(hash failed)",s.transferSha256);
        FailLoad("transferred_checkpoint_hash_mismatch_restart_required");return;
    }
    // A CHSV header naming a level. Staging checks that it is the host's announced session level,
    // installed here, and makes it the active level (the host's may differ from this save's).
    char level[lw::CheckpointLevelBytes]{};
    if(!lw::CheckpointLevel(r.assembly.bytes.data(),size,level)){FailLoad("transferred_checkpoint_unsupported_restart_required");return;}
    ShareJoinImage(r.assembly.bytes.data(),r.assembly.bytes.size(),false);
    const char* staged=CheckpointTransferStage(host,std::move(r.assembly.bytes));
    if(std::strcmp(staged,"staged")){FailLoad(staged);return;}
    r.assembly={};r.staged=true;
    // From here this process's identity is its own build plus the host bytes.
    lw::Identity adopted;
    if(std::strcmp(CheckpointIdentityRead(adopted),"verified")||adopted!=host){
        FailLoad("transferred_checkpoint_identity_not_adopted_restart_required");return;}
    x.identity=adopted;x.nextSend=0; // Hello with the host identity next tick.
    s.transferVerified=true;s.transferElapsedMs=GetTickCount()-r.started;s.transferState="host_checkpoint_verified_waiting_for_prepare";
    AIMP_INFO("checkpoint transfer: received %u bytes in %u chunks (%u duplicate, %u rejected, %u fetch attempt(s)) in %u ms; "
        "sha256=%s matches the host; level %s; kept in memory only, nothing written",size,count,duplicates,rejected,r.attempt,
        s.transferElapsedMs,s.transferSha256,level);
}
void HandleChunk(const ct::Frame& f){
    auto& x=loadStorage;auto& s=x.stats;auto& r=x.receive;
    if(r.staged&&f.identity==x.identity){++s.transferLate;return;} // Tail of a resumed stream.
    if(f.clientNonce!=x.localNonce||!r.assembly.active||f.attempt>r.attempt){++s.rejected;++s.transferRejected;return;}
    const auto stored=r.assembly.Store(f);
    if(stored==ct::Stored::Rejected){++s.rejected;++s.transferRejected;return;}
    ++s.received;
    if(stored==ct::Stored::Duplicate){++s.transferDuplicates;return;}
    r.lastProgress=GetTickCount();s.transferChunksDone=r.assembly.received;
    if(r.assembly.Complete())AdoptTransferredCheckpoint();
}
void ReceiveTick(uint32_t now){
    auto& x=loadStorage;auto& r=x.receive;
    if(r.stream.active)if(const auto ack=r.stream.Ack(now);!ack.empty())SteamTransport::Get().Send(x.stats.peer,ack.data(),uint32_t(ack.size()),P2PSend::Unreliable);
    if(!r.assembly.active||r.staged)return;
    if(uint32_t(now-r.started)>TransferTimeoutMs){FailLoad("checkpoint_transfer_timeout_restart_required");return;}
    if(uint32_t(now-r.lastProgress)<=TransferStallMs)return;
    if(r.attempt>=TransferMaxFetches){FailLoad("checkpoint_transfer_stalled_restart_required");return;}
    ++r.attempt;r.lastProgress=now;x.stats.transferAttempts=r.attempt;
    AIMP_WARN("checkpoint transfer: no new chunk for %u ms; fetch attempt %u resumes at chunk %u/%u",
        TransferStallMs,r.attempt,r.assembly.FirstMissing(),r.assembly.count);
    SendFetch();
}
bool ReceiveStream(uint64_t sender,const uint8_t* bytes,unsigned size){
    auto& x=loadStorage;auto& s=x.stats;image_stream::Frame f;
    if(x.replayMode||!s.enabled||x.phase==LoadPhase::Failed||x.phase==LoadPhase::Suspended||!sender||sender!=s.peer||!image_stream::Decode(bytes,size,f)){
        ++s.rejected;return true;}
    ++s.received;const auto now=GetTickCount();
    if(IsHost()){
        if(f.kind==image_stream::Kind::Want)x.wantsDatagrams=f.client;
        else if(f.kind==image_stream::Kind::Ack)x.serve.stream.OnAck(f,now);
        return true;}
    auto& r=x.receive;
    if(f.client!=x.localNonce||!r.stream.OnPart(f,now)||r.staged||!r.assembly.active)return true;
    r.lastProgress=now;
    if(!r.stream.complete){s.transferChunksDone=uint32_t(uint64_t(r.stream.arrived)*r.assembly.count/f.count);return true;}
    // All pieces: the very frames of the reliable way, with every check it has. The last acknowledgement first: adopting takes the state away.
    if(const auto ack=r.stream.Ack(now);!ack.empty())for(unsigned i=0;i<2;++i)SteamTransport::Get().Send(s.peer,ack.data(),uint32_t(ack.size()),P2PSend::Unreliable);
    const auto blob=std::move(r.stream.blob);
    const bool whole=image_stream::Each(blob,[&](const uint8_t* frame,unsigned n){ReceiveTransfer(sender,frame,n);});
    if(!whole)AIMP_WARN("checkpoint transfer: the datagrams do not make whole frames; fetched again the reliable way after %u ms",TransferStallMs);
    return true;
}
bool ReceiveTransfer(uint64_t sender,const uint8_t* bytes,unsigned size){
    auto& x=loadStorage;auto& s=x.stats;ct::Frame f;
    // Transfer frames come only from the admitted peer, before the barrier.
    // The offline local replay never accepts them.
    if(x.replayMode||!s.enabled||x.phase==LoadPhase::Failed||x.phase==LoadPhase::Suspended||!sender||sender!=s.peer||!ct::Decode(bytes,size,f)){
        ++s.rejected;return true;}
    // A host serves only its own identity. A client may be offered another session level's
    // checkpoint (its own save is elsewhere): HandleOffer verifies that level's installed archive
    // here before anything is fetched; chunks are bound to the accepted offer's identity.
    if(IsHost()?!lw::SameBuild(f.identity,x.identity):!lw::SameRuntime(f.identity,x.identity)){
        ++s.rejected;FailLoad("peer_build_assets_or_checkpoint_mismatch");return true;}
    if(x.phase!=LoadPhase::Waiting){++s.transferLate;return true;} // Queued before the image was adopted.
    if(IsHost()){if(f.kind==ct::Kind::Fetch)HandleFetch(f);else{++s.rejected;++s.transferRejected;}}
    else if(f.kind==ct::Kind::Offer)HandleOffer(f);
    else if(f.kind==ct::Kind::Chunk)HandleChunk(f);
    else{++s.rejected;++s.transferRejected;}
    return true;
}
bool LoadReplayOffline(){const auto& c=Config::Get();return c.mode=="off"&&!c.lobbyEnabled&&!c.multiplayerAlpha&&SteamTransport::Get().Peers().empty();}
void PreserveReplay(LoadChannelSnapshot& to,const LoadChannelSnapshot& from){
    to.replayActive=false;to.replayState=from.replayActive?"aborted_channel_reset":from.replayState;
    to.replayNativeRequested=from.replayNativeRequested;to.replayWorldReady=from.replayWorldReady;
    to.replayBarrierComplete=from.replayBarrierComplete;to.replayFromGeneration=from.replayFromGeneration;
    to.replayLoadedGeneration=from.replayLoadedGeneration;to.replayElapsedMs=from.replayElapsedMs;to.replayInjected=from.replayInjected;
}
void FinishLoadReplay(const char* reason,bool complete){
    auto& x=loadStorage;auto evidence=x.stats;
    evidence.replayElapsedMs=GetTickCount()-x.replayStarted;
    evidence.replayNativeRequested=x.stats.loadRequested||x.stats.replayNativeRequested;
    evidence.replayWorldReady=x.localLoaded||x.stats.replayWorldReady;
    if(x.localLoaded)evidence.replayLoadedGeneration=x.stats.generation;
    evidence.replayActive=false;evidence.replayState=reason;evidence.replayBarrierComplete=complete;
    ClearLoadCycle(complete);
    PreserveReplay(x.stats,evidence);
    AIMP_INFO("load local replay: %s nativeRequested=%u worldReady=%u barrierComplete=%u from=%u loaded=%u elapsed=%ums; Steam peer validation remains open",
        reason,unsigned(evidence.replayNativeRequested),unsigned(evidence.replayWorldReady),unsigned(complete),
        evidence.replayFromGeneration,evidence.replayLoadedGeneration,evidence.replayElapsedMs);
}
// The synthetic host's loot seed, chosen exactly as a real host chooses it.
uint32_t ReplayLootSeed(){const auto& x=loadStorage;return loot_seed::Choose(x.replayHostNonce,x.localNonce,1);}
bool InjectLoadReplay(lw::Kind kind,uint32_t generation){
    auto& x=loadStorage;lw::Message message;message.kind=kind;message.identity=x.identity;
    message.hostNonce=x.replayHostNonce;message.clientNonce=x.localNonce;message.sequence=1;message.generation=generation;
    message.lootSeed=ReplayLootSeed();
    uint8_t bytes[lw::Bytes];if(!lw::Encode(message,bytes,sizeof(bytes)))return false;
    x.replayInjecting=true;const bool received=LoadChannelReceive(LoadReplayHost,bytes,sizeof(bytes));x.replayInjecting=false;
    if(received)++x.stats.replayInjected;return received;
}
bool ConsumeLoadReplayOutbound(){
    auto& x=loadStorage;if(!x.replayOutbound)return true;x.replayOutbound=false;
    lw::Message message;
    if(!lw::Decode(x.replayPacket.data(),unsigned(x.replayPacket.size()),message)||message.identity!=x.identity||
       message.clientNonce!=x.localNonce)return false;
    if(message.kind==lw::Kind::Abort)return false;
    if(message.kind==lw::Kind::Hello){
        if(x.replayHostPhase!=ReplayHostPhase::Hello&&x.replayHostPhase!=ReplayHostPhase::Ready)return false;
        if(message.generation!=x.stats.replayFromGeneration)return false;
        x.replayHostPhase=ReplayHostPhase::Ready;return InjectLoadReplay(lw::Kind::Prepare,1);
    }
    if(message.hostNonce!=x.replayHostNonce||message.sequence!=1||message.lootSeed!=ReplayLootSeed())return false;
    if(message.kind==lw::Kind::Ready&&x.replayHostPhase==ReplayHostPhase::Ready){
        if(message.generation!=x.stats.replayFromGeneration)return false;
        x.replayHostPhase=ReplayHostPhase::Loaded;x.replayNextCommit=GetTickCount()+RetryMs;
        return InjectLoadReplay(lw::Kind::Commit,1);
    }
    if(message.kind==lw::Kind::Loaded&&x.replayHostPhase==ReplayHostPhase::Loaded){
        if(!x.localLoaded||!x.stats.loadRequested||message.generation!=x.stats.generation||
           message.generation!=x.stats.replayFromGeneration+1)return false;
        x.replayHostPhase=ReplayHostPhase::Active;return InjectLoadReplay(lw::Kind::Resume,2);
    }
    if(message.kind==lw::Kind::Active&&x.replayHostPhase==ReplayHostPhase::Active){
        if(!x.stats.gameplayReady||!x.localLoaded||message.generation!=x.stats.generation)return false;
        FinishLoadReplay("complete_native_world_and_barrier",true);return true;
    }
    return false;
}
const char* EnableLoad(bool allowWithoutCheckpoint){
    if(loadStorage.stats.enabled)return loadStorage.stats.state;
    if(!CanBeginLoadCycle())return loadStorage.poisoned||loadStorage.stats.restartRequired?
        "process_restart_required":"requires_completed_native_player_retirement_for_reload";
    // A previous cycle's transferred image never answers this cycle's identity.
    CheckpointTransferRelease("load_channel_rearmed");
    // Pin this cycle's checkpoint file before the first identity read: the
    // newest CHSV slot the save manager knows ([net] checkpoint_slot=auto), so
    // a host save in CHSV00 is what a death relaunch reloads, serves and
    // transfers (game/checkpoint_slot.h).
    if(!armAttempted){armAttempted=true;firstArmAttemptAt=GetTickCount();}
    checkpoint_slot::Policy policy=checkpoint_slot::Policy::Auto;unsigned mission=0;
    checkpoint_slot::Parse(Config::Get().checkpointSlot,policy,mission);
    const auto manager=CheckpointRead();
    // Twin testbed: a captured save file is this endpoint's source ([twin]
    // checkpoint_file, core/twin.h); "" outside the twins.
    const std::string twinFile=twin::CheckpointFile();
    // Twin testbed save capture (game/save_guard.h): a kept save written by
    // this instance (or its relaunched parent) is newer than any Cloud file.
    const int captured=save_guard::CapturedNewestCheckpointSlot();
    checkpoint_slot::Choice choice;
    if(!twinFile.empty()){choice.slot=1;choice.why="twin_checkpoint_file";}
    else choice=captured>=0&&policy!=checkpoint_slot::Policy::Mission?checkpoint_slot::Choose(policy,true,true,captured,0):
        checkpoint_slot::Choose(policy,manager.valid,manager.catalogReady,manager.currentSlot,GetTickCount()-firstArmAttemptAt);
    if(!choice.ready){loadStorage.stats.state=choice.why;loadStorage.stats.slotReason=choice.why;return choice.why;}
    CheckpointSessionSlotSet(choice.slot);
    if(!twinFile.empty())CheckpointSessionSourceSet("",twinFile);
    else if(policy==checkpoint_slot::Policy::Mission)CheckpointSessionSourceSet(checkpoint_slot::MissionFileName(mission),"");
    const bool substituted=CheckpointSessionSourceSubstituted();
    const std::string sourceName=CheckpointSessionSourceGet();
    lw::Identity identity;const char* result=CheckpointJoinIdentityRead(identity);
    // Only a joining client may arm without a checkpoint. A configured host
    // fails here; a lobby-elected host fails on its first tick instead.
    bool ownCheckpoint=true;
    if(!std::strcmp(result,"verified_without_checkpoint")){
        ownCheckpoint=false;
        if(allowWithoutCheckpoint&&Config::Get().mode!="host")result="verified";
        else if(substituted){
            // A configured mission save or captured file is refused by name
            // (missing, or not a TECH_COMMS save); never replaced by another.
            lw::Identity probe;result=CheckpointIdentityRead(probe);
            if(!std::strcmp(result,"verified"))result="configured_checkpoint_not_tech_comms";
        }else result="unsupported_or_missing_tech_comms_CHSV01";
    }
    if(substituted&&std::strcmp(result,"verified")&&std::strcmp(result,"checkpoint_changed_during_read")){
        if(sourceRefusal!=result)AIMP_WARN("multiplayer load: the configured checkpoint %s cannot host this session (%s); "
            "nothing else is loaded in its place, re-arming until it can",sourceName.c_str(),result);
        sourceRefusal=result;
    }
    if(std::strcmp(result,"verified")){loadStorage.stats.state=result;return result;}
    if(substituted)sourceRefusal=nullptr;
    const auto history=loadStorage.stats;const bool consumed=loadStorage.processConsumed;const auto last=loadStorage.lastCatalogSerial;
    loadStorage={};loadStorage.processConsumed=consumed;loadStorage.lastCatalogSerial=last;
    loadStorage.stats.nativeLoadCount=history.nativeLoadCount;loadStorage.stats.catalogRetirementSerial=last;
    loadStorage.identity=loadStorage.fileIdentity=identity;loadStorage.localNonce=LoadNonce();
    loadStorage.slot=choice.slot;loadStorage.stats.checkpointSlot=choice.slot;loadStorage.stats.slotReason=choice.why;
    // A client without a checkpoint of its own receives the host's instead.
    loadStorage.selfServe=substituted&&ownCheckpoint;
    strncpy_s(loadStorage.stats.checkpointSource,sourceName.c_str(),_TRUNCATE);
    loadStorage.stats.sourceState=!substituted?"slot_file":loadStorage.selfServe?"armed_own_source":"no_own_source_expects_transfer";
    loadStorage.stats.concluded=history.concluded;loadStorage.stats.concludeReason=history.concludeReason;
    loadStorage.stats.enabled=true;loadStorage.phase=LoadPhase::Waiting;
    loadStorage.stats.state="waiting_for_matching_peer";
    AIMP_INFO("multiplayer load: armed with %s%s%s (checkpoint=%s: %s; native current slot %d, catalog %s)",
        checkpoint_slot::FileName(choice.slot),substituted?" serving ":"",substituted?sourceName.c_str():"",
        checkpoint_slot::PolicyName(policy),choice.why,manager.currentSlot,
        manager.valid?(manager.catalogReady?"ready":"not_ready"):"unreadable");
    return "armed";
}
}
LoadChannelSnapshot LoadChannelRead(){auto s=loadStorage.stats;s.draining=loadStorage.phase==LoadPhase::Draining&&!loadStorage.transition.switchQueued&&!loadStorage.transition.abandoned;
    s.changing=loadStorage.transition.active;s.grabHolds=s.grabHolds&&s.draining;return s;}
bool LoadChannelDrainAbandon(const char* what){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(x.replayMode||!s.enabled||x.phase!=LoadPhase::Draining||t.switchQueued||t.abandoned)return false;
    // Only where the world goes: the change of level, the host's own load of a save, and on the friend's machine whatever ends in the host's
    // image: a game over, clothes, its own way back. A grab whose native action never ends held those for a minute, and its game was started
    // again (both_down_grab: attacker_action_current).
    const bool level=LevelChange();if(!level&&!(IsHost()?t.reload:ImageReplacesWorld()))return false;
    if(IsHost()&&!HostHasWorld())return false;
    if(level&&drain_policy::Grab(what?what:"")){   // the drain goes on where it is and ends with the grab; its own limit only begins it again (ChangeGoesOn)
        s.grabHolds=true;AIMP_WARN("multiplayer load: the level change is put off until the grab is over (%s): no level is unloaded under one, both games would hang",what);return false;}
    if(level&&!t.image&&!ChangeGoesOn("level_transition_drain_abandoned",true))return false;
    t.abandoned=true;
    AIMP_WARN("multiplayer load: %s of the partner's copy does not end; this world is left with it",what&&*what?what:"something");
    return true;
}
bool LoadChannelTransitionAlone(const char* nativeName){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(x.replayMode||!s.enabled||!IsHost()||!HostHasWorld()||t.active||!nativeName||!*nativeName||std::strlen(nativeName)>=sizeof(t.name))return false;
    switch(x.phase){case LoadPhase::Preparing:case LoadPhase::Loading:case LoadPhase::Resuming:case LoadPhase::Playing:break;default:return false;}
    if(x.phase!=LoadPhase::Playing&&!x.hostStays)return false;   // its first load belongs to both
    const level_manifest::Manifest* target=nullptr;lw::Identity next;
    if(std::strcmp(level_transition_native::Target(nativeName,target,next),"verified"))return false;
    SendLoad(lw::Kind::Abort);                                   // the friend's attempt is over; it asks again and gets the next level's image
    ReleaseTransfer("the_host_leaves_the_level");if(x.fresh.requested)FreshCheckpointCancel();x.fresh={};
    t={};t.active=t.image=t.alone=t.peerAccepted=t.settle=true;t.target=target;t.next=next;t.fromSequence=s.sequence;strcpy_s(t.name,nativeName);
    EnterDraining("held at the host's level exit while the friend was on its way in");++s.aloneChanges;s.transitionState="going_alone";return true;
}
std::string LevelStateJson(){
    const auto& s=loadStorage.stats;char out[520];
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"state\":\"%s\",\"native\":\"%s\",\"compares\":%u,\"variables\":%u,\"pool\":%u,\"npcs\":%u,\"oneLoads\":%u,\"fallbacks\":%u,\"lateCompares\":%u,\"lateDiffers\":%u,\"world\":{\"here\":\"%s\",\"hereId\":\"%08X\",\"partnerId\":\"%08X\",\"active\":\"%s\",\"elsewhere\":%u,\"repairs\":%u}}",s.shadowState,
        level_transition_native::StateResult(),s.shadowCompares,s.shadowTable,s.shadowPool,s.shadowPeople,s.oneLoads,s.oneLoadFallbacks,s.lateCompares,s.lateDiffers,
        level_transition_native::WorldLevel()?level_transition_native::WorldLevel()->level:"",s.worldHere,s.worldPeer,active_level::Manifest().level,s.worldsElsewhere,s.worldRepairs);
    std::string all=out;if(const auto end=all.rfind('}');end!=std::string::npos)all.insert(end,",\"picture\":"+level_transition_native::PictureJson());return all;
}
namespace {image_wait::Hold HostHold();}
arrival_cover::Want LoadChannelArrival(bool admitted){
    auto& x=loadStorage;const auto& s=x.stats;const auto& t=x.transition;arrival_cover::Want w;
    if(x.replayMode||!s.enabled||!x.self||!s.host||IsHost()||s.restartRequired)return w;
    if(x.coverAgain){x.coverAgain=false;return w;}
    if(x.phase!=LoadPhase::Playing&&!AliveBeatThere(s.host))return w;   // the host's game is gone: this player sees its own again, running
    const auto generation=CharacterSpawnGeneration();
    // One load: this world is the friend's own, and a film at its beginning is meant to be seen (HostHold: this game's own halt, on either side).
    if(t.cycle&&t.state&&HostHold()==image_wait::Hold::Film)return w;
    const bool nobodys=t.image&&t.awaitingImage&&t.entered&&generation==t.togetherFrom+1;
    switch(x.phase){
    // An attempt that failed: the world it had is thrown away as well, once nothing of the mod's needs its frames any more.
    case LoadPhase::Draining:w.arriving=t.retry||(t.converted&&generation!=x.beforeGeneration);break;
    case LoadPhase::Waiting:case LoadPhase::Preparing:w.arriving=nobodys||t.retry;w.halt=((nobodys&&!t.together)||(t.retry&&!t.active))&&x.ownersIdle;break;
    // Into any host that keeps its world, a rejoin too: loaded, but not yet standing beside the host.
    // One load: until its world is known to be the host's and it stands beside the arrival point.
    case LoadPhase::Loading:w.arriving=(x.hostStays||(t.cycle&&t.state))&&(nobodys||(generation&&generation!=UINT32_MAX&&generation!=x.beforeGeneration));
        // One load: it is this friend's own world. Once its player stands at its place there is nothing left to hide but the wait for the host's
        // slower PC (0.3 to 5 s of black); the text on the screen says what it waits for ([net] arrival_shown_early).
        if(w.arriving&&t.cycle&&t.state&&!x.shadow.restores&&Config::Get().arrivalShownEarly&&JoinArrivalClientPlaced(generation))w.arriving=false;
        break;
    case LoadPhase::Playing:w.admitting=(x.hostStays||(t.cycle&&t.state))&&!admitted;break;
    default:break;
    }
    return w;
}
bool LoadChannelHoldsDice(bool hostDecides){
    auto& x=loadStorage;const auto& s=x.stats;auto& t=x.transition;constexpr uint32_t kMostMs=30000;
    if(x.replayMode||!s.enabled||!x.self||IsHost()||!t.cycle||!t.state||t.diceOver)return false;
    if(x.phase==LoadPhase::Loading)return s.loadRequested;
    if(x.phase!=LoadPhase::Playing&&x.phase!=LoadPhase::Resuming)return false;
    if(!hostDecides&&uint32_t(GetTickCount()-t.arrivedAt)<kMostMs)return true;
    t.diceOver=true;return false;   // the host's beats are here (or never come: this game rolls for itself again)
}
bool LoadChannelPeerSuspended(){return loadStorage.phase==LoadPhase::Suspended;}
void LoadChannelNotePeerDeath(){loadStorage.peerDied=true;}
void LoadChannelNoteLocalDeath(){loadStorage.localDied=true;}
bool LoadChannelHoldsOwnLoad(){const auto& x=loadStorage;
    if(x.stats.enabled&&IsHost()&&!x.replayMode&&x.phase==LoadPhase::Draining&&x.transition.reload)return !x.transition.switchQueued;
    return x.stats.enabled&&IsHost()&&!x.replayMode&&x.ownLoad<2&&(x.phase==LoadPhase::Playing||x.phase==LoadPhase::Resuming||(x.phase==LoadPhase::Suspended&&!x.stats.needsLoad));}
void LoadChannelNoteRetirement(const char* blocker,bool needsLoad){loadStorage.stats.suspendBlocker=blocker?blocker:"";loadStorage.stats.needsLoad=needsLoad;}
void LoadChannelCopyStartedOver(){
    auto& x=loadStorage;auto& s=x.stats;
    x.processConsumed=false;x.catalogReservation={};s.catalogReserved=s.catalogCommitted=s.catalogReady=false;x.carryRefused=false;}
void LoadChannelNoteAdmitted(){auto& s=loadStorage.stats;s.retries=0;s.retryReason="";s.playedTogether=true;}
bool LoadChannelRetry(const char* reason){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(x.replayMode||!s.enabled||IsHost()||s.concluded||x.phase!=LoadPhase::Playing||t.active||!s.peer||!s.hostNonce||!s.clientNonce||
       s.retries>=joinable::kAttempts)return false;
    char name[64];const level_manifest::Manifest* target=nullptr;lw::Identity next;
    if(std::strcmp(level_transition_native::Current(name,target,next),"verified"))return false;
    if(stoppingNote)stoppingNote(s.peer,reason);
    SendLoad(lw::Kind::Abort);                       // the host retires its copy of this player and waits for the new nonce
    ++s.retries;s.retryReason=reason;x.coverAgain=true;
    t={};t.active=t.image=t.swap=t.retry=true;t.target=target;t.next=next;t.fromSequence=s.sequence;strcpy_s(t.name,name);
    if(const auto checkpoint=CheckpointRead();checkpoint.valid&&checkpoint.LoadInFlight())t.ownLoad=true;
    x.lastPeerAt=GetTickCount();EnterDraining(reason);return true;
}
// The friend has played with the host and something ends that: its own link or copy, the host's (its Abort), the network. Its game used to
// close itself and start again for it. It asks for the host's world again instead, as after an attempt that did not get
// in; joinable::ComeBacks says how often, then the old way.
bool LoadChannelComeBack(const char* reason){
    auto& x=loadStorage;auto& s=x.stats;
    if(!Config::Get().friendComesBack||x.replayMode||!s.enabled||IsHost()||s.concluded||x.phase!=LoadPhase::Playing||x.transition.active)return false;
    // Another host, a third player: not the pair this game belongs to.
    if(!reason||!std::strcmp(reason,"requires_exactly_two_admitted_players")||!std::strcmp(reason,"authority_or_peer_changed_restart_required"))return false;
    static char kept[200];std::snprintf(kept,sizeof(kept),"%s",reason);
    // The world is loaded, but it was not admitted yet: an attempt like any other. (A copy lost in those seconds started its game again.)
    if(!s.playedTogether)return LoadChannelRetry(kept);
    const auto now=GetTickCount();if(!x.comeBacks.May(now))return false;
    if(!LoadChannelRetry(kept))return false;
    x.comeBacks.Take(now);s.comeBacks=x.comeBacks.count;s.comeBackReason=kept;s.playedTogether=false;
    AIMP_WARN("multiplayer load: the session with the host ended (%s): this game keeps running and comes back into the host's world by itself (%u so far)",kept,s.comeBacks);
    return true;
}
namespace {
// The same for a friend whose world is being cleared already, for the host's game over or for other clothes, when the host gives up or goes: what is cleared stays
// cleared, and the end of it is the ordinary way back. (One tick later, in Waiting, it always was one more attempt.)
bool DrainComesBack(const char* reason){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    if(!Config::Get().friendComesBack||x.replayMode||!s.enabled||IsHost()||s.concluded||x.phase!=LoadPhase::Draining||!t.active||!t.image||t.retry||!(t.swap||t.reload)||t.switchQueued||!reason)return false;
    bool passing=false;for(const char* r:{"peer_aborted_restart_required","peer_left_restart_required","peer_timeout_restart_required","authority_or_peer_lost_restart_required"})passing=passing||!std::strcmp(r,reason);
    const auto now=GetTickCount();if(!passing||s.retries>=joinable::kAttempts||!x.comeBacks.May(now))return false;
    static char kept[200];std::snprintf(kept,sizeof(kept),"%s",reason);
    x.comeBacks.Take(now);s.comeBacks=x.comeBacks.count;s.comeBackReason=kept;s.playedTogether=false;++s.retries;s.retryReason=kept;x.coverAgain=true;
    t.reload=false;t.swap=t.retry=true;x.lastPeerAt=now;EnterDraining(kept);
    AIMP_WARN("multiplayer load: the host is gone from a change that had begun (%s): this game keeps running and comes back into the host's world by itself (%u so far)",kept,s.comeBacks);
    return true;
}
}
bool LoadChannelLeavesCopy(){return LeavesCopyHere();}
const char* LoadChannelFriendWaitsFor(){
    const auto& x=loadStorage;const auto& s=x.stats;
    if(x.replayMode||!s.enabled||!IsHost())return "";
    const bool asks=x.askedAt&&uint32_t(GetTickCount()-x.askedAt)<4000;
    switch(x.phase){
    case LoadPhase::Suspended:return !asks?"":*s.suspendBlocker?s.suspendBlocker:"native_owners";
    case LoadPhase::Waiting:return !asks?"":x.fresh.ready?"the_friend_has_not_taken_the_image_yet":s.freshState;
    case LoadPhase::Preparing:return !x.localReady?(x.ownersIdle?"this_host's_save_manager":"native_owners"):!x.peerReady?"the_friend_is_not_ready_to_load":"load_commit";
    case LoadPhase::Loading:return x.peerLoaded?"this_host's_world":"the_friend_is_loading";
    case LoadPhase::Resuming:return "the_friend_has_not_resumed";
    case LoadPhase::Draining:return "level_change";
    case LoadPhase::Failed:return asks?s.state:"";
    default:return "";
    }
}
bool LoadChannelGameplayReady(){return loadStorage.stats.enabled&&loadStorage.stats.gameplayReady&&!loadStorage.replayMode;}
void LoadChannelReset(){
    restored_scripts::joining=false;
    const auto evidence=loadStorage.stats;
    ClearLoadCycle(loadStorage.phase==LoadPhase::Playing&&loadStorage.stats.gameplayReady);
    PreserveReplay(loadStorage.stats,evidence);
}
void LoadChannelStop(){
    // A deliberate local stop (multiplayer-stop, F10) tells an admitted peer
    // right away, so it retires its session now instead of after the 60 s
    // silence timeout. Not a failure here: nothing is poisoned that was not
    // already consumed. Before nonces exist the peer has nothing to retire.
    auto& x=loadStorage;const auto& s=x.stats;
    if(!x.replayMode&&s.enabled&&x.phase!=LoadPhase::Failed&&s.peer&&s.hostNonce&&s.clientNonce&&
       SendLoad(lw::Kind::Abort))AIMP_INFO("multiplayer load: local stop; Abort sent to peer %llu",static_cast<unsigned long long>(s.peer));
    LoadChannelReset();
}
const char* LoadChannelEnable(bool enabled){
    if(!enabled){LoadChannelReset();return loadStorage.stats.state;}
    // A client may arm without a supported local CHSV01; it then receives the
    // host's. A host without one returns to this identity failure on its first
    // tick (LoadChannelTick), exactly as before.
    return EnableLoad(true);
}
const char* LoadChannelStart(){
    auto& x=loadStorage;if(!x.stats.enabled)return "load_sync_not_enabled";
    if(x.stats.restartRequired||x.poisoned)return "process_restart_required";
    if(!IsHost())return "only_admitted_host_can_start";
    return x.phase==LoadPhase::Waiting?"waiting_for_matching_peer":x.stats.state;
}
void LoadChannelRemove(uint64_t peer){if(peer&&peer==loadStorage.stats.peer)FailLoad("peer_left_restart_required");}
void LoadChannelAbort(const char* reason){if(loadStorage.stats.enabled)FailLoad(reason);}
void LoadChannelSetStoppingNote(void (*note)(uint64_t,const char*)){stoppingNote=note;}
const char* LoadChannelTwinOneLoad(const char* fault){
    if(!std::strcmp(fault,"apart")){twinWorldApart=true;return "one_load_fault_armed";}   // real_level.h: the check while playing has to act
    const int f=!std::strcmp(fault,"differs")?1:!std::strcmp(fault,"lost")?2:0;if(!f)return "one_load_bad_argument";twinStateFault=f;return "one_load_fault_armed";}
void LoadChannelTwinFail(){FailLoad("twin_checkpoint_changed_during_native_load");}
bool LoadChannelHostKeep(){
    auto& x=loadStorage;auto& s=x.stats;
    if(!x.replayMode&&!s.enabled&&(x.poisoned||s.restartRequired)){   // stopped after a failure: Session arms it again within a second
        x.poisoned=false;s.restartRequired=false;x.processConsumed=x.processConsumed&&!FullPlayerCopyNone();s.state="disabled";
        AIMP_WARN("multiplayer load: the host waits for a friend again");return true;}
    if(x.replayMode||!s.enabled||x.phase!=LoadPhase::Failed||!HostHasWorld())return false;
    // A session that ended on purpose has ended; the host's game has not, and the friend may come again.
    s.concluded=false;s.concludeReason="";
    const char* why=s.state;x.poisoned=false;x.phase=LoadPhase::Playing;
    AIMP_WARN("multiplayer load: the host keeps playing after %s; only the partner's copy goes",why);
    SuspendPeer(why,false);return true;
}
bool LoadChannelConclude(const char* reason){
    auto& x=loadStorage;auto& s=x.stats;
    if(x.replayMode||!s.enabled||x.phase==LoadPhase::Failed)return false;
    s.concluded=true;s.concludeReason=reason?reason:"concluded";
    AIMP_WARN("multiplayer load: session concluded on purpose (%s); Conclude sent to the peer, no automatic relaunch",s.concludeReason);
    FailLoad(s.concludeReason,true,lw::Kind::Conclude);return true;
}
// The friend is out of co-op by its own will (net/friend_out.h). Over for this process, as after a Conclude; the host only loses this peer, at once, and reads why.
bool LoadChannelLeave(const char* reason){
    auto& x=loadStorage;auto& s=x.stats;
    if(x.replayMode||!s.enabled||IsHost()||x.phase==LoadPhase::Failed)return false;
    s.concluded=true;s.concludeReason=reason;
    AIMP_WARN("multiplayer load: this player leaves co-op (%s)",reason);
    if(s.peer&&stoppingNote)stoppingNote(s.peer,reason);
    if(s.hostNonce&&s.clientNonce)SendLoad(lw::Kind::Abort);
    FailLoad(reason,false,lw::Kind::Conclude);return true;
}
void LoadChannelTransitionRequest(const char* nativeName,uint32_t exit){
    auto& x=loadStorage;auto& r=x.exitRequest;
    if(!nativeName||!*nativeName||std::strlen(nativeName)>=sizeof(r.name)||IsHost()||x.phase!=LoadPhase::Playing||x.transition.active)return;
    if(r.active&&!r.swap&&!std::strcmp(r.name,nativeName)&&r.exit==exit)return;
    strcpy_s(r.name,nativeName);r.exit=exit;r.swap=false;r.active=true;r.next=GetTickCount();if(!++r.serial)++r.serial;
    AIMP_WARN("multiplayer load: own level exit to '%s' (exit %08X): asking the host to take both there",nativeName,exit);
}
void LoadChannelSwapRequest(){
    auto& x=loadStorage;auto& r=x.exitRequest;
    if(IsHost()||x.phase!=LoadPhase::Playing||x.transition.active||(r.active&&r.swap))return;
    char name[64];const level_manifest::Manifest* target=nullptr;lw::Identity next;
    if(std::strcmp(level_transition_native::Current(name,target,next),"verified"))return;
    strcpy_s(r.name,name);r.exit=0;r.swap=r.active=true;r.next=GetTickCount();if(!++r.serial)++r.serial;
    AIMP_WARN("multiplayer load: this player is replaced by the level script and the host's is not: asking the host for both");
}
bool LoadChannelPeerJoining(){const auto& x=loadStorage;return !x.replayMode&&x.stats.enabled&&x.phase==LoadPhase::Waiting&&IsHost()&&(x.fresh.requested||x.fresh.ready||x.serve.client);}
namespace {bool BeginTransition(const char* nativeName,const char** why,bool image,bool swap,bool reload=false,bool state=false);}
bool LoadChannelSwapBegin(const char** why){
    if(Config::Get().joinImage=="file"){if(why)*why="player_swap_requires_a_host_that_keeps_its_world";return false;}
    return BeginTransition("(this level)",why,true,true);
}
bool LoadChannelReloadBegin(const char** why){
    uint32_t heldMs=0;if(why)*why="";
    if(Config::Get().joinImage=="file"){if(why)*why="reload_requires_a_host_that_keeps_its_world";return false;}
    if(!level_transition_native::OwnLoadWaits(heldMs)){if(why)*why="reload_without_a_held_load";return false;}
    return BeginTransition("(this level)",why,true,false,true);
}
bool LoadChannelTransitionBegin(const char* nativeName,const char** why,bool image,bool state){return BeginTransition(nativeName,why,image||state,false,false,state);}
namespace {
// Whether this change may go with one load; "" yes, else why it goes by image.
const char* OneLoadRefusal(const level_manifest::Manifest& target){
    if(!level_transition_native::StateNative())return "this game's save functions are not the known ones";
    if(!level_state::OneLoadLevel(target.level)&&Config::Get().oneLoadLevels!="all")return "nobody has seen both worlds come out alike there";
    level_state::Raw own;return level_transition_native::StateRead(own)?"":"the state to take over cannot be read";
}
bool BeginTransition(const char* nativeName,const char** why,bool image,bool swap,bool reload,bool state){
    auto& x=loadStorage;auto& s=x.stats;auto& t=x.transition;
    const auto refuse=[&](const char* reason){
        if(why)*why=reason;s.transitionState=reason;
        if(nativeName)strncpy_s(s.transitionLevel,nativeName,_TRUNCATE);
        AIMP_WARN("multiplayer load: level transition to '%s' not carried: %s",nativeName?nativeName:"(none)",reason);
        return false;
    };
    if(x.replayMode||!s.enabled||!IsHost())return refuse("level_transition_requires_the_admitted_host");
    if(x.phase!=LoadPhase::Playing||!s.gameplayReady||!s.hostNonce||!s.clientNonce)return refuse("level_transition_requires_a_playing_session");
    if(!nativeName||!*nativeName||std::strlen(nativeName)>=sizeof(t.name))return refuse("level_transition_name_invalid");
    const level_manifest::Manifest* target=nullptr;lw::Identity next;
    char own[64];
    const bool here=swap||reload;   // nobody names a destination
    const char* verdict=here?level_transition_native::Current(own,target,next):level_transition_native::Target(nativeName,target,next);
    if(std::strcmp(verdict,"verified"))return refuse(verdict);
    if(here)nativeName=own;
    // By image the host must be able to keep its world and serve it ([net] join_image = auto).
    if(image&&Config::Get().joinImage=="file"){image=false;
        AIMP_WARN("multiplayer load: level_transition = image needs join_image = auto (a host that keeps its world); carried as carry");}
    if(state){const char* refusal=OneLoadRefusal(*target);state=!*refusal;
        if(state)image=false;else AIMP_INFO("multiplayer load: '%s' goes by image: %s",nativeName,refusal);}
    t={};t.active=true;t.image=image;t.state=state;t.swap=swap;t.reload=reload;t.target=target;t.next=next;t.fromSequence=s.sequence;strcpy_s(t.name,nativeName);
    EnterDraining(reload?"the held load is its last save":swap?"held at the despawn":"held at the host's level exit");
    t.nextAnnounce=GetTickCount()+RetryMs;SendTransition(tw::Kind::Announce);s.transitionState="announced";
    if(why)*why="level_transition_announced";
    return true;
}
}
bool LoadChannelReceive(uint64_t sender,const uint8_t* bytes,unsigned size){
    if(!bytes||size<4)return false;
    const auto magic=lw::Get(bytes,4);
    if(magic==ct::Magic)return ReceiveTransfer(sender,bytes,size);
    if(magic==image_stream::Magic)return ReceiveStream(sender,bytes,size);
    if(magic==tw::Magic)return ReceiveTransition(sender,bytes,size);
    if(magic==level_state::Magic)return ReceiveLevelState(sender,bytes,size);
    if(magic!=lw::Magic)return false;
    auto& x=loadStorage;auto& s=x.stats;lw::Message m;
    if(x.replayMode&&(!x.replayInjecting||sender!=LoadReplayHost)){++s.rejected;return true;}
    if(!s.enabled||x.phase==LoadPhase::Failed||!sender||sender!=s.peer||!lw::Decode(bytes,size,m)){++s.rejected;return true;}
    if(x.phase==LoadPhase::Suspended){   // a partner asks to join: tell it that the host is still clearing up
        ++s.rejected;if(m.kind!=lw::Kind::Hello)return true;
        x.askedAt=std::max<uint32_t>(GetTickCount(),1);TellBusy(m.clientNonce,s.needsLoad?lw::BusyNeedsLoad:lw::BusyClearing);return true;}
    if(m.kind==lw::Kind::Hello&&IsHost())x.askedAt=std::max<uint32_t>(GetTickCount(),1);
    // Another version of the mod on the friend's PC: both are told on their screens, and nothing here fails, so the friend can come again as soon as it has
    // been updated. It used to end this host's barrier without a word, and the friend waited for an answer for ever.
    if(m.kind==lw::Kind::Hello&&IsHost()&&Config::Get().versionNotice&&!lw::SameRuntime(m.identity,x.identity)){
        const auto now=std::max<uint32_t>(GetTickCount(),1);++s.rejected;
        if(!s.versionDiffersAt||uint32_t(now-s.versionDiffersAt)>60000)AIMP_WARN("multiplayer load: the friend's PC has %s: it cannot join until both are the same",
            m.identity.executable!=x.identity.executable?"another AI.exe":"another version of the mod");
        s.versionDiffersAt=now;
        if(s.clientNonce&&m.clientNonce!=s.clientNonce&&x.phase!=LoadPhase::Waiting&&x.phase!=LoadPhase::Draining)FailLoad("peer_process_replaced_restart_required");   // its last game is gone
        TellBusy(m.clientNonce,lw::BusyVersion);return true;}
    if(m.kind==lw::Kind::Busy){
        if(IsHost()||m.clientNonce!=x.localNonce||x.phase!=LoadPhase::Waiting){++s.rejected;return true;}
        if(!s.hostBusyAt||s.hostBusyWhy!=m.sequence)AIMP_INFO("multiplayer load: the host %s",m.sequence==lw::BusyForGood?"cannot take a partner until its player starts the game again (an older version)":
            m.sequence==lw::BusyVersion?"has another version of the mod (or of the game): update both PCs":
            m.sequence==lw::BusyNeedsLoad?"cannot let go of the last game's body; it can take this one as soon as it loads a save or the next level; waiting":
            m.sequence==lw::BusyElsewhere?"is in a level that cannot be played together; waiting until it leaves it":
            m.sequence==lw::BusyFilm?"watches a film; waiting for its end":m.sequence==lw::BusyPaused?"has paused its game; waiting":
            m.sequence==lw::BusySaveQuestion?"saves, or is asked something by its save menu; waiting":m.sequence==lw::BusyDown?"is dead and loads a save next; waiting":
            m.sequence==lw::BusyOpening?"is at the beginning of a mission and cannot move yet; waiting":"is still getting ready (it removes the last copy, or loads its save); waiting");
        s.hostBusyAt=std::max<uint32_t>(GetTickCount(),1);s.hostBusyWhy=m.sequence;x.lastPeerAt=GetTickCount();++s.received;
        if(x.transition.awaitingImage)x.transition.drained=GetTickCount();   // a film at the level's start: longer than the image may take
        return true;}
    // A host frame addressed to another client process (this peer's previous process, which crashed
    // or relaunched: the Abort that retired its copy, a late Resume) is not for this one, whatever
    // identity it carries: after a carried level transition the host's identity names the level it
    // carried into while this process still names its own save's. Never a mismatch here.
    // Carried by image: the client re-armed with a new nonce. Until the host is ready for it (its own
    // switch), its Hellos are proof of life only; and the cycle the client left can still end it.
    if(x.transition.image){
        const auto& t=x.transition;
        if(IsHost()&&t.active&&m.kind==lw::Kind::Hello&&m.clientNonce!=s.clientNonce&&lw::SameRuntime(m.identity,x.identity)){
            x.lastPeerAt=GetTickCount();++s.received;x.transition.imageClient=m.clientNonce;
            // The last save of a game over may begin with a film, longer than the client waits for an image.
            if(t.reload&&t.switchQueued&&HostHold()==image_wait::Hold::Film)TellBusy(m.clientNonce,lw::BusyFilm);
            return true;}
        if(!IsHost()&&t.awaitingImage&&lw::Terminal(m.kind)&&m.clientNonce==t.prevClientNonce&&m.hostNonce==t.prevHostNonce){
            x.lastPeerAt=GetTickCount();++s.received;
            if(m.kind==lw::Kind::Conclude){
                s.concluded=true;s.concludeReason="peer_concluded_session";
                AIMP_WARN("multiplayer load: the other game ended the session on purpose while this one waited for its image; no automatic relaunch");
                FailLoad("peer_concluded_session_no_relaunch",false);
            }else if(!t.retry&&!t.converted)FailLoad("peer_aborted_restart_required",false);   // (a retry is that Abort's own consequence; so is a change that goes on)
            return true;
        }
    }
    if(!IsHost()&&m.kind!=lw::Kind::Hello&&m.clientNonce!=x.localNonce){++s.rejected;return true;}
    // Around a carried level transition both cycles of the same pair are in flight: the old one's
    // retransmissions and the next one's (sequence+1, another identity) before this endpoint drained.
    // Neither is a mismatch. An Abort or Conclude of either cycle still ends the session.
    if(x.transition.active&&s.hostNonce&&m.clientNonce==s.clientNonce&&(m.hostNonce==s.hostNonce||m.kind==lw::Kind::Hello)){
        const bool adjacent=m.sequence==s.sequence||m.sequence+1==s.sequence||m.sequence==s.sequence+1;
        if(lw::Terminal(m.kind)){
            if(m.hostNonce!=s.hostNonce||!adjacent){++s.rejected;return true;}
            m.identity=x.identity;m.sequence=s.sequence;m.lootSeed=x.lootSeed;
        }else if(m.identity!=x.identity||(m.kind!=lw::Kind::Hello&&m.sequence!=s.sequence)){
            // The admitted pair's other cycle: proof of life, not a mismatch.
            x.lastPeerAt=GetTickCount();++s.rejected;return true;}
    }
    // Between peers a host that keeps its world answers Hellos only: a retired
    // client's late barrier frames never end the host's session.
    if(m.kind!=lw::Kind::Hello&&IsHost()&&x.phase==LoadPhase::Waiting&&HostHasWorld()){++s.rejected;return true;}
    // A joining client's Hello names its own save's level archive, which need not be the host's
    // level: the client verifies the host's level on the offer (HandleOffer), so the host compares
    // executable and module only until the client presents the host's identity.
    if(m.kind==lw::Kind::Hello&&IsHost()&&x.phase==LoadPhase::Waiting&&lw::SameRuntime(m.identity,x.identity)&&HostHasWorld()){
        // A host playing a level keeps it: never offer its CHSV file, however long that world is not ready. After 30 s it used to, and the barrier
        // that followed loaded that file over the running world: the question "Overwrite save data?" left open while a friend joined was enough, and
        // the next save then took the place of the newest one. The friend waits, and is told for what.
        const auto now=GetTickCount();
        if(x.transition.image&&x.transition.awaitingImage)x.transition.imageClient=m.clientNonce;   // the newest process of it
        // Its own load of a mission's beginning, and that beginning: no image, and never the CHSV file instead.
        if(OpeningLoadHolds()||(!x.fresh.ready&&OpeningHolds(now))){TellOpening(m.clientNonce,now);return true;}
        // Its player is dead and its last save about to load: no image of a world that ends in a moment, and no barrier with one.
        if(SpectateGameOverActive()){x.worldWaitSince=0;x.lastPeerAt=now;++s.received;s.freshState="waiting_for_the_hosts_last_save";TellBusy(m.clientNonce,lw::BusyClearing);return true;}
        if(CheckpointWorldSettled(CharacterSpawnGeneration(),x.transition.image&&x.transition.awaitingImage?roster_settle::Rule::Quick:roster_settle::Rule::Full)){x.worldWaitSince=0;x.lastPeerAt=now;++s.received;HostFreshHello(m,now);return true;}
        if(!x.worldWaitSince)x.worldWaitSince=now;
        x.lastPeerAt=now;++s.received;s.freshState="waiting_for_host_world_ready";
        if(uint32_t(now-x.worldWaitSince)>=WorldWaitSayMs){
            uint32_t health=1,maximum=0;const auto save=CheckpointRead();
            if(NativePlayerHealthOwn(health,maximum)&&!health){s.freshState="waiting_for_the_hosts_own_load";TellBusy(m.clientNonce,lw::BusyDown);}
            else if(save.valid&&(save.busy||save.pending)){s.freshState="waiting_for_the_hosts_save_question";TellBusy(m.clientNonce,lw::BusySaveQuestion);}
            if(!x.worldWaitToldAt||uint32_t(now-x.worldWaitToldAt)>=30000){x.worldWaitToldAt=now;
                AIMP_WARN("multiplayer load: a friend has waited %u s for this world (%s); it is kept, and the friend comes in when it is ready",uint32_t(now-x.worldWaitSince)/1000,s.freshState);}
        }
        return true;
    }
    // The same at the title: the save this host would load together with the friend begins with films.
    if(m.kind==lw::Kind::Hello&&IsHost()&&x.phase==LoadPhase::Waiting&&lw::SameRuntime(m.identity,x.identity)&&OpeningLoadHolds()){
        TellOpening(m.clientNonce,GetTickCount());return true;}
    // A Hello from another client process while one is admitted: the old one
    // was replaced (a crash and relaunch). A host that keeps its world retires it.
    if(m.kind==lw::Kind::Hello&&IsHost()&&s.clientNonce&&m.clientNonce!=s.clientNonce&&lw::SameRuntime(m.identity,x.identity)){
        ++s.rejected;FailLoad("peer_process_replaced_restart_required");return true;}
    if(m.identity!=x.identity){
        // Same executable and module, a different or absent checkpoint (possibly of another
        // session level): before any barrier state exists the host offers its own, and the client
        // adopts it only with a matching installed archive of the host's level. Every other
        // difference stays fatal.
        if(m.kind==lw::Kind::Hello&&IsHost()&&x.phase==LoadPhase::Waiting&&lw::SameRuntime(m.identity,x.identity)&&
           lw::HasCheckpoint(x.identity)){x.lastPeerAt=GetTickCount();++s.received;OfferCheckpoint(m.clientNonce,m.identity);return true;}
        ++s.rejected;FailLoad("peer_build_assets_or_checkpoint_mismatch");return true;
    }
    if(m.kind==lw::Kind::Hello){
        if(!IsHost()||!lw::HasCheckpoint(x.identity)){++s.rejected;return true;}
        if(s.clientNonce&&s.clientNonce!=m.clientNonce){++s.rejected;FailLoad("peer_process_replaced_restart_required");return true;}
        if(x.phase==LoadPhase::Waiting){s.hostNonce=x.localNonce;s.clientNonce=m.clientNonce;s.sequence=1;
            x.lootSeed=s.lootSeed=loot_seed::Choose(s.hostNonce,s.clientNonce,s.sequence);
            x.peerBeforeGeneration=m.generation;BeginPrepare();
            if(x.serve.client){
                s.transferVerified=x.serve.client==m.clientNonce;s.transferElapsedMs=GetTickCount()-x.serve.started;
                s.transferState=s.transferVerified?"peer_adopted_host_checkpoint":"peer_replaced_before_adoption";
                AIMP_INFO("checkpoint transfer: peer %llu now presents the host checkpoint sha256=%s (%u ms after the offer); load barrier opens",
                    static_cast<unsigned long long>(s.peer),s.transferSha256,s.transferElapsedMs);
                x.serve={};
            }
        }
        x.lastPeerAt=GetTickCount();++s.received;x.nextSend=0;return true;
    }
    if(m.kind==lw::Kind::Prepare&&!IsHost()&&x.phase==LoadPhase::Waiting&&m.clientNonce==x.localNonce&&x.transition.together){
        x.lastPeerAt=GetTickCount();++s.received;return true;}   // its own level is still loading: the host asks again
    if(m.kind==lw::Kind::Prepare&&!IsHost()&&x.phase==LoadPhase::Waiting&&m.clientNonce==x.localNonce){
        s.hostNonce=m.hostNonce;s.clientNonce=x.localNonce;s.sequence=m.sequence;x.lootSeed=s.lootSeed=m.lootSeed;
        x.hostStays=s.hostStays=(m.flags&lw::HostStays)!=0;
        x.spread=!x.hostStays&&(m.flags&lw::Spread)!=0;
        restored_scripts::joining=x.hostStays;             // the level's own "a save was restored" is not for a running world
        JoinArrivalReset();
        x.peerBeforeGeneration=m.generation;BeginPrepare();
    }
    // The loot seed is part of the barrier's identity; an Abort or a Conclude
    // is honoured whatever its sender had adopted.
    if(m.hostNonce!=s.hostNonce||m.clientNonce!=s.clientNonce||m.sequence!=s.sequence||
       (!lw::Terminal(m.kind)&&(m.lootSeed!=x.lootSeed||((m.flags&lw::HostStays)!=0)!=x.hostStays))){++s.rejected;return true;}
    x.lastPeerAt=GetTickCount();++s.received;
    // Where the host wants this joining client's player (game/join_arrival.h): the newest one wins.
    if(!IsHost()&&(x.hostStays||x.spread)&&(m.flags&lw::JoinArrival)){JoinArrivalClientOffer(m.arrival);++s.arrivalsReceived;}
    if(m.kind==lw::Kind::Abort){
        if(x.transition.active&&x.transition.retry)return true;
        // The host gave this admission up: the same process asks it again, unless both already played.
        if(!IsHost()&&!s.playedTogether&&LoadChannelRetry("the_host_ended_this_attempt"))return true;
        // A load the engine has begun (or begins in this frame: the commit is in) is finished first; then the attempt is over and the next one follows.
        if(!IsHost()&&x.phase==LoadPhase::Loading&&s.retries<joinable::kAttempts&&!x.transition.cycle){
            if(!x.lostWhileLoading)AIMP_WARN("multiplayer load: the host gave this attempt up while its image loads here; asked again after the load");
            x.lostWhileLoading=true;return true;}
        FailLoad("peer_aborted_restart_required",false);return true;}
    if(m.kind==lw::Kind::Conclude){
        // The peer ended the session on purpose (a level exit): end here too,
        // and let the relaunch model stand down on this endpoint as well.
        s.concluded=true;s.concludeReason="peer_concluded_session";
        AIMP_WARN("multiplayer load: the other game ended the session on purpose (level exit); no automatic relaunch");
        FailLoad("peer_concluded_session_no_relaunch",false);return true;
    }
    if(IsHost()){
        if(m.kind==lw::Kind::Ready&&x.phase==LoadPhase::Preparing){
            // [net] level_together: the client's own switch into the level ended after its Hello (a slower PC): one world further.
            if(x.transition.image&&x.transition.awaitingImage&&!x.peerReady&&m.generation==x.peerBeforeGeneration+1)x.peerBeforeGeneration=m.generation;
            if(m.generation!=x.peerBeforeGeneration){FailLoad("peer_loaded_before_commit");return true;}x.peerReady=true;
        }
        else if(m.kind==lw::Kind::Loaded&&x.phase==LoadPhase::Loading){
            if(!m.generation||m.generation==x.peerBeforeGeneration){++s.rejected;return true;}x.peerLoaded=true;x.peerGeneration=m.generation;
        }else if(m.kind==lw::Kind::Active&&(x.phase==LoadPhase::Resuming||x.phase==LoadPhase::Playing)){
            if(m.generation!=x.peerGeneration){FailLoad("peer_generation_changed_restart_required");return true;}
            x.phase=LoadPhase::Playing;s.gameplayReady=true;s.state="ready_native_checkpoint_barrier";TransitionArrived();ImageArrived();
        }else ++s.rejected;
    }else{
        if(m.kind==lw::Kind::Prepare){x.nextSend=0;}
        else if(m.kind==lw::Kind::Commit&&x.phase==LoadPhase::Preparing&&x.localReady){
            x.committed=true;x.phase=LoadPhase::Loading;x.started=GetTickCount();s.state="native_checkpoint_loading";x.nextSend=0;
        }else if(m.kind==lw::Kind::Commit&&x.phase==LoadPhase::Loading){x.nextSend=0;}
        else if(m.kind==lw::Kind::Resume&&(x.phase==LoadPhase::Loading||x.phase==LoadPhase::Playing)&&x.localLoaded){
            // A host that keeps its world resumes in the generation it prepared
            // in; otherwise it must have loaded a new one.
            const bool hostLoaded=x.hostStays?m.generation==x.peerBeforeGeneration:m.generation!=x.peerBeforeGeneration;
            if(!m.generation||!hostLoaded||(x.peerGeneration&&x.peerGeneration!=m.generation)){
                FailLoad("host_generation_changed_restart_required");return true;}
            x.peerGeneration=m.generation;x.phase=LoadPhase::Playing;s.gameplayReady=true;s.state="ready_native_checkpoint_barrier";
            x.nextSend=0;TransitionArrived();ImageArrived();
        }else ++s.rejected;
    }
    return true;
}
namespace {
void ResendAbort(uint32_t now){
    auto& x=loadStorage;auto& s=x.stats;if(!x.abortPending||int32_t(now-x.abortNext)<0)return;
    x.abortNext=now+100;
    if(int32_t(now-x.abortUntil)>=0)x.abortPending=false;
    else if(SteamTransport::Get().Send(s.peer,x.abortPacket.data(),unsigned(x.abortPacket.size()),P2PSend::Reliable)){x.abortPending=false;++s.sent;}
}
}
void LoadChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool ownersIdle,bool restartRequired){
    auto& x=loadStorage;auto& s=x.stats;if(!s.enabled)return;
    // A host keeping its world chooses the joining client's arrival point from the image request
    // until the client resumed (game/join_arrival.h; frame pass, every 500 ms while wanted).
    // [net] arrival_spread: in a barrier where both load, from the host's own load until the client resumed.
    // (With one load the friend chooses beside its own arrival point: StateWantsPoint.)
    JoinArrivalHostWant((!x.replayMode&&IsHost()&&
        ((x.phase==LoadPhase::Waiting&&(x.fresh.requested||x.fresh.ready))||
         (x.hostStays&&(x.phase==LoadPhase::Preparing||x.phase==LoadPhase::Loading||x.phase==LoadPhase::Resuming))||
         (x.spread&&x.localLoaded&&(x.phase==LoadPhase::Loading||x.phase==LoadPhase::Resuming))))||StateWantsPoint());
    // [net] wait_for_friend (net/load_wait.h): from the moment the friend's image is made (and a point beside the host found:
    // both need running frames) until the friend reports its world loaded, this world stands still.
    {const int mode=Config::Get().waitForFriend;const auto now=GetTickCount();float point[3];
     const bool offered=x.phase==LoadPhase::Waiting&&x.fresh.ready,barrier=x.hostStays&&(x.phase==LoadPhase::Preparing||x.phase==LoadPhase::Loading);
     const bool oneLoad=x.phase==LoadPhase::Loading&&x.transition.cycle&&x.transition.state&&x.localLoaded;
     LoadWaitAsk(!x.replayMode&&IsHost()&&(mode==2||(mode==1&&(oneLoad||(x.transition.image&&x.transition.awaitingImage&&!x.transition.swap)||
          (x.openingAsked&&x.openingAsked==(offered?x.fresh.client:s.clientNonce)))))&&!x.peerLoaded&&
         (offered||barrier||oneLoad)&&AliveBeatThere(s.peer)&&uint32_t(now-x.lastPeerAt)<=(x.phase==LoadPhase::Loading?WaitLoadingSilenceMs:PeerTimeoutMs)&&
         (barrier||oneLoad||JoinArrivalHostPoint(point)||uint32_t(now-x.serve.started)>3000));}
    if(x.phase==LoadPhase::Failed){
        if(x.abortPending){const auto now=GetTickCount();
            if(int32_t(now-x.abortUntil)>=0){x.abortPending=false;AIMP_WARN("multiplayer load Abort could not enter reliable transport before timeout");}
            else if(int32_t(now-x.abortNext)>=0){
                x.abortNext=now+100;
                if(SteamTransport::Get().Send(s.peer,x.abortPacket.data(),unsigned(x.abortPacket.size()),P2PSend::Reliable)){
                    x.abortPending=false;++s.sent;
                }
            }
        }
        return;
    }
    if(x.replayMode&&!x.replayInsideTick){FinishLoadReplay("aborted_production_network_tick");return;}
    x.self=x.replayMode?LoadReplayClient:SteamTransport::Get().SelfSteamId();x.ownersIdle=ownersIdle;const auto now=GetTickCount();
    if(x.phase==LoadPhase::Suspended){
        ResendAbort(now);
        s.suspendedMs=now-x.suspendedAt;
        if(OwnLoadTick(now,ownersIdle,restartRequired))return;
        // Nothing here ends or restarts the host's game (until then a changed generation, a failed
        // private graph and 75 s of waiting did). It plays on; a partner joins as soon as the old copy is gone.
        if(CharacterSpawnGeneration()!=x.suspendGeneration){
            AIMP_WARN("multiplayer load: this game has another %s (generation %u -> %u) while its partner's copy was being removed; it goes on",
                level_transition_native::WorldLoaded()?"world":"player",x.suspendGeneration,CharacterSpawnGeneration());
            x.suspendGeneration=CharacterSpawnGeneration();}
        if(s.needsLoad&&std::strcmp(s.state,"host_needs_a_load")){s.state="host_needs_a_load";
            AIMP_WARN("multiplayer load: the engine does not let go of the last partner's body (%s after %u s); this game goes on, a partner can join it again after its next level or "
                "save load, or as soon as the body goes",s.suspendBlocker,s.suspendedMs/1000);}
        else if(!s.needsLoad&&!std::strcmp(s.state,"host_needs_a_load"))s.state="peer_suspended_retiring_copy";
        if(!restartRequired&&ownersIdle&&!x.abortPending){
            if(s.suspendedMs>SuspendReportMs)AIMP_INFO("multiplayer load: the partner's copy is gone after %u ms",s.suspendedMs);
            RearmAfterSuspension();return;}
        if(!x.suspendReportAt||uint32_t(now-x.suspendReportAt)>=SuspendReportMs){
            if(x.suspendReportAt||s.suspendedMs>=SuspendReportMs)AIMP_WARN("multiplayer load: the last partner's copy is still being removed after %u s: %s%s; a new partner waits",
                s.suspendedMs/1000,*s.suspendBlocker?s.suspendBlocker:"native owners",restartRequired?" (the copy's own retirement)":"");
            x.suspendReportAt=now?now:1;}
        return;
    }
    if(!IsHost()&&x.transition.retry)ResendAbort(now);
    // Friend, in the next level by itself with a copy that never went: abandoned there (Session::TickPartnerRest), then the image is taken.
    if(x.transition.abandoned&&x.phase==LoadPhase::Waiting&&!x.transition.together&&ownersIdle&&!restartRequired)x.transition.abandoned=false;
    const bool leftBehind=!IsHost()&&x.transition.awaitingImage&&x.transition.abandoned&&(x.phase==LoadPhase::Waiting||x.phase==LoadPhase::Preparing||
        (x.phase==LoadPhase::Loading&&LeavesCopyHere()));
    if(restartRequired&&x.phase!=LoadPhase::Draining&&!leftBehind){FailLoad("native_contexts_require_process_restart");return;}
    TickExitRequest(now);
    // The host's change without its friend: nobody's silence, absence or return is asked about until the new level stands.
    if(x.phase==LoadPhase::Draining&&x.transition.alone&&IsHost()){ResendAbort(now);DrainTick(now,ownersIdle,restartRequired);return;}
    // Also without a friend at the moment: the load it asked for goes on.
    if(x.phase==LoadPhase::Waiting&&x.openingLoad==OpeningLoad::Loading&&IsHost())OpeningLoadTick(now,ownersIdle);
    uint64_t peer=0;unsigned peers=0;
    for(unsigned i=0;admitted&&i<count;++i)if(admitted[i]&&admitted[i]!=x.self){
        if(admitted[i]!=peer){peer=admitted[i];++peers;}
    }
    // A friend whose session is over and that waits for its host in its running game: the host's quitting takes it out of the lobby, and a minute later (peer_latch.h)
    // there is no pair any more. That is what this game waits through; it used to close and start again for it.
    if((!host||!peer)&&!IsHost()&&Config::Get().friendComesBack&&s.host&&s.peer&&!s.gameplayReady&&x.transition.retry&&(x.phase==LoadPhase::Waiting||x.phase==LoadPhase::Draining)){
        host=s.host;peer=s.peer;peers=1;}
    if(!x.self||!host||!peer){
        // A host waiting for a (new) client has no peer to lose.
        if(x.phase==LoadPhase::Waiting&&IsHost()&&!s.clientNonce&&(HostHasWorld()||x.openingLoad==OpeningLoad::Loading))return;
        if(s.host||s.peer)FailLoad("authority_or_peer_lost_restart_required");return;}
    if(peers!=1||(host!=x.self&&host!=peer)){FailLoad("requires_exactly_two_admitted_players");return;}
    // A host waiting for a (new) client admits whoever joins next.
    if(s.peer&&s.peer!=peer&&s.host==host&&x.phase==LoadPhase::Waiting&&IsHost()&&!s.clientNonce&&(HostHasWorld()||x.openingLoad==OpeningLoad::Loading))s.peer=peer;
    if((s.host&&s.host!=host)||(s.peer&&s.peer!=peer)){FailLoad("authority_or_peer_changed_restart_required");return;}
    s.host=host;s.peer=peer;
    if(IsHost()&&!lw::HasCheckpoint(x.identity)){
        // A host serves only its own verified checkpoint. Nothing has been
        // exchanged yet: return to the identity failure Session re-arms once
        // a second, exactly as when arming itself failed before transfers.
        static bool logged=false;
        if(!logged){logged=true;AIMP_WARN("multiplayer load: this host has no supported TECH_COMMS CHSV01 to serve; re-arming until it does");}
        ClearLoadCycle(false);x.stats.state=sourceRefusal?sourceRefusal:"unsupported_or_missing_tech_comms_CHSV01";return;
    }
    if(x.phase==LoadPhase::Waiting){
        // A client waiting for the host's image hears nothing while the host loads its new level, then the
        // offer: bounded by the host's whole level load, its image build and a full transfer.
        if(OwnLoadComesFirst(now))return;
        if(!IsHost()&&x.transition.awaitingImage&&uint32_t(now-x.transition.drained)>ImageWaitMs){
            FailLoad("level_transition_image_wait_timeout_restart_required");return;}
        if(!IsHost()&&!TogetherTick(now))return;
        if(IsHost()){
            // Its last save, or another one, loaded meanwhile: a friend that took the old image would play in a world that is gone.
            if(x.fresh.ready&&x.fresh.generation!=CharacterSpawnGeneration()){
                AIMP_INFO("multiplayer load: the host has another world (generation %u) than the image it offered (%u); the friend gets a new one",CharacterSpawnGeneration(),x.fresh.generation);
                ForgetFresh();s.freshState="host_world_changed_since_the_image";}
            OpeningLoadTick(now,ownersIdle);if(HostHasWorld()&&!OpeningHolds(now))s.openingAskedAt=0;ImageForTheWaitingClient(now);FreshTick(now);ServeTick(now);}else ReceiveTick(now);
        if(x.phase==LoadPhase::Failed)return;
    }
    // The friend's process has died in the middle of the change: not a minute of darkness for the host.
    if(IsHost()&&LevelChange()&&HostHasWorld()&&BeforeOwnSwitch()&&uint32_t(now-x.lastPeerAt)>ChangeSilentMs&&!AliveBeatThere(peer)){
        FailLoad("the_friends_game_is_silent");return;}
    if(IsHost()&&LevelChange()&&HostHasWorld()&&x.phase==LoadPhase::Preparing&&uint32_t(now-x.started)>ChangeReadyMs){
        FailLoad("ready_barrier_timeout_restart_required");return;}
    // A level load (a carried switch; by image the host's own switch, then the client's load of another
    // level's image) gets the transition's longer window.
    const uint32_t loadWindow=x.transition.cycle||x.transition.image?session_timeouts::kLevelTransitionLoadMs:LoadTimeoutMs;
    // (A client that enters the level together with the host can still be loading it when the host prepares the image barrier.)
    const bool levelLoading=x.phase==LoadPhase::Loading||(x.phase==LoadPhase::Draining&&x.transition.switchQueued)||
        (x.phase==LoadPhase::Preparing&&IsHost()&&x.transition.image&&x.transition.awaitingImage);
    if(x.phase!=LoadPhase::Waiting&&uint32_t(now-x.lastPeerAt)>(levelLoading?loadWindow:PeerTimeoutMs)){
        FailLoad("peer_timeout_restart_required");return;}
    if(x.phase==LoadPhase::Draining){
        DrainTick(now,ownersIdle,restartRequired);
        if(x.phase!=LoadPhase::Preparing)return;
    }
    if(x.phase==LoadPhase::Preparing){
        if(CharacterSpawnGeneration()!=x.beforeGeneration){FailLoad("uncoordinated_local_load_restart_required");return;}
        if(uint32_t(now-x.started)>(levelLoading?loadWindow:PrepareTimeoutMs)){FailLoad("ready_barrier_timeout_restart_required");return;}
        const auto checkpoint=CheckpointRead();
        if(((ownersIdle&&!restartRequired)||LeavesCopyHere())&&checkpoint.valid&&checkpoint.catalogReady&&!checkpoint.busy&&!checkpoint.pending&&!x.localReady){
            if(!IdentityStillMatches()){FailLoad("local_identity_changed_before_ready");return;}
            // A host that keeps its world loads nothing: no catalog to reserve.
            if(!(x.hostStays&&IsHost())&&!PrepareCatalogLoad())GoWithoutCatalogs("load barrier");
            x.loads=1;
            x.localReady=true;x.nextSend=0;
        }
        if(IsHost()&&x.localReady&&x.peerReady&&ownersIdle){
            if(!x.hostStays&&!CommitCatalogLoad())GoWithoutCatalogs("load barrier");
            if(!SendLoad(lw::Kind::Commit))return;
            x.committed=true;x.phase=LoadPhase::Loading;x.started=now;x.nextSend=now+RetryMs;s.state="native_checkpoint_loading";
        }
    }
    if(x.phase==LoadPhase::Loading&&x.hostStays&&IsHost()){
        // The host keeps its world: no native load, no catalog, no loot seed.
        // Its gameplay bootstrap opens once the client has loaded the image.
        const auto generation=CharacterSpawnGeneration();
        if(!x.localLoaded){x.localLoaded=true;s.generation=x.beforeGeneration;x.nextSend=0;
            AIMP_INFO("multiplayer load: host keeps generation %u; only the client loads the fresh image (barrier %u)",s.generation,s.sequence);}
        if(generation!=s.generation){FailLoad("host_world_changed_during_join_restart_required");return;}
        if(uint32_t(now-x.started)>loadWindow){FailLoad("native_load_timeout_restart_required");return;}
        // The host's gameplay bootstrap takes the same world receipt a loading
        // endpoint takes after its load (a stable roster): wait for it here.
        if(x.peerLoaded&&(x.hostBootstrapped||CheckpointWorldReady(s.generation))){
            if(!x.hostBootstrapped){
                if(!Session::Get().BeginGameplayBootstrap(s.host,s.hostNonce,s.clientNonce,s.sequence,s.generation)){
                    FailLoad("native_gameplay_bootstrap_arm_failed");return;}
                x.hostBootstrapped=true;
            }
            x.phase=LoadPhase::Resuming;s.state="waiting_for_resume_ack";x.nextSend=0;
        }
    }else if(x.phase==LoadPhase::Loading){
        if(!s.loadRequested){
            if(!ownersIdle&&!LeavesCopyHere()){FailLoad("native_owners_not_quiescent_at_commit");return;}
            if(CharacterSpawnGeneration()!=x.beforeGeneration||!IdentityStillMatches()){FailLoad("local_identity_or_generation_changed_before_commit");return;}
            // One load: the friend's switch waits for what the host's level keeps, written in the frame of the host's own switch.
            if(x.transition.cycle&&x.transition.state&&!IsHost()&&!x.shadow.received){
                if(!ShadowMayGo(now)){if(int32_t(now-x.nextSend)>=0){x.nextSend=now+RetryMs;SendPhase();}return;}
                StateDiffersHere("the host's state did not come in time");return;}
            if(x.transition.cycle&&x.transition.state&&!IsHost()&&x.shadow.restores){StateDiffersHere("the host's game restores its last visit to this level");return;}
            // A configured mission save / captured file: stage this endpoint's
            // own verified source bytes as the image its CHSV01 slot read
            // receives, exactly as a client's transferred checkpoint.
            // A level switch reads no slot: the session's first save is not staged again for it (the host's game stopped there with
            // "configured_checkpoint_changed_before_load" when it had begun with a mission save).
            if(x.selfServe&&!x.transition.cycle&&!x.receive.staged&&!x.selfStaged){
                std::vector<uint8_t> bytes;lw::Digest digest{};
                const char* read=CheckpointImageRead(bytes,digest);
                if(std::strcmp(read,"verified")||digest!=x.identity.checkpoint){FailLoad("configured_checkpoint_changed_before_load_restart_required");return;}
                if(!GuardForeignSave()){FailLoad("campaign_saves_not_protected_restart_required");return;}
                if(Config::Get().sessionSaves)save_guard::SessionBegin(bytes.data(),bytes.size());
                const char* staged=CheckpointTransferStage(x.identity,std::move(bytes));
                if(std::strcmp(staged,"staged")){FailLoad(staged);return;}
                x.selfStaged=true;s.sourceState="own_source_staged";
            }
            // Prime exact next-generation native ownership before the loader
            // can run any fresh actor's first decision/damage callback. The
            // explicit offline loader replay does not admit gameplay peers.
            if(!x.replayMode&&(x.beforeGeneration==UINT32_MAX||
               !Session::Get().BeginGameplayBootstrap(s.host,s.hostNonce,s.clientNonce,s.sequence,x.beforeGeneration+1))){
                FailLoad("native_gameplay_bootstrap_arm_failed");return;
            }
            if(!CommitCatalogLoad())GoWithoutCatalogs("load barrier");
            if(x.transition.cycle){
                // A carried level transition: no checkpoint. The destination's manifest becomes the
                // active level (every channel is retired), and both endpoints request the same native
                // switch SwitchLevel.trigger requests (the host's own exit was held at 39A650).
                auto& t=x.transition;
                if(!t.target||!level_transition_native::Activate(*t.target)){
                    FailLoad("level_transition_manifest_activation_refused_restart_required");return;}
                if(t.state&&IsHost())level_transition_native::StateCapture();
                const char* queued=level_transition_native::Switch(t.name);
                if(std::strcmp(queued,"switch_queued")){FailLoad(queued);return;}
                t.switchQueued=true;t.switched=now;s.transitionState="switching";
                x.processConsumed=true;++s.nativeLoadCount;
                if(s.catalogCommitted)x.lastCatalogSerial=x.catalogReservation.retiredSerial;
                s.loadRequested=true;
                AIMP_INFO("multiplayer load: level transition: %s is the active level; native switch to '%s' queued, generation %u -> %u",
                    t.target->level,t.name,x.beforeGeneration,x.beforeGeneration+1);
            }else{
            // A transferred host checkpoint must reach exactly this native read.
            if((x.receive.staged||x.selfStaged)&&(x.beforeGeneration==UINT32_MAX||!CheckpointTransferArmLoad(x.beforeGeneration,x.beforeGeneration+1,x.slot))){
                FailLoad("transferred_checkpoint_native_read_arm_failed_restart_required");return;}
            // Both PCs restore identical pool contents from the checkpoint; the
            // agreed seed makes the rng identical too, before any load-time roll.
            // A missing hook only costs loot agreement, never the session.
            x.lootArmed=s.lootSeedArmed=LootSeedArm(x.lootSeed,x.beforeGeneration,x.beforeGeneration+1);
            if(!x.lootArmed)AIMP_WARN("multiplayer load: loot seed %08X not armed (no pool restore hook); load-time loot rolls may differ between the PCs",x.lootSeed);
            // Commit is a once-only native consumer. Resends never invoke it again.
            // The cycle's pinned slot: the host's newest CHSV (its own bytes), or
            // on a client the file whose native read the transfer substitutes.
            ArrivalCoverLoadStarts();   // the world that goes ran no more ([net] arrival_cover); the load needs it running, as ever
            if(x.hostStays)level_transition_native::WatchFade();   // every world out of the host's image: a game just started joins in the dark as well
            const char* result=CheckpointLoadSlot(x.slot);x.processConsumed=true;++s.nativeLoadCount;
            if(s.catalogCommitted)x.lastCatalogSerial=x.catalogReservation.retiredSerial;
            if(std::strcmp(result,"native_load_requested")){FailLoad(result);return;}
            s.loadRequested=true;
            if(x.selfStaged){s.sourceState="native_load_armed_with_own_source";
                AIMP_INFO("multiplayer load: native %s load dispatched; generation %u -> %u must read the configured checkpoint %s",
                    checkpoint_slot::FileName(x.slot),x.beforeGeneration,x.beforeGeneration+1,s.checkpointSource);}
            if(x.receive.staged){s.transferState="native_load_armed_with_host_checkpoint";
                AIMP_INFO("checkpoint transfer: native %s load dispatched; generation %u -> %u must read the host checkpoint sha256=%s",
                    checkpoint_slot::FileName(x.slot),x.beforeGeneration,x.beforeGeneration+1,s.transferSha256);}
            }
        }
        if(x.transition.cycle&&x.transition.switchQueued&&!x.localLoaded&&CharacterSpawnGeneration()==x.beforeGeneration){
            // The queued switch runs in the next frame trigger phase; a refusal there ends the session.
            const char* state=level_transition_native::SwitchState();
            if(!std::strncmp(state,"failed",6)){s.transitionState=state;FailLoad("level_transition_native_switch_failed_restart_required");return;}
        }
        if(uint32_t(now-x.started)>loadWindow){FailLoad("native_load_timeout_restart_required");return;}
        const auto generation=CharacterSpawnGeneration();const bool oneLoad=x.transition.cycle&&x.transition.state;
        if(oneLoad&&IsHost())ShadowHostTick();
        // The copy left behind is given up here, in the new world (Session::TickPartnerRest); nobody is admitted before. That is all it waits for: the next
        // admission holds this world's NPCs already, so "nothing native is held" never came and it took 40 s more.
        if(LeavesCopyHere()&&generation&&generation!=x.beforeGeneration&&!restartRequired)x.transition.abandoned=false;
        if(!x.localLoaded&&generation&&generation!=x.beforeGeneration&&!LeavesCopyHere()&&int32_t(now-x.nextReady)>=0){
            x.nextReady=oneLoad?now:now+250;
            // A client joining a host's running world first stands where the host
            // chose beside itself (game/join_arrival.h), not inside the host as the
            // image has it. Otherwise (twin testbed only) an optional fixed-point
            // arrival placement. Both run here, before Loaded/Resume, so no remote
            // player exists yet. The admission skew knob (net/admission_skew.h, load
            // stage) reports a slower level load the same way; it and the twin
            // placement are inert outside AIMP_TWIN.
            // (A host-stays load never runs the twin placement: a host that chose no
            // point must show as such, not be masked by a staged twin arrival.)
            const bool joining=x.hostStays&&!IsHost();
            const auto rule=joining||oneLoad?roster_settle::Rule::Quick:roster_settle::Rule::Full;   // the admission waits for the full second still
            // [net] arrival_spread (both load): the host's point beside itself, once it loaded too, in place of
            // the twin placement unless the twin testbed configured one ([twin] arrival keeps its scenarios).
            const bool spreading=!joining&&x.spread&&!IsHost()&&!twin::ArrivalConfigured();
            // One load, the friend: it goes to its place while its list of NPCs is still settling; neither waits for the other.
            const bool deciding=oneLoad&&!IsHost(),stands=!deciding||StateArrivalReady(generation,now);
            if(deciding)StateReads(now);
            if(CheckpointWorldSettled(generation,rule)&&(deciding||(joining?JoinArrivalClientReady(generation):
                                                  spreading?SpreadArrivalReady(generation,now):twin::ArrivalReady(generation)))&&
               twin::StartHealthReady(generation)&&
               admission_skew::Gate(admission_skew::Stage::Load,true,(s.hostNonce^s.clientNonce)+generation,now)){
                if(!IdentityStillMatches()){FailLoad("checkpoint_changed_during_native_load");return;}
                if(deciding&&!StateDecides(now)){
                    if(x.phase==LoadPhase::Loading&&int32_t(now-x.nextSend)>=0)x.nextSend=now+RetryMs;
                    return;}
                if(!stands||!CarriedCatalogsReady(generation,now))return;
                if(oneLoad&&IsHost()&&WorldElsewhere()){StateDiffersHere("this game came out in another level");return;}
                if(oneLoad&&IsHost())ShadowHostArrived();
                if(x.selfStaged){
                    // The new world must come from the configured source, not
                    // from the slot file the native load names.
                    if(!CheckpointTransferLoadFinish(generation)){
                        FailLoad("configured_checkpoint_native_read_unproved_restart_required");return;}
                    x.selfStaged=false;s.sourceServed=true;s.sourceState="native_world_ready_with_own_source";
                    AIMP_INFO("multiplayer load: native world ready in generation %u from the configured checkpoint %s "
                        "(served to the %s read; memory only, nothing written)",generation,s.checkpointSource,checkpoint_slot::FileName(x.slot));
                }
                if(x.receive.staged){
                    // The new world must come from the served read, not from
                    // this account's own save.
                    if(!CheckpointTransferLoadFinish(generation)){
                        FailLoad("transferred_checkpoint_native_read_unproved_restart_required");return;}
                    x.receive.staged=false;s.transferNativeServed=true;s.transferState="native_world_ready_with_host_checkpoint";
                    AIMP_INFO("checkpoint transfer: native world ready in generation %u from the host checkpoint sha256=%s; "
                        "transferred image released (memory only, nothing written)",generation,s.transferSha256);
                }
                if(x.lootArmed){
                    x.lootArmed=false;s.lootSeedApplied=LootSeedFinish(generation);
                    if(s.lootSeedApplied)AIMP_INFO("multiplayer load: loot seed %08X written after the native pool restore (generation %u)",x.lootSeed,generation);
                    else AIMP_WARN("multiplayer load: loot seed %08X not applied in generation %u: %s; load-time loot rolls may differ between the PCs",
                        x.lootSeed,generation,LootSeedRead().reason);
                }
                x.localLoaded=true;s.generation=generation;x.nextSend=0;
                CheckpointWorldEnteredTogether(oneLoad||joining?generation:0);      // out of the host's image: every NPC of it came with the load
                if(x.transition.image&&!IsHost())LoadWaitLevelEntered();
                if(x.transition.cycle&&x.transition.active){
                    s.transitionSwitchMs=now-x.transition.switched;s.transitionState="loaded";
                    AIMP_INFO("multiplayer load: level transition: '%s' loaded in generation %u, %u ms after the switch",
                        x.transition.name,generation,s.transitionSwitchMs);
                }
            }
        }
        if(x.localLoaded&&generation!=s.generation){FailLoad("local_generation_changed_restart_required");return;}
        if(x.localLoaded&&x.lostWhileLoading){
            x.lostWhileLoading=false;x.phase=LoadPhase::Playing;
            if(!LoadChannelRetry("the_host_ended_this_attempt")){x.phase=LoadPhase::Loading;FailLoad("peer_aborted_restart_required",false);}
            return;}
        if(IsHost()&&x.localLoaded&&x.peerLoaded){x.phase=LoadPhase::Resuming;s.state="waiting_for_resume_ack";x.nextSend=0;}
    }
    StateLate(now);WorldTick(now);
    if(x.phase==LoadPhase::Playing||x.phase==LoadPhase::Resuming){
        // Only a native LOAD replaces this world: the save manager's load
        // state (0x10, set solely by 78C910) or a generation change. A save
        // terminal, a scripted checkpoint, a PROGRESSION/settings write or a
        // save dialog keeps the manager "busy" (77B630) too, but never ends
        // the session any more (game/checkpoint_state.h).
        const auto checkpoint=CheckpointRead();
        x.saves.Observe(checkpoint.valid?checkpoint.activity:checkpoint_state::Activity::Idle);
        s.saveActivity=checkpoint_state::Name(x.saves.last);
        if(x.saves.saves!=s.nativeSavesSeen){s.nativeSavesSeen=x.saves.saves;
            AIMP_INFO("multiplayer load: native save #%u while playing (save manager state 0x%X, requests %u/%u/%u/%u); session continues",
                x.saves.saves,checkpoint.raw.state,checkpoint.raw.saveRequest,checkpoint.raw.progressionRequest,
                checkpoint.raw.progressionStatsRequest,checkpoint.raw.settingsRequest);}
        s.nativeLoadsSeen=x.saves.loads;
        if(CharacterSpawnGeneration()!=s.generation||!checkpoint.valid||checkpoint.LoadInFlight()){
            FailLoad("uncoordinated_local_load_restart_required");return;
        }
    }
    if(int32_t(now-x.nextSend)>=0){x.nextSend=now+RetryMs;SendPhase();}
}
const char* LoadChannelReplayStart(){
    auto& x=loadStorage;if(x.stats.replayActive)return "already_running";
    if(!LoadReplayOffline())return "requires_offline_no_alpha_lobby_or_peers";
    if(x.stats.enabled)return "load_channel_enabled_stop_first";
    if(!CanBeginLoadCycle())return x.poisoned||x.stats.restartRequired?"process_restart_required":"requires_completed_native_player_retirement_for_reload";
    const auto from=CharacterSpawnGeneration();const auto checkpoint=CheckpointRead();
    if(!from||from==0xffffffffu||!checkpoint.valid||!checkpoint.catalogReady||checkpoint.busy||checkpoint.pending)return "native_world_not_idle";
    // The offline barrier replays this account's own checkpoint: no transfer.
    const char* result=EnableLoad(false);if(std::strcmp(result,"armed"))return result;
    x.replayMode=true;x.stats.replayActive=true;x.stats.replayState="pending_native_owner_check";
    x.stats.replayFromGeneration=from;x.replayStarted=GetTickCount();x.replayHostNonce=LoadNonce();
    return "started_offline_native_load_barrier";
}
const char* LoadChannelReplayStop(){
    auto& x=loadStorage;if(!x.stats.replayActive)return "not_running";
    const bool committed=x.stats.loadRequested||x.committed||x.stats.catalogCommitted;
    FinishLoadReplay(committed?"stopped_after_native_commit_restart_required":"stopped_before_native_commit");
    return committed?"native_load_cannot_be_undone_restart_required":"stopped_before_native_commit";
}
void LoadChannelLocalTick(bool ownersIdle,bool restartRequired,bool networkActive){
    auto& x=loadStorage;if(!x.stats.replayActive)return;
    x.stats.replayElapsedMs=GetTickCount()-x.replayStarted;
    if(networkActive||!LoadReplayOffline()){FinishLoadReplay("aborted_network_became_active");return;}
    if(restartRequired){x.stats.restartRequired=true;FinishLoadReplay("native_contexts_require_process_restart");return;}
    if(!ownersIdle){FinishLoadReplay("native_owners_not_quiescent");return;}
    if(x.stats.replayElapsedMs>=LoadReplayWindowMs){FinishLoadReplay("local_native_load_deadline_restart_required");return;}
    // The shared parser has already committed by the time the native consumer
    // runs. Its phase/current-generation guards are identical to Steam ingress.
    x.replayInsideTick=true;const uint64_t admitted=LoadReplayHost;
    LoadChannelTick(LoadReplayHost,&admitted,1,ownersIdle,restartRequired);x.replayInsideTick=false;
    if(x.phase==LoadPhase::Failed){FinishLoadReplay(x.stats.state);return;}
    x.stats.replayNativeRequested=x.stats.loadRequested;x.stats.replayWorldReady=x.localLoaded;
    if(x.localLoaded)x.stats.replayLoadedGeneration=x.stats.generation;
    if(!ConsumeLoadReplayOutbound()){FinishLoadReplay("synthetic_host_protocol_failed");return;}
    if(!x.stats.replayActive)return;
    x.stats.replayState=x.stats.state;
    // Retransmit actual encoded Commit frames to exercise duplicate handling
    // while the real asynchronous load/readback runs. No native calls here.
    if(x.replayHostPhase==ReplayHostPhase::Loaded&&int32_t(GetTickCount()-x.replayNextCommit)>=0){
        x.replayNextCommit=GetTickCount()+RetryMs;InjectLoadReplay(lw::Kind::Commit,1);
    }
}
}
