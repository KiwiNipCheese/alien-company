#include "net/door_channel.h"
#include "net/door_wire.h"
#include "net/door_apply.h"
#include "net/door_request.h"
#include "net/door_recording.h"
#include "net/door_retry.h"
#include "net/player_channel.h"
#include "net/frame_window.h"
#include "net/transport.h"
#include "net/load_channel.h"
#include "game/door_trace.h"
#include "game/door_catalog.h"
#include "game/access_catalog.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include <cmath>
#include "game/native_health_sync.h"
#include "game/checkpoint_control.h"
#include "game/tech_comms_scope.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <cstring>
#include <fstream>
#include <string>
#include <sstream>
#include <iomanip>
#include <map>

namespace aimp {namespace {
// Owner: Session/Present thread, including agent commands. No native methods
// are called by receive; engine application goes through DoorRequestPath.
constexpr uint32_t ReadyMagic=0x31515244,AckMagic=0x31415244;
constexpr unsigned HandshakeBytes=72;
constexpr unsigned Protocol=2;
// The active level's canonical COMMANDS.PAK digest (game/level_scope.h): door epochs and handshakes.
const level_scope::Digest& Manifest(){return level_scope::ActiveCanonical();}
entity_path::Path Target(){entity_path::Path p;p.count=6;p.ids={0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xEFB85693,0xB4A90731,0x11C160BD};return p;}
uint64_t Nonce(){LARGE_INTEGER n;QueryPerformanceCounter(&n);static uint64_t serial=0;return (uint64_t(n.QuadPart)^(uint64_t(GetCurrentProcessId())<<32)^(++serial<<16))|1;}
struct Peer {door_request::Packet lastRequest,lastOutcome;bool outcomeReady=false;
    // lastRequest is not answered yet: the door moves, another door is being worked, or the friend's copy cannot back it now.
    bool waiting=false,waited=false;uint32_t waitSince=0;door_request::Reason waitWhy=door_request::Reason::None;
    uint32_t outcomeUntil=0,nextOutcome=0;uint64_t id=0,nonce=0;std::array<uint64_t,door_catalog::Capacity> sentRevision{};uint32_t refreshAt=0;};
struct LocalDoor {uint64_t revision=0;bool known=false,open=false,locked=false;};
constexpr uint64_t ReplayAuthority=0xD00D000000000001ull; // Never a Steam peer.
constexpr uint32_t ReplayWindowMs=15000,ReplayOppositeWindowMs=6000;
struct Replay {bool active=false,injecting=false,restoring=false;uint32_t started=0,oppositeAt=0;DoorPathSnapshot original;};
struct HostRequest {bool pending=false,byPosition=false;uint64_t peer=0,transaction=0;uint32_t started=0;door_request::Packet packet;DoorPathSnapshot identity;};
struct ClientRequest {bool pending=false,sent=false,accepted=false;uint32_t started=0,retryAt=0;door_request::Packet packet;};
struct ChannelStorage {
    HostRequest hostRequest;ClientRequest clientRequest;uint64_t nextRequestId=0;
    Peer peers[4];DoorChannelSnapshot stats;uint32_t generation=0,nextHello=0,nextPoll=0;
    uint64_t localNonce=0,challenge=0,revision=0;std::array<LocalDoor,door_catalog::Capacity> localDoors{};
    door_apply::Consumer consumer;door_wire::Epoch remoteEpoch;Replay replay;
    std::array<door_retry::Slot,door_catalog::Capacity> retry{};       // client: net/door_retry.h
    std::array<uint8_t,door_catalog::Capacity> twinRefused{};          // host: [debug] door_request_refusals
};
ChannelStorage storage;
struct Stream {
    DoorChannelReplaySnapshot status;door_recording::Source source;std::ofstream output;
    std::string file;uint32_t generation=0,preparedAt=0,nextCapture=0;
    uint64_t peer=0,peerEpoch=0,localEpoch=0;uintptr_t body=0;uint32_t actor=0,peerGeneration=0;
    uint64_t revision=0;size_t cursor=0;
    std::array<DoorPathSnapshot,door_catalog::Capacity> identities{};
    std::array<door_wire::State,door_catalog::Capacity> latest{};
    std::array<uint32_t,door_catalog::Capacity> refreshed{};
    struct Applied {door_wire::State state;DoorPathSnapshot native;uint32_t sourceAt=0,observedAt=0;};
    std::array<Applied,door_catalog::Capacity> receipts{};
    std::vector<Applied> receiptHistory;
    std::map<uint64_t,uint32_t> deliveredAt;
    std::array<uint32_t,door_catalog::Capacity> latestAt{};
    std::array<bool,door_catalog::Capacity> capturedSettled{};
};
Stream stream;
constexpr uint64_t PlayerReplayPeer=0xfffffffffffffffeULL;
std::atomic<uint32_t> clientOwnedGeneration{0},bootstrapClientGeneration{0},hostRequestGeneration{0};
std::atomic<uint64_t> hostRequestLease{0};
std::atomic<uint32_t> worldApplyGeneration{0};std::atomic<uint64_t> worldApplyLease{0};
std::atomic<unsigned> twinRefusalsPerDoor{0};
// Client: what the host's last state of each door said (DoorChannelHostWantsOpen, DoorChannelMayPredict).
enum HostDoor:uint8_t {HostUnknown=0,HostShut=1,HostLocked=2,HostOpen=3};
std::atomic<uint8_t> hostDoor[door_catalog::Capacity]{};
// Client: doors the friend's own game opened without waiting for the host. Such a door is not shut again while the host is being
// asked; if the host has not opened its own by PredictMs, or said no, this one goes back to the host's state and waits like before.
constexpr uint32_t PredictMs=6000,PredictAgainMs=500,PredictBlockMs=5000;
std::atomic<uint32_t> predictedAt[door_catalog::Capacity]{},predictBlocked[door_catalog::Capacity]{};
uint32_t predictAgainAt[door_catalog::Capacity]{};
bool Predicted(unsigned i,uint32_t now){const auto at=predictedAt[i].load(std::memory_order_acquire);return at&&int32_t(now-at)<int32_t(PredictMs);}
void ClearHostOpen(){for(auto& d:hostDoor)d.store(HostUnknown,std::memory_order_release);
    for(unsigned i=0;i<door_catalog::Capacity;++i){predictedAt[i].store(0);predictBlocked[i].store(0);predictAgainAt[i]=0;}}
// How long the host keeps a friend's request it cannot serve at this moment. The client gives a request up after 5 s: the
// answer has to be there first. QueueMs: how long an open waits on the client behind another door's request.
constexpr uint32_t RequestHoldMs=3000,QueueMs=2000;
// A door that stays shut is asked for again and again: the same refusal is one line every 5 s.
struct LastLine {int door=-1;door_request::Reason reason=door_request::Reason::None;uint32_t at=0;unsigned held=0;};
LastLine hostLine,clientLine,skipLine;
bool Say(LastLine& l,int door,door_request::Reason reason,uint32_t now,unsigned& more){
    if(l.door==door&&l.reason==reason&&now-l.at<5000){++l.held;return false;}
    more=l.door==door&&l.reason==reason?l.held:0;l={door,reason,now,0};return true;
}
struct CapturedRequest {uint32_t generation=0,capturedMs=0;entity_path::Path path;bool force=false,retry=false,predicted=false;};
SRWLOCK captureLock=SRWLOCK_INIT;CapturedRequest captured[16];unsigned captureHead=0,captureCount=0;
void ClearCaptured(){AcquireSRWLockExclusive(&captureLock);captureHead=captureCount=0;ReleaseSRWLockExclusive(&captureLock);}
bool PopCaptured(CapturedRequest& out){AcquireSRWLockExclusive(&captureLock);const bool any=captureCount!=0;
    if(any){out=captured[captureHead];captureHead=(captureHead+1)%16;--captureCount;}ReleaseSRWLockExclusive(&captureLock);return any;}

auto& peers=storage.peers;auto& stats=storage.stats;auto& generation=storage.generation;
auto& nextHello=storage.nextHello;auto& nextPoll=storage.nextPoll;auto& localNonce=storage.localNonce;
auto& challenge=storage.challenge;auto& revision=storage.revision;auto& localDoors=storage.localDoors;
auto& consumer=storage.consumer;auto& remoteEpoch=storage.remoteEpoch;
auto& replay=storage.replay;
struct NativeDoor {
    bool Cancel(){return DoorCancelPending();}
    bool Flags(const entity_path::Path& path,uint32_t& flags){
        if(stream.status.prepared){const auto i=door_catalog::Index(path);DoorPathSnapshot current;
            if(i<0||!DoorPathRead(path,current)||current.generation!=stream.generation||
               current.entity!=stream.identities[i].entity||current.allocation!=stream.identities[i].allocation)return false;
            flags=current.flags;return true;}
        if(!replay.active)return DoorPathFlags(path,flags);
        DoorPathSnapshot current;
        if(!DoorPathRead(path,current)||current.generation!=replay.original.generation||
           current.entity!=replay.original.entity||current.allocation!=replay.original.allocation)return false;
        flags=current.flags;return true;
    }
    // The host's state says shut and unlocked, this door is open: not shut while the friend's own open is ahead of the host, nor on the
    // friend in an iris (the host holds its own for the friend's place, which it knows a round trip late). Then it is the friend's open
    // again: the host is asked, and after PredictMs without it the door goes back all the same.
    bool Keeps(const entity_path::Path& path){
        const auto i=door_catalog::Index(path);const auto now=GetTickCount();if(i<0)return false;if(Predicted(unsigned(i),now))return true;
        if(predictedAt[i].load(std::memory_order_acquire))return false;   // its time is over and the tick has not taken it back yet: not begun anew
        const auto blocked=predictBlocked[i].load(std::memory_order_acquire);
        if(replay.active||stream.status.prepared||!Config::Get().doorPredict||(blocked&&int32_t(now-blocked)<0)||!DoorOwnPlayerInWay(generation,path))return false;
        predictedAt[i].store(now|1,std::memory_order_release);predictAgainAt[i]=now|1;++stats.keptOpen;
        AIMP_INFO("door sync: iris %d stays open here, this player is in its way; the host is asked",i);return true;}
    bool Queued(){const auto status=DoorOpenRead(generation);
        return status.state&&(!strncmp(status.state,"queued_",7)||!strcmp(status.state,"checking_native_context"));}
    door_apply::Submit Apply(uint32_t load,const entity_path::Path& path,DoorOperation operation){
        // Local replay may exercise aperture only. A script locking this door
        // between the tick guard and dispatch can never cause an unlock.
        if(replay.active&&(operation==DoorOperation::Lock||operation==DoorOperation::Unlock))return door_apply::Submit::Refused;
        const auto lease=worldApplyLease.load(std::memory_order_acquire);DoorPathSnapshot pin;
        if(!replay.active&&(!lease||!DoorPathRead(path,pin)||pin.generation!=load))return door_apply::Submit::Refused;
        if(stream.status.prepared){const auto i=door_catalog::Index(path);if(i<0||pin.entity!=stream.identities[i].entity||pin.allocation!=stream.identities[i].allocation)return door_apply::Submit::Refused;}
        const auto result=replay.active?DoorApplyOperation(load,path,operation,replay.original.entity,replay.original.allocation):
            DoorApplyAuthoritativeOperation(load,lease,path,operation,pin.entity,pin.allocation);
        if(!strcmp(result,"queued")){if(stream.status.prepared)++stream.status.nativeQueued;return door_apply::Submit::Queued;}
        return !strcmp(result,"open_already_pending")?door_apply::Submit::Busy:door_apply::Submit::Refused;
    }
} nativeDoor;
bool Contains(const uint64_t* ids,unsigned count,uint64_t id){for(unsigned i=0;i<count;++i)if(ids[i]==id)return true;return false;}
door_wire::Epoch Epoch(uint64_t hostNonce,uint64_t clientNonce,uint64_t load){return {(hostNonce^(clientNonce<<1))|1,load,Manifest()};}
void MakeHandshake(uint8_t (&bytes)[HandshakeBytes],uint32_t magic,uint64_t request,uint64_t clientNonce,uint64_t hostNonce,uint32_t hostGeneration){
    memset(bytes,0,sizeof(bytes));door_wire::Put(bytes,magic,4);door_wire::Put(bytes+4,Protocol,4);
    door_wire::Put(bytes+8,request,8);door_wire::Put(bytes+16,clientNonce,8);
    if(magic==AckMagic){door_wire::Put(bytes+24,hostNonce,8);door_wire::Put(bytes+32,hostGeneration,8);}
    memcpy(bytes+40,Manifest().data(),32);
}
void SendHandshake(uint64_t peer,uint32_t magic,uint64_t request,uint64_t clientNonce){
    uint8_t bytes[HandshakeBytes];MakeHandshake(bytes,magic,request,clientNonce,localNonce,generation);
    if(SteamTransport::Get().Send(peer,bytes,sizeof(bytes),P2PSend::Reliable))++stats.sent;
}
void ClearPending(){
    worldApplyLease.store(0,std::memory_order_release);worldApplyGeneration.store(0,std::memory_order_release);
    hostRequestLease.store(0,std::memory_order_release);hostRequestGeneration.store(0,std::memory_order_release);
    if(storage.hostRequest.pending)DoorCancelRequest(storage.hostRequest.transaction);
    storage.hostRequest={};storage.clientRequest={};storage.retry={};stats.requestPending=false;stats.requestState="idle";ClearCaptured();ClearHostOpen();
    clientOwnedGeneration.store(0,std::memory_order_release);consumer.Reset();consumer.DrainCancel(nativeDoor);DoorRetireUseSources();
}
void ArmVerifiedScope(){generation=CharacterSpawnGeneration();localNonce=Nonce();stats.enabled=true;}
bool RequestLoadMatches(const door_request::Packet& p){
    const auto load=LoadChannelRead();return load.enabled&&load.gameplayReady&&!load.restartRequired&&load.generation==generation&&
        load.host==stats.host&&p.hostLoadNonce==load.hostNonce&&p.clientLoadNonce==load.clientNonce&&p.loadSequence==load.sequence;
}
bool ObserveState(unsigned i,uint32_t flags){
    bool open=false,locked=false;if(!DoorDesiredState(flags,open,locked))return false;auto& local=localDoors[i];
    if(!local.known||open!=local.open||locked!=local.locked)local={++revision,true,open,locked};return true;
}
bool SendRequestPacket(uint64_t peer,const door_request::Packet& packet){
    uint8_t bytes[door_request::MaxBytes];const auto n=door_request::Encode(packet,bytes,sizeof(bytes));
    return n&&SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable);
}
void Outcome(Peer& peer,door_request::Result result,door_request::Reason reason=door_request::Reason::None,uint64_t resultRevision=0){
    peer.waiting=false;
    peer.lastOutcome=peer.lastRequest;peer.lastOutcome.kind=door_request::Kind::Outcome;
    peer.lastOutcome.result=result;peer.lastOutcome.reason=reason;peer.lastOutcome.resultRevision=resultRevision;peer.outcomeReady=true;
    const auto now=GetTickCount();peer.outcomeUntil=now+5000;peer.nextOutcome=now;
    stats.requestState=result==door_request::Result::Applied?"host_native_open_observed":"host_request_denied";
    if(result==door_request::Result::Applied){++stats.requestsApplied;return;}
    ++stats.requestsDenied;stats.lastReason=door_request::ReasonName(reason);
    const int index=door_catalog::Index(peer.lastRequest.path);uint32_t flags=0;DoorPathFlags(peer.lastRequest.path,flags);unsigned more=0;
    if(Say(hostLine,index,reason,now,more))
        AIMP_INFO("door sync: the friend's open of door %d not done (%s, forced=%d): %s; flags %08X, asked %u ms ago%s",index,door_request::ResultName(result),
            int(peer.lastRequest.force),stats.lastReason,flags,now-peer.waitSince,more?" (and the same before)":"");
}
uint64_t WorldLease(){
    if(!worldApplyLease.load(std::memory_order_acquire)){worldApplyGeneration.store(generation,std::memory_order_release);worldApplyLease.store(Nonce(),std::memory_order_release);}
    return worldApplyLease.load(std::memory_order_acquire);
}
// The friend's own place (its newest sample), when its copy here cannot answer for it: held by an animation or a grab,
// or left behind. The same reach as the native check of the copy (door_trace.cpp ProcessDoorVisit).
bool FriendStandsAt(uint64_t peer,const DoorPathSnapshot& door,bool force){
    const auto n=FullPlayerRemoteGetSnapshot();if(!n.bound||n.peerId!=peer||n.generation!=generation)return false;
    const float distance=DoorDistanceTo(door.entity,n.target);return distance>=0&&distance<=(force?4.0f:8.0f);
}
// Opens the door as the host's own world does, for a friend who stands at it.
bool OpenForFriend(Peer& peer,const DoorPathSnapshot& door,uint32_t now){
    const auto& packet=peer.lastRequest;if(!FriendStandsAt(peer.id,door,packet.force))return false;
    if(strcmp(DoorApplyAuthoritativeOperation(generation,WorldLease(),packet.path,packet.force?DoorOperation::OpenNow:DoorOperation::Open,door.entity,door.allocation),"queued"))return false;
    storage.hostRequest={true,true,peer.id,0,now,packet,door};stats.requestPending=true;stats.requestState="host_native_open_pending";
    ++stats.requestsByPosition;peer.waiting=false;
    AIMP_INFO("door sync: door %d opens for the friend by where it stands (its copy could not back the request)",door_catalog::Index(packet.path));
    return true;
}
// One look at a friend's request that has no answer yet. Every request gets one: opened, or why not.
void TryRequest(Peer& peer,uint32_t now){
    using door_request::Reason;using door_request::Result;
    if(!peer.waiting)return;const auto& packet=peer.lastRequest;
    const auto wait=[&](Reason why){peer.waitWhy=why;if(!peer.waited){peer.waited=true;++stats.requestsWaited;}
        if(now-peer.waitSince>=RequestHoldMs)Outcome(peer,Result::Denied,why);};
    const auto index=door_catalog::Index(packet.path);DoorPathSnapshot door;
    if(index<0||!access_catalog::Requestable(unsigned(index))){Outcome(peer,Result::Denied,Reason::NotRequestable);return;}
    if(!DoorPathRead(packet.path,door)||door.generation!=generation||!ObserveState(unsigned(index),door.flags)){wait(Reason::NotReadable);return;}
    // Any open needs the door shut; a forced one (brace, floor vent) may open a locked door.
    if(door.flags&0x10000||(!(door.flags&0x30000)&&(door.flags&0x20))){Outcome(peer,Result::Denied,Reason::AlreadyOpen);return;}
    if(!packet.force&&(door.flags&0x200)){Outcome(peer,Result::Denied,Reason::Locked);return;}
    if(door.flags&0x30000){wait(Reason::Moving);return;}
    // Twin fault: refused exactly where a copy that has not arrived yet is refused (the native open's range check).
    if(storage.twinRefused[index]<twinRefusalsPerDoor.load(std::memory_order_relaxed)){
        ++storage.twinRefused[index];++stats.twinRefused;
        AIMP_WARN("door sync: twin fault refused the friend's open %u of door %d (debug door_request_refusals)",unsigned(storage.twinRefused[index]),index);
        Outcome(peer,Result::Denied,Reason::TwinFault);return;
    }
    // The one native operation remains owned even if another valid request arrives.
    if(storage.hostRequest.pending){wait(Reason::Busy);return;}
    // The requester's movement lease: 250 ms at 20+ fps on both ends, wider by measured frame time and one
    // retransmission of the measured link (net/frame_window.h). Inside it the copy itself answers for the friend.
    uint32_t sourceAge=0;const auto window=PlayerChannelInteractionWindowMs();
    if(!PlayerChannelAdmitInteraction(peer.id,packet.playerEpoch,packet.capturedMs,packet.ageMs,now,&sourceAge,window)||sourceAge>=window){
        const auto n=FullPlayerRemoteGetSnapshot();
        if(OpenForFriend(peer,door,now))return;
        wait(n.pairedHeld||n.scriptedHeld||n.inputRevoked?Reason::CopyBusy:Reason::Late);return;
    }
    const auto transaction=Nonce();
    hostRequestGeneration.store(generation,std::memory_order_release);hostRequestLease.store(transaction,std::memory_order_release);
    // The native open accepts a deadline at most kLeaseMaxMs ahead (door_trace.cpp).
    const auto result=DoorApplyPeerRequest(generation,peer.id,packet.playerEpoch,transaction,transaction,packet.path,false,
        door.entity,door.allocation,door.flags,now+(std::min)(window-sourceAge,frame_window::kLeaseMaxMs),packet.force);
    if(!strcmp(result,"queued")){
        storage.hostRequest={true,false,peer.id,transaction,now,packet,door};peer.waiting=false;stats.requestPending=true;stats.requestState="host_native_open_pending";return;}
    hostRequestLease.store(0,std::memory_order_release);
    if(!strcmp(result,"open_already_pending")){wait(Reason::Busy);return;}
    if(!OpenForFriend(peer,door,now))Outcome(peer,Result::Denied,!strcmp(result,"outside_distance_limit")?Reason::TooFar:Reason::CopyBusy);
}
void ReceiveRequest(uint64_t sender,const door_request::Packet& packet,uint32_t now){
    Peer* peer=nullptr;for(auto& p:peers)if(p.id==sender&&p.nonce){peer=&p;break;}
    const auto admission=PlayerChannelAdmissionRead();
    // Of another load or another life of the friend: nobody waits for its answer any more.
    if(!peer||!(packet.epoch==Epoch(localNonce,peer->nonce,generation))||!RequestLoadMatches(packet)||
       packet.sourceGeneration!=admission.peerGeneration||packet.playerEpoch!=admission.peerEpoch){++stats.rejected;return;}
    if(packet.id<=peer->lastRequest.id){
        if(packet.id!=peer->lastRequest.id||!door_request::SameIntent(packet,peer->lastRequest)){++stats.rejected;return;}
        if(peer->outcomeReady)SendRequestPacket(sender,peer->lastOutcome);return;
    }
    peer->lastRequest=packet;peer->outcomeReady=false;++stats.requestsReceived;
    peer->waiting=true;peer->waited=false;peer->waitSince=now;peer->waitWhy=door_request::Reason::None;
    TryRequest(*peer,now);
}
// Host: a door with flag 80000 (the Array low vents) closes only through its own
// update/auto logic, which runs for occupants the host's game sees: the host's
// player, never the friend's copy (its PlayerTriggerBox ignores the copy). A vent
// the host opened for the friend (door_trace.cpp armAutoClose) would stay open on
// the host for good (flags 900C45A5 25 s after the friend left).
// Once it has been open FriendDoorCloseMs and neither player stands within
// FriendDoorClearM of it, the host closes it natively as the authority.
constexpr uint32_t FriendDoorCloseMs=5000;constexpr float FriendDoorClearM=2.5f;
uint32_t friendOpenedAt[door_catalog::Capacity]{};
// Signed: friendOpenedAt is stamped now|1, one ms AHEAD of an even `now` in the same tick. Unsigned, that read
// as 4294967295 ms open and the host closed a friend's door in the tick it opened it (door 43: "closed by the host (copy 3.00 m away, open 4294967295 ms)", the friend standing at its panel).
bool FriendDoorDue(uint32_t now,uint32_t openedAt){return int32_t(now-openedAt)>=int32_t(FriendDoorCloseMs);}
bool ReadFloats(uintptr_t at,float* out){__try{std::memcpy(out,reinterpret_cast<const void*>(at),12);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    for(unsigned k=0;k<3;++k)if(!std::isfinite(out[k])||std::fabs(out[k])>100000)return false;return true;}
bool ReadWord(uintptr_t at,uint32_t& out){__try{out=*reinterpret_cast<const uint32_t*>(at);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
float HorizontalTo(uintptr_t body,const float* door){float p[3];if(!body||!ReadFloats(body+0x70,p))return -1;
    const float dx=p[0]-door[0],dz=p[2]-door[2];return std::sqrt(dx*dx+dz*dz);}
void TickFriendDoors(uint32_t now){
    for(unsigned i=0;i<door_catalog::Count()&&i<door_catalog::Capacity;++i){if(!friendOpenedAt[i])continue;
        DoorPathSnapshot d;if(!DoorPathRead(door_catalog::Paths()[i],d)||d.generation!=generation){friendOpenedAt[i]=0;continue;}
        if((d.flags&0x40)&&!(d.flags&0x30000)){friendOpenedAt[i]=0;continue;}       // closed by itself
        if(d.flags&0x10000){friendOpenedAt[i]=now|1;continue;}                      // still opening: its time starts when it is open
        if(!(d.flags&0x20)||(d.flags&0x30000)||!FriendDoorDue(now,friendOpenedAt[i]))continue;
        uint32_t proxy=0;float door[3];if(!ReadWord(d.entity+0x28,proxy)||!proxy||!ReadFloats(proxy+0x40,door))continue;
        FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false))continue;
        const float copy=HorizontalTo(c.body,door),own=HorizontalTo(c.local,door);
        if(copy<0||copy<=FriendDoorClearM||(own>=0&&own<=FriendDoorClearM))continue;
        const auto result=DoorApplyAuthoritativeOperation(generation,WorldLease(),door_catalog::Paths()[i],DoorOperation::Close,d.entity,d.allocation);
        if(!strcmp(result,"queued")){AIMP_INFO("door sync: friend-opened door %u closed by the host (copy %.2f m away, open %u ms)",i,copy,now-friendOpenedAt[i]);friendOpenedAt[i]=0;}
        return;   // one native operation at a time
    }
}
// Client: re-send a friend's refused open of an occupant-less door while it stands there and the host's
// door is still shut (net/door_retry.h). A retry is a fresh capture: the same admission, packet and host
// decision as the friend's first open; at most one request of this client is in flight.
void TickRetries(uint32_t now,bool busy){
    for(unsigned i=0;i<door_catalog::Count()&&i<door_catalog::Capacity;++i){auto& slot=storage.retry[i];if(!slot.active)continue;
        const auto& path=door_catalog::Paths()[i];door_retry::Inputs in;in.busy=busy;door_wire::State desired;
        if(consumer.Desired(path,desired)){in.hostOpen=desired.open;in.hostLocked=desired.locked;}
        uint32_t flags=0;float distance=-1;in.inReach=DoorRetryEligible(generation,path,&flags,&distance);
        const unsigned attempts=slot.attempts;const uint32_t armedAt=slot.armedAt;
        const auto step=door_retry::Tick(slot,now,in);
        if(step==door_retry::Step::Done){   // once per arming
            AIMP_INFO("door gate: retry of door %u ended after %u attempt(s), %u ms (host open=%u locked=%u, here flags=%08X at %.2f m, %s)",
                i,unsigned(attempts),now-armedAt,unsigned(in.hostOpen),unsigned(in.hostLocked),flags,distance,in.inReach?"in reach":"out of reach");
            continue;
        }
        if(step!=door_retry::Step::Retry)continue;
        if(DoorChannelCaptureRequest(generation,path,false,now)){++stats.requestRetries;
            AIMP_INFO("door gate: retry %u of the friend's open of door %u (the host's door is still shut)",unsigned(slot.attempts),i);}
    }
}
void TickRequests(uint32_t now,bool host){
    if(host){
        auto& request=storage.hostRequest;
        if(request.pending){
            Peer* peer=nullptr;for(auto& p:peers)if(p.id==request.peer){peer=&p;break;}
            DoorPathSnapshot current;const auto report=DoorOpenRead(generation);
            door_request::Result result=door_request::Result::Pending;door_request::Reason reason=door_request::Reason::None;uint64_t resultRevision=0;
            if(!peer||!RequestLoadMatches(request.packet)||!DoorPathRead(request.packet.path,current)||
               current.generation!=request.identity.generation||current.entity!=request.identity.entity||current.allocation!=request.identity.allocation)
                {result=door_request::Result::Fault;reason=door_request::Reason::NotReadable;}
            else if(!request.byPosition&&report.transaction!=request.transaction){result=door_request::Result::Fault;reason=door_request::Reason::Busy;}
            else if(door_request::Begun(current.flags)||((request.byPosition||report.result==1)&&DoorWaitsForZone(current.flags))){   // whoever opened it: the copy in its sensor is as good
                const auto i=unsigned(door_catalog::Index(request.packet.path));ObserveState(i,current.flags);
                resultRevision=localDoors[i].revision;result=door_request::Result::Applied;
                if(current.flags&0x80000)friendOpenedAt[i]=now|1;   // see TickFriendDoors
            }else if(now-request.started>=5000){result=door_request::Result::Expired;reason=(current.flags&0x200)?door_request::Reason::Locked:door_request::Reason::NoResult;}
            else if(!request.byPosition&&report.state&&strncmp(report.state,"queued_",7)&&strcmp(report.state,"checking_native_context")&&
                    strcmp(report.state,"native_open_requested")&&strcmp(report.state,"native_force_open_requested")){
                result=door_request::Result::Denied;
                reason=!strcmp(report.state,"outside_distance_limit")?door_request::Reason::TooFar:!strcmp(report.state,"timed_out")||!strcmp(report.state,"identity_changed")?door_request::Reason::CopyBusy:door_request::Reason::Refused;
            }
            if(result!=door_request::Result::Pending)hostRequestLease.store(0,std::memory_order_release);
            if(result!=door_request::Result::Pending&&(request.byPosition||DoorCancelRequest(request.transaction))){
                // The copy was the obstacle, not the door: the friend's own place decides once more.
                const bool copyOnly=result==door_request::Result::Denied&&reason!=door_request::Reason::Refused;const auto door=request.identity;const auto id=request.packet.id;
                request={};stats.requestPending=false;
                // (A newer request took this one's place: the friend gave this one up.)
                if(peer&&peer->lastRequest.id==id&&!(copyOnly&&OpenForFriend(*peer,door,now)))Outcome(*peer,result,reason,resultRevision);
            }
        }
        for(auto& p:peers)if(p.id&&p.waiting)TryRequest(p,now);
        for(auto& p:peers)if(p.id&&p.outcomeReady&&int32_t(now-p.outcomeUntil)<0&&int32_t(now-p.nextOutcome)>=0){
            if(SendRequestPacket(p.id,p.lastOutcome))++stats.sent;p.nextOutcome=now+250;
        }
        return;
    }
    auto& request=storage.clientRequest;
    // A native use is captured in the update and handled at Present: up to a
    // frame old here (250 ms floor, net/frame_window.h).
    const auto sourceWindow=frame_window::SourceAge(250,frame_window::LocalFrameMs());
    TickRetries(now,request.pending);   // a due retry is captured here and sent below in the same tick
    // The friend's door is ahead and the host could not follow at that moment: asked again until the prediction ends.
    for(unsigned i=0;i<door_catalog::Count()&&i<door_catalog::Capacity;++i){const auto at=predictedAt[i].load(std::memory_order_acquire);if(!at)continue;
        const auto state=hostDoor[i].load(std::memory_order_acquire);
        if(state==HostOpen){predictedAt[i].store(0);predictAgainAt[i]=0;continue;}
        if(state==HostLocked||!Predicted(i,now)){
            predictedAt[i].store(0);predictAgainAt[i]=0;predictBlocked[i].store((now+PredictBlockMs)|1);++stats.predictionsLost;consumer.Recheck(door_catalog::Paths()[i],now);
            AIMP_INFO("door sync: door %u was opened here ahead of the host, and the host's %s: it shuts again",i,state==HostLocked?"is locked":"did not open");continue;}
        if(predictAgainAt[i]&&int32_t(now-predictAgainAt[i])>=0&&!request.pending){predictAgainAt[i]=0;if(DoorChannelCaptureRequest(generation,door_catalog::Paths()[i],false,now))++stats.requestRetries;}
    }
    // A served request does not hold the next door back.
    if(!request.pending||request.accepted){
        CapturedRequest source;while(PopCaptured(source)){
            ++stats.requestsCaptured;if(source.predicted)++stats.predicted;
            if(request.pending&&door_wire::SamePath(source.path,request.packet.path))continue;
            if(source.retry&&source.generation==generation){const auto i=door_catalog::Index(source.path);
                if(i>=0&&door_retry::Arm(storage.retry[i],now))++stats.retriesArmed;}
            // Not admission.physical: that says whether our copy of the PARTNER stands free. With the host at a terminal or in a grab it does
            // not, and the friend's opens never left this PC.
            const auto admission=PlayerChannelAdmissionRead();const auto load=LoadChannelRead();door_wire::State desired;
            if(source.generation!=generation||now-source.capturedMs>QueueMs||!admission.bound||admission.failed||admission.generation!=generation||
               !load.enabled||!load.gameplayReady||load.restartRequired||load.host!=stats.host||!remoteEpoch.Valid()||
               !consumer.Desired(source.path,desired)||(desired.locked&&!source.force)||desired.open){
                ++stats.requestsDenied;stats.requestState="source_not_admitted";
                const int index=door_catalog::Index(source.path);unsigned more=0;const bool known=consumer.Desired(source.path,desired);
                const auto why=known&&desired.open?door_request::Reason::AlreadyOpen:known&&desired.locked?door_request::Reason::Locked:door_request::Reason::Late;
                if(Say(skipLine,index,why,now,more))AIMP_INFO("door sync: our open of door %d not sent: %s",index,
                    why==door_request::Reason::AlreadyOpen?"the host's is open already, it is being opened here":why==door_request::Reason::Locked?"the host's is locked":"this game is not in the session's world yet, or the use is too old");
                if(why==door_request::Reason::Late&&index>=0&&Predicted(unsigned(index),now))predictAgainAt[index]=(now+PredictAgainMs)|1;   // opened here already: asked again
                continue;
            }
            door_request::Packet packet;packet.epoch=remoteEpoch;packet.id=++storage.nextRequestId;packet.path=source.path;
            packet.expectedRevision=desired.revision;packet.playerEpoch=admission.localEpoch;packet.sourceGeneration=generation;
            packet.hostLoadNonce=load.hostNonce;packet.clientLoadNonce=load.clientNonce;packet.loadSequence=load.sequence;packet.capturedMs=now-source.capturedMs>sourceWindow?now:source.capturedMs;packet.force=source.force;
            request={true,false,false,now,now,packet};stats.requestPending=true;stats.requestState="client_open_pending";break;
        }
    }
    if(!request.pending)return;
    const auto age=now-request.packet.capturedMs;
    if(!RequestLoadMatches(request.packet)||now-request.started>=5000){
        AIMP_INFO("door sync: our open of door %d got no result in %u ms (sent=%d, accepted by the host=%d)",door_catalog::Index(request.packet.path),now-request.started,int(request.sent),int(request.accepted));
        request={};stats.requestPending=false;stats.requestState="client_request_expired";++stats.requestsDenied;return;
    }
    if(request.accepted){
        // Seen open here, or the host's door has moved on since (it shut again): either way this request is over. Waiting for an
        // open door that was shut meanwhile held the one slot for 5 s (door 44).
        uint32_t flags=0;door_wire::State desired;const bool later=consumer.Desired(request.packet.path,desired)&&desired.revision>request.packet.resultRevision;
        if(later||(consumer.AppliedRevision(request.packet.path)>=request.packet.resultRevision&&DoorPathFlags(request.packet.path,flags)&&door_request::MatchesOutcome(request.packet,flags))){
            request={};stats.requestPending=false;stats.requestState="client_shared_open_observed";++stats.requestsApplied;
        }
    }else if(age<=sourceWindow&&int32_t(now-request.retryAt)>=0){
        request.packet.ageMs=uint16_t(age);if(SendRequestPacket(stats.host,request.packet)){request.sent=true;++stats.requestsSent;}
        request.retryAt=now+50;
    }
}
bool ReplayOffline(){const auto& cfg=Config::Get();return cfg.mode=="off"&&!cfg.lobbyEnabled&&!cfg.multiplayerAlpha&&
    SteamTransport::Get().Peers().empty()&&!LoadChannelRead().enabled;}
bool Settled(uint32_t flags,bool open){return !(flags&0x30200)&&(flags&0x60)==(open?0x20u:0x40u);}
void FinishReplay(const char* state,bool restored=false){
    replay.active=false;stats.replayActive=false;stats.replayState=state;stats.replayRestored=restored;
    DoorChannelReset();
    AIMP_INFO("door local replay: %s opposite=%u restored=%u source=%08X current=%08X elapsed=%ums",state,
        stats.replayOppositeObserved,unsigned(restored),stats.replayOriginalFlags,stats.replayCurrentFlags,stats.replayElapsedMs);
}
bool InjectReplay(const uint8_t* bytes,unsigned size){
    replay.injecting=true;const bool handled=DoorChannelReceive(ReplayAuthority,bytes,size);replay.injecting=false;return handled;
}
void ReplayDesired(bool original){
    door_wire::State state;state.epoch=remoteEpoch;state.path=Target();state.revision=original?2:1;
    const bool open=(replay.original.flags&0x20)!=0;state.open=original?open:!open;state.locked=false;
    uint8_t bytes[door_wire::MaxBytes];const auto size=door_wire::Encode(state,bytes,sizeof(bytes));
    if(size)InjectReplay(bytes,unsigned(size));
}
void RestoreReplay(){
    if(replay.restoring)return;
    replay.restoring=true;stats.replayState="restoring_original";ReplayDesired(true);
}
bool StreamScope(){const auto c=CheckpointRead();return ReplayOffline()&&c.valid&&!c.pending&&!c.busy&&c.currentSlot==1&&
    CharacterSpawnGeneration()&&level_scope::MatchesInstalled(ModuleDir());}
void StreamFail(const char* reason){
    stream.status.failed=true;stream.status.reason=reason;stream.status.prepared=stream.status.replaying=false;
    stream.status.baselineReady=false;if(stream.output.is_open())stream.output.close();stream.status.recording=false;
    DoorChannelReset();
}
bool StreamCurrent(){
    const auto p=PlayerChannelAdmissionRead();const auto r=PlayerChannelReplayRead();const auto n=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext c;
    const bool terminal=n.restartRequired&&!std::strcmp(n.reason,"player_death_restart_required")&&NativePlayerHealthTerminalDrainActive();
    return ReplayOffline()&&stream.generation==CharacterSpawnGeneration()&&(r.prepared||r.replaying||r.finished)&&!r.failed&&r.sourceStartMs==stream.status.sourceStartMs&&
        (!stream.status.replaying||!r.replaying||r.startedMs==stream.status.startedMs)&&
        p.bound&&(!p.failed||terminal)&&p.peer==stream.peer&&p.peerEpoch==stream.peerEpoch&&p.localEpoch==stream.localEpoch&&p.generation==stream.generation&&p.peerGeneration==stream.peerGeneration&&
        n.bound&&n.verified&&(n.active||terminal)&&(!n.restartRequired||terminal)&&n.peerId==stream.peer&&n.epoch==stream.peerEpoch&&
        n.generation==stream.generation&&n.actorId==stream.actor&&!n.nativeDestroyDispatched&&FullPlayerCopyContext(c,false)&&c.body==stream.body&&c.id==stream.actor&&c.generation==stream.generation;
}
bool ReadStream(door_recording::Source& source,std::string* path=nullptr){
    std::ifstream index(ModuleDir()+"\\aimp-agent\\door-recording.path");std::string name;std::getline(index,name);
    if(name.rfind("door-recording-",0)!=0||name.size()>100||name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.")!=std::string::npos)return false;
    const auto file=ModuleDir()+"\\aimp-agent\\"+name;std::ifstream in(file,std::ios::binary);
    if(!door_recording::Read(in,GetCurrentProcessId(),CharacterSpawnGeneration(),source))return false;
    if(path)*path=file;return true;
}
bool WriteStreamRow(const door_recording::Row& row){
    if(stream.source.rows.size()==door_recording::MaxRows)return false;
    uint8_t prefix[door_recording::PrefixBytes]{},bytes[door_wire::MaxBytes]{};const auto size=door_wire::Encode(row.state,bytes,sizeof(bytes));if(!size)return false;
    door_wire::Put(prefix,row.at,4);door_wire::Put(prefix+4,row.flags,4);door_wire::Put(prefix+8,size,2);prefix[10]=row.baseline?1:0;
    stream.output.write(reinterpret_cast<char*>(prefix),sizeof(prefix));stream.output.write(reinterpret_cast<char*>(bytes),size);
    if(!stream.output)return false;stream.source.rows.push_back(row);stream.status.rows=unsigned(stream.source.rows.size());return true;
}
bool CaptureStream(bool baseline,bool final){
    if(!ReplayOffline()||stream.generation!=CharacterSpawnGeneration()||GetTickCount()-stream.status.sourceStartMs>door_recording::LimitMs)return false;
    for(unsigned i=0;i<door_catalog::Count();++i){DoorPathSnapshot door;auto& identity=stream.identities[i];auto& previous=stream.latest[i];
        if(!DoorPathRead(door_catalog::Paths()[i],door)){
            // An observed incarnation cannot disappear and be silently relabelled.
            if(identity.entity)return false;continue;}
        if(door.generation!=stream.generation||(identity.entity&&(identity.entity!=door.entity||identity.allocation!=door.allocation)))return false;
        bool open=false,locked=false;const bool settled=door_recording::Settled(door.flags);
        if(!DoorDesiredState(door.flags,open,locked)||((baseline||final)&&!settled)){if(final&&previous.revision)return false;continue;}
        const auto now=GetTickCount();if(now-stream.status.sourceStartMs>door_recording::LimitMs||(baseline&&now-stream.status.sourceStartMs>250))return false;
        const bool changed=!previous.revision||previous.open!=open||previous.locked!=locked;
        if(!changed&&!final&&stream.capturedSettled[i]==settled&&now-stream.refreshed[i]<1000)continue;
        if(changed&&previous.revision)++stream.status.observedChanges;
        if(!previous.revision){++stream.source.paths;++stream.status.paths;if(baseline)++stream.source.baseline;identity=door;}
        door_recording::Row row;row.at=now-stream.status.sourceStartMs;row.flags=door.flags;row.baseline=baseline;
        row.state.epoch={stream.peerEpoch,stream.generation,Manifest()};row.state.path=door_catalog::Paths()[i];
        row.state.revision=changed?++stream.revision:previous.revision;row.state.open=open;row.state.locked=locked;
        if(!WriteStreamRow(row))return false;previous=row.state;stream.refreshed[i]=now;stream.capturedSettled[i]=settled;
    }
    stream.status.durationMs=GetTickCount()-stream.status.sourceStartMs;return stream.source.paths!=0;
}
bool InjectStream(const door_recording::Row& row){
    auto state=row.state;state.epoch=remoteEpoch;uint8_t bytes[door_wire::MaxBytes];const auto size=door_wire::Encode(state,bytes,sizeof(bytes));
    const auto rejected=stats.rejected;if(!size||!InjectReplay(bytes,unsigned(size))||stats.rejected!=rejected)return false;
    const auto index=door_catalog::Index(state.path);stream.latest[index]=state;stream.latestAt[index]=row.at;
    stream.deliveredAt[state.revision]=row.at;return true;
}
void RetainStreamReceipts(){
    door_wire::State state;uint32_t flags=0;if(!consumer.Completion(state,flags))return;
    const auto index=door_catalog::Index(state.path);if(index<0)return;auto& receipt=stream.receipts[index];
    if(receipt.state.revision>=state.revision)return;
    const auto source=stream.deliveredAt.find(state.revision);if(source==stream.deliveredAt.end()){StreamFail("door_replay_completion_without_ingress");return;}
    {
        // The consumer has completed its original native operation/readback.
        // Recheck the same pinned allocation and both settled result fields;
        // receiving/queueing a revision alone can never produce this receipt.
        if(!nativeDoor.Flags(state.path,flags)||!door_recording::Settled(flags)||
           state.open!=bool(flags&0x20)||state.locked!=bool(flags&0x200))return;
        // One immutable completion per recorded revision; the validated source
        // bounds storage. Never evict a completed action between status polls.
        if(stream.receiptHistory.size()>=stream.source.rows.size()||stream.receiptHistory.size()>=door_recording::MaxRows){StreamFail("door_replay_receipt_capacity");return;}
        receipt.state=state;receipt.native=stream.identities[index];receipt.native.flags=flags;
        receipt.sourceAt=source->second;receipt.observedAt=GetTickCount();
        stream.receiptHistory.push_back(receipt);
    }
    std::ostringstream out;out<<'[';bool comma=false;
    for(const auto& r:stream.receiptHistory){if(comma)out<<',';comma=true;
        out<<"{\"path\":\"";
        for(unsigned n=0;n<r.state.path.count;++n){if(n)out<<'/';out<<std::hex<<std::uppercase<<std::setw(8)<<std::setfill('0')<<r.state.path.ids[n];}
        out<<std::dec<<"\",\"generation\":"<<r.native.generation<<",\"entity\":"<<r.native.entity
           <<",\"allocation\":"<<r.native.allocation<<",\"revision\":"<<r.state.revision
           <<",\"sourceAtMs\":"<<r.sourceAt<<",\"observedAtMs\":"<<r.observedAt<<",\"flags\":"<<r.native.flags
           <<",\"open\":"<<(r.state.open?"true":"false")<<",\"locked\":"<<(r.state.locked?"true":"false")<<'}';
    }
    out<<']';stream.status.nativeReceipts=out.str();
}
bool StreamApplied(bool baseline){
    unsigned applied=0,required=0;
    for(unsigned i=0;i<door_catalog::Count();++i){const auto& state=stream.latest[i];if(!state.revision)continue;++required;uint32_t flags=0;
        if(!nativeDoor.Flags(state.path,flags)||!door_recording::Settled(flags)||state.open!=bool(flags&0x20)||state.locked!=bool(flags&0x200)||
            consumer.AppliedRevision(state.path)!=state.revision)continue;++applied;}
    stream.status.applied=applied;return required&&applied==required&&(!baseline||required==stream.source.baseline);
}
bool DrainStreamConsumer(uint32_t now,bool allowSubmit){
    for(unsigned i=0;i<door_catalog::Count();++i){const auto step=consumer.Tick(now,generation,nativeDoor,allowSubmit);
        if(step==door_apply::Step::Applied){++stats.applied;RetainStreamReceipts();if(stream.status.failed)return false;continue;}
        if(step==door_apply::Step::Expired){StreamFail("door_replay_native_readback_timeout");return false;}
        if(step==door_apply::Step::Refused)++stats.rejected;break;}
    return true;
}
void TickStream(){
    const auto now=GetTickCount();
    if(stream.status.recording&&int32_t(now-stream.nextCapture)>=0){stream.nextCapture=now+50;if(!CaptureStream(false,false))StreamFail("door_record_native_identity_or_write_failed");}
    if(!stream.status.prepared)return;
    if(!StreamCurrent()){StreamFail("door_replay_player_identity_changed");return;}
    if(DoorNativeReferencesFailed()){StreamFail("door_replay_native_reference_failed");return;}
    // Every recorded instance remains pinned, including paths whose first
    // observation occurs later than the initial baseline.
    for(unsigned i=0;i<door_catalog::Count();++i)if(stream.identities[i].entity){uint32_t flags=0;if(!nativeDoor.Flags(door_catalog::Paths()[i],flags)){StreamFail("door_replay_native_binding_changed");return;}}
    // Receive can replace a pending revision. First finish any operation whose
    // original native readback/reference drain is already complete, retaining
    // its original revision and source clock. This pass cannot submit work.
    if(!DrainStreamConsumer(now,false))return;
    if(stream.status.replaying){const auto elapsed=now-stream.status.startedMs;
        // Door payloads describe persistent desired state, not button events.
        // Coalesce delivery backlog per path, preserving the actual latest
        // captured revision/time; never invent an intermediate native receipt.
        const door_recording::Row* due[door_catalog::Capacity]{};
        while(stream.cursor<stream.source.rows.size()&&stream.source.rows[stream.cursor].at<=elapsed){const auto& row=stream.source.rows[stream.cursor++];const auto i=door_catalog::Index(row.state.path);
            if(due[i])++stream.status.coalesced;due[i]=&row;}
        for(auto row:due)if(row&&!InjectStream(*row)){StreamFail("door_replay_ingress_rejected");return;}
    }
    // Drain already matching baselines in one bounded pass. At most one native
    // mutation may be queued; its original trigger phase/readback remain async.
    if(!DrainStreamConsumer(now,true))return;
    if(!stream.status.replaying&&!stream.status.finished){
        stream.status.baselineReady=StreamApplied(true);
        if(stream.status.baselineReady)stream.status.reason="native_door_baseline_ready";
        else if(now-stream.preparedAt>=door_apply::Consumer::WindowMs)StreamFail("door_replay_baseline_timeout");
    }else if(stream.cursor==stream.source.rows.size()&&now-stream.status.startedMs>=stream.status.durationMs){
        if(StreamApplied(false)){stream.status.finished=true;stream.status.replaying=false;stream.status.reason="native_door_replay_complete";}
        else if(now-stream.status.startedMs>=stream.status.durationMs+door_apply::Consumer::WindowMs)StreamFail("door_replay_final_readback_timeout");
    }
}
}
void DoorChannelReset(){
    if(stream.status.prepared||stream.status.recording){stream.status.failed=true;stream.status.reason="door_stream_channel_reset";stream.status.prepared=stream.status.replaying=stream.status.recording=false;if(stream.output.is_open())stream.output.close();}
    if(replay.active){stats.replayActive=false;stats.replayRestored=false;stats.replayState="aborted_channel_reset";}
    replay.active=replay.injecting=false;
    stream.status.baselineReady=false;
    std::memset(friendOpenedAt,0,sizeof(friendOpenedAt));storage.twinRefused={};
    ClearPending();stats.enabled=false;stats.host=0;stats.observed=stats.pending=0;remoteEpoch={};for(auto& p:peers)p={};generation=0;localNonce=challenge=revision=0;localDoors={};nextHello=nextPoll=0;
}
const char* DoorChannelEnable(bool enabled){
    DoorChannelReset();if(!enabled)return "stopped";
    generation=CharacterSpawnGeneration();
    if(!generation||!DoorObservedCount(generation))return "no_doors_observed_this_load";
    if(!level_scope::MatchesInstalled(ModuleDir())){generation=0;return "door_manifest_mismatch";}
    ArmVerifiedScope();
    {const auto* level=active_level::Current().manifest;
    AIMP_INFO("door sync: enabled for this load; %u authored %s paths (%u resolved), 8m native guard",door_catalog::Count(),
        level&&level->level?level->level:"?",DoorObservedCount(generation));}
    return "armed";
}
DoorChannelSnapshot DoorChannelRead(){stats.pending=consumer.PendingCount();stats.animatingReleased=consumer.Released();stats.openedByForce=consumer.Forced();if(DoorNativeReferencesFailed())stats.requestState="native_use_reference_lifetime_changed_restart_required";return stats;}
bool DoorChannelAllowsLocalControl(){return !stats.enabled || (stats.host && stats.host==SteamTransport::Get().SelfSteamId());}
void DoorChannelBootstrapBegin(uint32_t load,bool client){bootstrapClientGeneration.store(client?load:0,std::memory_order_release);}
void DoorChannelBootstrapClear(){bootstrapClientGeneration.store(0,std::memory_order_release);}
bool DoorChannelAllowsNativeRequest(uint32_t load){return !load||(clientOwnedGeneration.load(std::memory_order_acquire)!=load&&bootstrapClientGeneration.load(std::memory_order_acquire)!=load);}
bool DoorChannelHostWantsOpen(uint32_t load,unsigned index){return load&&index<door_catalog::Capacity&&clientOwnedGeneration.load(std::memory_order_acquire)==load&&hostDoor[index].load(std::memory_order_acquire)==HostOpen;}
bool DoorChannelMayPredict(uint32_t load,unsigned index){
    if(!Config::Get().doorPredict||!load||index>=door_catalog::Capacity||clientOwnedGeneration.load(std::memory_order_acquire)!=load||
       hostDoor[index].load(std::memory_order_acquire)!=HostShut)return false;
    const auto blocked=predictBlocked[index].load(std::memory_order_acquire);return !blocked||int32_t(GetTickCount()-blocked)>=0;}
bool DoorChannelPeerRequestActive(uint64_t lease,uint32_t load){return lease&&load&&hostRequestLease.load(std::memory_order_acquire)==lease&&hostRequestGeneration.load(std::memory_order_acquire)==load;}
bool DoorChannelWorldApplyActive(uint64_t lease,uint32_t load){return lease&&load&&worldApplyLease.load(std::memory_order_acquire)==lease&&worldApplyGeneration.load(std::memory_order_acquire)==load;}
bool DoorChannelCaptureRequest(uint32_t load,const entity_path::Path& path,bool close,uint32_t capturedMs,bool force,bool retry,bool predicted){
    if(close||!load||DoorChannelAllowsNativeRequest(load)||!access_catalog::Requestable(path)||GetTickCount()-capturedMs>250)return false;
    AcquireSRWLockExclusive(&captureLock);bool accepted=captureCount<16;
    for(unsigned i=0;i<captureCount;++i)if(door_wire::SamePath(captured[(captureHead+i)%16].path,path)){accepted=false;break;}
    if(accepted){captured[(captureHead+captureCount)%16]={load,capturedMs,path,force,retry,predicted};++captureCount;}
    // Asked about already: it may open here all the same.
    ReleaseSRWLockExclusive(&captureLock);
    if(predicted){const auto i=door_catalog::Index(path);if(i<0)return false;predictedAt[i].store(GetTickCount()|1,std::memory_order_release);return true;}
    return accepted;
}
void DoorChannelTwinRefusals(unsigned perDoor){twinRefusalsPerDoor.store((std::min)(perDoor,8u),std::memory_order_relaxed);}
bool DoorChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4)return false;const auto magic=uint32_t(door_wire::Get(data,4));
    if(magic!=ReadyMagic&&magic!=AckMagic&&magic!=0x31524F44&&magic!=door_request::Magic)return false;
    // Only this scoped, synchronous ingress can present the synthetic host.
    // Even a real packet claiming that sender cannot join a local replay.
    if((replay.active||stream.status.prepared)&&(!replay.injecting||sender!=ReplayAuthority)){++stats.rejected;return true;}
    if(!stats.enabled||generation!=CharacterSpawnGeneration()){++stats.rejected;return true;}
    const auto self=SteamTransport::Get().SelfSteamId();
    if(magic==door_request::Magic){
        door_request::Packet packet;if(replay.active||stream.status.prepared||!door_request::Decode(data,size,packet)||door_catalog::Index(packet.path)<0){++stats.rejected;return true;}
        if(packet.kind==door_request::Kind::Request&&stats.host==self){ReceiveRequest(sender,packet,GetTickCount());return true;}
        auto& request=storage.clientRequest;
        if(packet.kind!=door_request::Kind::Outcome||sender!=stats.host||stats.host==self||!request.pending||
           !door_request::SameIntent(packet,request.packet)||!RequestLoadMatches(packet)){++stats.rejected;return true;}
        // The refusal a player only sees as a door that stays shut. (The host repeats an outcome for 5 s: said once.)
        if(!request.accepted){const auto now=GetTickCount();const int index=door_catalog::Index(packet.path);unsigned more=0;stats.lastReason=door_request::ReasonName(packet.reason);
            if(packet.result==door_request::Result::Applied)AIMP_INFO("door sync: the host's answer to our open of door %d (forced=%d): opened after %u ms",index,int(packet.force),now-request.started);
            else if(Say(clientLine,index,packet.reason,now,more))AIMP_INFO("door sync: the host's answer to our open of door %d (forced=%d): %s after %u ms: %s%s",index,int(packet.force),
                door_request::ResultName(packet.result),now-request.started,stats.lastReason,more?" (and the same before)":"");}
        if(packet.result==door_request::Result::Applied){request.accepted=true;request.packet.resultRevision=packet.resultRevision;stats.requestState="host_open_waiting_client_readback";}
        else{const auto i=unsigned(door_catalog::Index(packet.path));const auto now=GetTickCount();using door_request::Reason;
            if(Predicted(i,now)&&packet.reason!=Reason::AlreadyOpen){
                if(packet.reason==Reason::NotRequestable)predictedAt[i].store((now-PredictMs)|1);   // never: shut at the next tick
                else predictAgainAt[i]=(now+PredictAgainMs)|1;}
            request={};stats.requestPending=false;++stats.requestsDenied;stats.requestState="host_request_denied";}return true;
    }
    if(magic==ReadyMagic||magic==AckMagic){
        if(size!=HandshakeBytes||door_wire::Get(data+4,4)!=Protocol||memcmp(data+40,Manifest().data(),32)||
           !door_wire::Get(data+8,8)||!door_wire::Get(data+16,8)){++stats.rejected;return true;}
        if(magic==ReadyMagic && stats.host==self){
            if(door_wire::Get(data+24,8)||door_wire::Get(data+32,8)){++stats.rejected;return true;}
            for(auto& p:peers)if(p.id==sender){const auto nonce=door_wire::Get(data+16,8);
                if(p.nonce!=nonce){if(storage.hostRequest.pending&&storage.hostRequest.peer==p.id){hostRequestLease.store(0,std::memory_order_release);DoorCancelRequest(storage.hostRequest.transaction);storage.hostRequest={};stats.requestPending=false;}p.nonce=nonce;p.sentRevision={};p.refreshAt=0;p.lastRequest={};p.outcomeReady=p.waiting=false;}
                SendHandshake(sender,AckMagic,door_wire::Get(data+8,8),p.nonce);++stats.received;return true;}
        }else if(magic==AckMagic && sender==stats.host && stats.host!=self &&
                 door_wire::Get(data+8,8)==challenge && door_wire::Get(data+16,8)==localNonce &&
                 door_wire::Get(data+24,8)&&door_wire::Get(data+32,8)){
            const auto epoch=Epoch(door_wire::Get(data+24,8),localNonce,door_wire::Get(data+32,8));
            if(!(epoch==remoteEpoch)){ClearPending();remoteEpoch=epoch;consumer.Begin(sender,epoch,generation);
                worldApplyGeneration.store(generation,std::memory_order_release);worldApplyLease.store(Nonce(),std::memory_order_release);}
            clientOwnedGeneration.store(generation,std::memory_order_release);
            challenge=0;++stats.received;return true;
        }
        ++stats.rejected;return true;
    }
    if(!stats.host||sender!=stats.host||stats.host==self){++stats.rejected;return true;}
    door_wire::State state;
    if(!door_wire::Decode(data,size,state)||door_catalog::Index(state.path)<0){++stats.rejected;return true;}
    const auto result=consumer.Accept(sender,state,generation,GetTickCount());
    if(result==door_wire::Result::Accepted||result==door_wire::Result::Duplicate)hostDoor[door_catalog::Index(state.path)].store(state.open?HostOpen:state.locked?HostLocked:HostShut,std::memory_order_release);
    if(result==door_wire::Result::Accepted||result==door_wire::Result::Duplicate)consumer.DrainCancel(nativeDoor);
    if(result==door_wire::Result::Duplicate)return true;
    if(result!=door_wire::Result::Accepted){++stats.rejected;return true;}
    ++stats.received;return true;
}
void DoorChannelTick(uint64_t host,const uint64_t* admitted,unsigned count){
    if(stream.status.prepared){if(host||count)StreamFail("door_replay_network_tick");return;}
    if(replay.active){FinishReplay("aborted_network_tick");return;}
    consumer.DrainCancel(nativeDoor);
    if(!stats.enabled)return;
    if(generation!=CharacterSpawnGeneration()){DoorChannelReset();AIMP_INFO("door sync: load changed; explicit re-enable required");return;}
    const auto self=SteamTransport::Get().SelfSteamId();
    const auto now=GetTickCount();
    if(host!=self&&!Contains(admitted,count,host))host=0;
    if(stats.host!=host){ClearPending();remoteEpoch={};stats.host=host;for(auto& p:peers)p={};nextHello=now;}
    if(!host)return;
    if(host==self){
        const auto admission=PlayerChannelAdmissionRead();const auto load=LoadChannelRead();
        const bool ready=admission.bound&&!admission.failed&&load.gameplayReady&&!load.restartRequired&&load.host==host&&load.generation==generation;
        if(!ready){hostRequestLease.store(0,std::memory_order_release);hostRequestGeneration.store(0,std::memory_order_release);}
        for(auto& p:peers)if(p.id&&!Contains(admitted,count,p.id)){
            if(storage.hostRequest.pending&&storage.hostRequest.peer==p.id)hostRequestLease.store(0,std::memory_order_release);p={};
        }
        for(unsigned i=0;i<count;++i){bool found=false;for(auto& p:peers)found|=p.id==admitted[i];
            if(admitted[i]&&!found)for(auto& p:peers)if(!p.id){p.id=admitted[i];break;}}
        TickRequests(now,true);TickFriendDoors(now);
        if(static_cast<LONG>(now-nextPoll)<0)return;nextPoll=frame_window::NextDue(nextPoll,now,50);
        stats.observed=0;
        for(auto& p:peers)if(p.id&&p.nonce&&static_cast<LONG>(now-p.refreshAt)>=0){p.sentRevision={};p.refreshAt=now+2000;}
        for(unsigned i=0;i<door_catalog::Count();++i){
            const auto& path=door_catalog::Paths()[i];uint32_t flags=0;
            if(!DoorPathFlags(path,flags))continue;++stats.observed;
            // Send actual native opening/closing intent at its observed start.
            // The receiver still waits for its original settled readback;
            // source animation completion must not add a second full delay.
            if(!ObserveState(i,flags))continue;const auto& local=localDoors[i];
            for(auto& p:peers)if(p.id&&p.nonce&&p.sentRevision[i]!=local.revision){
                door_wire::State state;state.epoch=Epoch(localNonce,p.nonce,generation);state.revision=local.revision;state.path=path;state.open=local.open;state.locked=local.locked;
                uint8_t bytes[door_wire::MaxBytes];const auto n=door_wire::Encode(state,bytes,sizeof(bytes));
                if(n&&SteamTransport::Get().Send(p.id,bytes,unsigned(n),P2PSend::Reliable)){p.sentRevision[i]=local.revision;++stats.sent;}
            }
        }
        return;
    }
    if(static_cast<LONG>(now-nextHello)>=0){challenge=Nonce();SendHandshake(host,ReadyMagic,challenge,localNonce);nextHello=now+1000;}
    const auto result=consumer.Tick(now,generation,nativeDoor);
    if(result==door_apply::Step::Applied)++stats.applied;
    else if(result==door_apply::Step::Refused||result==door_apply::Step::Expired)++stats.rejected;
    TickRequests(now,false);
}
const char* DoorChannelRecordStartAt(uint32_t start){
    if(stream.status.recording||stream.status.prepared||replay.active||stats.enabled)return "door_record_busy";
    if(!StreamScope()||GetTickCount()-start>250)return "door_record_scope_or_clock";
    if(!DoorChannelReplayRetireReady())return "door_native_cleanup_pending";
    stream={};stream.generation=CharacterSpawnGeneration();stream.peerEpoch=Nonce();
    stream.status.sourceStartMs=start;stream.status.reason="recording";stream.source.process=GetCurrentProcessId();stream.source.generation=stream.generation;stream.source.start=start;
    const auto dir=ModuleDir()+"\\aimp-agent";CreateDirectoryA(dir.c_str(),nullptr);
    const auto name="door-recording-"+std::to_string(start)+".bin";stream.file=dir+"\\"+name;
    stream.output.open(stream.file,std::ios::binary|std::ios::trunc);uint8_t h[door_recording::HeaderBytes]{};door_recording::Header(h,stream.source,false);
    stream.output.write(reinterpret_cast<char*>(h),sizeof(h));if(!stream.output){StreamFail("door_record_open_failed");return stream.status.reason;}
    stream.status.recording=true;
    if(!CaptureStream(true,false)){StreamFail("door_record_baseline_unavailable");return stream.status.reason;}
    std::ofstream index(dir+"\\door-recording.path",std::ios::trunc);index<<name;index.flush();
    if(!index){StreamFail("door_record_index_failed");return stream.status.reason;}
    stream.nextCapture=GetTickCount()+50;return "recording";
}
const char* DoorChannelRecordStop(){
    if(!stream.status.recording)return stream.status.failed?stream.status.reason:"not_recording";
    if(!CaptureStream(false,true)){StreamFail("door_record_final_native_state_unavailable");return stream.status.reason;}
    stream.source.duration=stream.status.durationMs;if(!stream.source.duration){StreamFail("door_record_duration_empty");return stream.status.reason;}
    uint8_t h[door_recording::HeaderBytes]{};door_recording::Header(h,stream.source,true);stream.output.seekp(0);stream.output.write(reinterpret_cast<char*>(h),sizeof(h));stream.output.flush();
    if(!stream.output){StreamFail("door_record_seal_failed");return stream.status.reason;}
    stream.output.close();stream.status.recording=false;stream.status.reason="recorded";return "recorded";
}
bool DoorChannelRecordingSource(uint32_t& start){
    start=0;if(stream.status.recording||stream.status.prepared||replay.active||!StreamScope())return false;
    door_recording::Source source;if(!ReadStream(source))return false;
    bool seen[door_catalog::Capacity]{};const auto load=CharacterSpawnGeneration();
    for(const auto& row:source.rows){const auto i=door_catalog::Index(row.state.path);if(seen[i])continue;seen[i]=true;DoorPathSnapshot pin;
        if(!DoorPathRead(row.state.path,pin)||pin.generation!=load)return false;}
    if(CharacterSpawnGeneration()!=load)return false;start=source.start;return true;
}
const char* DoorChannelReplayPrepare(){
    if(stream.status.recording||stream.status.prepared||replay.active||stats.enabled)return "door_replay_busy";
    if(!StreamScope())return "door_replay_scope";
    const auto player=PlayerChannelReplayRead();const auto p=PlayerChannelAdmissionRead();const auto n=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext context;
    if(!player.prepared||!player.baselineReady||player.failed||p.peer!=PlayerReplayPeer||!p.bound||!p.physical||p.failed||
       !n.active||!n.bound||!n.verified||n.restartRequired||n.nativeDestroyDispatched||n.peerId!=p.peer||n.epoch!=p.peerEpoch||n.generation!=p.generation||
       !FullPlayerCopyContext(context,false)||context.id!=n.actorId||context.generation!=p.generation)return "awaiting_player_baseline";
    door_recording::Source source;std::string file;if(!ReadStream(source,&file)||source.start!=player.sourceStartMs)return "door_record_invalid_or_source_clock";
    if(!DoorChannelReplayRetireReady())return "door_native_cleanup_pending";
    std::array<DoorPathSnapshot,door_catalog::Capacity> identities{};
    for(const auto& row:source.rows){const auto i=door_catalog::Index(row.state.path);if(identities[i].entity)continue;
        if(!DoorPathRead(row.state.path,identities[i])||identities[i].generation!=p.generation)return "door_replay_authored_path_unavailable";}
    DoorChannelReset();stream={};stream.source=std::move(source);stream.file=std::move(file);stream.identities=identities;
    stream.generation=p.generation;stream.peer=p.peer;stream.peerEpoch=p.peerEpoch;stream.localEpoch=p.localEpoch;stream.peerGeneration=p.peerGeneration;stream.actor=n.actorId;stream.body=context.body;
    stream.status.sourceStartMs=stream.source.start;stream.status.durationMs=stream.source.duration;stream.status.paths=stream.source.paths;stream.status.rows=unsigned(stream.source.rows.size());
    uint64_t seen[door_catalog::Capacity]{};for(const auto& row:stream.source.rows){auto& old=seen[door_catalog::Index(row.state.path)];if(old&&old!=row.state.revision)++stream.status.observedChanges;old=row.state.revision;}
    stream.status.prepared=true;stream.status.reason="preparing_native_door_baseline";stream.preparedAt=GetTickCount();
    ArmVerifiedScope();stats.host=ReplayAuthority;challenge=Nonce();uint8_t ack[HandshakeBytes];
    MakeHandshake(ack,AckMagic,challenge,localNonce,Nonce(),stream.source.generation);InjectReplay(ack,sizeof(ack));
    if(challenge||!remoteEpoch.Valid()){StreamFail("door_replay_handshake_failed");return stream.status.reason;}
    for(unsigned i=0;i<stream.source.baseline;++i)if(!InjectStream(stream.source.rows[i])){StreamFail("door_replay_baseline_ingress_failed");return stream.status.reason;}
    stream.cursor=stream.source.baseline;return "prepared";
}
const char* DoorChannelReplayRunAt(uint32_t start){
    if(!stream.status.prepared||stream.status.failed||stream.status.replaying||stream.status.finished||!stream.status.baselineReady||GetTickCount()-start>250||!StreamCurrent())return "door_replay_not_ready";
    stream.status.startedMs=start;stream.status.replaying=true;stream.status.reason="replaying";return "replaying";
}
DoorChannelReplaySnapshot DoorChannelReplayRead(){return stream.status;}
bool DoorChannelReplayRetireReady(){
    if(stream.status.recording||stream.status.prepared||replay.active)return false;
    return consumer.DrainCancel(nativeDoor)&&DoorCancelPending()&&DoorNativeReferencesIdle()&&!DoorNativeReferencesFailed();
}
const char* DoorChannelReplayStart(){
    if(stream.status.recording||stream.status.prepared)return "door_stream_busy";
    if(replay.active)return "already_running";
    if(!ReplayOffline())return "requires_offline_no_load_alpha_or_peers";
    if(stats.enabled)return "door_channel_enabled_stop_first";
    const auto load=CharacterSpawnGeneration();if(!load)return "no_loaded_world";
    if(!level_scope::MatchesInstalled(ModuleDir()))return "door_manifest_mismatch";
    DoorPathSnapshot source;if(!DoorPathRead(Target(),source)||source.generation!=load)return "checkpoint_door_not_observed";
    if(source.flags&0x200)return "checkpoint_door_locked";
    if(!Settled(source.flags,false)&&!Settled(source.flags,true))return "checkpoint_door_not_settled";
    const auto native=DoorOpenRead(load);
    if(native.state&&(!strncmp(native.state,"queued_",7)||!strcmp(native.state,"checking_native_context")))return "native_door_busy";
    // Drain an earlier reset's in-flight cancellation before changing identity.
    if(!consumer.DrainCancel(nativeDoor)||!DoorCancelPending())return "native_door_busy";
    DoorChannelReset();ArmVerifiedScope();replay={};replay.active=true;replay.started=GetTickCount();replay.original=source;
    stats.replayActive=true;stats.replayOppositeObserved=stats.replayRestored=false;stats.replayState="applying_opposite";
    stats.replayGeneration=load;stats.replayEntity=source.entity;stats.replayAllocation=source.allocation;
    stats.replayOriginalFlags=stats.replayCurrentFlags=source.flags;stats.replayElapsedMs=0;stats.observed=1;
    stats.host=ReplayAuthority;challenge=Nonce();uint8_t ack[HandshakeBytes];
    MakeHandshake(ack,AckMagic,challenge,localNonce,Nonce(),load);InjectReplay(ack,sizeof(ack));
    if(challenge||!remoteEpoch.Valid()){FinishReplay("local_handshake_failed");return "local_handshake_failed";}
    ReplayDesired(false);
    AIMP_INFO("door local replay: generation=%u entity=%08X allocation=%08X source=%08X; opposite then restore, 15s total; no Steam send",load,source.entity,source.allocation,source.flags);
    return "started";
}
const char* DoorChannelReplayStop(){
    if(stream.status.prepared){stream.status.prepared=stream.status.replaying=false;stream.status.reason=stream.status.failed?stream.status.reason:"stopped";DoorChannelReset();return "stopped";}
    if(!replay.active)return "not_running";
    RestoreReplay();return "restoring_original";
}
void DoorChannelLocalTick(){
    TickStream();
    consumer.DrainCancel(nativeDoor);if(!replay.active)return;
    const auto now=GetTickCount();stats.replayElapsedMs=now-replay.started;
    if(!ReplayOffline()){FinishReplay("aborted_network_or_load_enabled");return;}
    if(generation!=CharacterSpawnGeneration()){FinishReplay("aborted_load_changed");return;}
    uint32_t flags=0;if(!nativeDoor.Flags(Target(),flags)){FinishReplay("aborted_native_binding_changed");return;}
    stats.replayCurrentFlags=flags;
    if(flags&0x200){FinishReplay("aborted_door_locked");return;}
    if(stats.replayElapsedMs>=ReplayWindowMs){FinishReplay("deadline_restore_unconfirmed");return;}
    // Reserve nine seconds of the total bound for restoring the source. A
    // successful opposite readback is held for one second for visual capture.
    if(!replay.restoring&&stats.replayElapsedMs>=ReplayOppositeWindowMs)RestoreReplay();
    const auto result=consumer.Tick(now,generation,nativeDoor);
    if(result==door_apply::Step::Applied)++stats.applied;
    else if(result==door_apply::Step::Refused||result==door_apply::Step::Expired)++stats.rejected;
    if(!nativeDoor.Flags(Target(),flags)){FinishReplay("aborted_native_binding_changed");return;}
    stats.replayCurrentFlags=flags;
    const bool originalOpen=(replay.original.flags&0x20)!=0;
    if(replay.restoring){
        if(consumer.AppliedRevision(Target())==2&&Settled(flags,originalOpen))
            FinishReplay(stats.replayOppositeObserved?"complete_restored":"restored_without_opposite",true);
    }else if(consumer.AppliedRevision(Target())==1&&Settled(flags,!originalOpen)){
        if(!stats.replayOppositeObserved){stats.replayOppositeObserved=true;replay.oppositeAt=now;stats.replayState="opposite_observed";}
        if(now-replay.oppositeAt>=1000)RestoreReplay();
    }
}
}
