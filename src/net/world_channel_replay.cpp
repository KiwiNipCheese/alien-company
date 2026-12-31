#include "net/world_channel_replay.h"
#include "net/world_record.h"
#include "net/tool_channel.h"
#include "net/pickup_channel.h"
#include "net/pickup_ledger.h"
#include "net/player_channel.h"
#include "net/load_channel.h"
#include "net/transport.h"
#include "game/tool_native.h"
#include "game/pickup_native.h"
#include "game/full_player_copy.h"
#include "game/native_health_sync.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/tech_comms_scope.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <fstream>
#include <vector>
#include <sstream>
#include <cstring>
#include <cstdio>
#include <algorithm>

namespace aimp {namespace {
namespace wr=world_record;
constexpr uint64_t ReplayPeer=0xfffffffffffffffeULL,ReplaySelf=0xfffffffffffffffdULL;
struct ReplayRow {wr::Row row;unsigned stage=0;uint32_t began=0;};
struct WorldReplay {
    WorldChannelReplaySnapshot status;wr::Header header;
    std::string path;std::ofstream output;std::vector<ReplayRow> rows;
    uint32_t generation=0,sourceInitial=0;bool sourceClosed=false,terminalClosing=false;
    pickup_ledger::Ledger sourceLedger;
    FullPlayerNativeContext owner;
    pickup_wire::Epoch local,remote;pickup_wire::LoadKey toolLoad,pickupLoad;
};
WorldReplay replay;
uint64_t Cookie(){static const uint64_t cookie=[](){LARGE_INTEGER q;QueryPerformanceCounter(&q);
    return (uint64_t(q.QuadPart)^(uint64_t(GetCurrentProcessId())<<32))|1ULL;}();return cookie;}
bool Offline(){const auto& c=Config::Get();return c.mode=="off"&&!c.lobbyEnabled&&!c.multiplayerAlpha&&
    SteamTransport::Get().Peers().empty()&&!LoadChannelRead().enabled;}
bool Scope(){const auto c=CheckpointRead();return Offline()&&c.valid&&!c.pending&&!c.busy&&c.currentSlot==1&&
    CharacterSpawnGeneration()&&level_scope::MatchesInstalled(ModuleDir());}
pickup_wire::LoadKey SourceKey(){return {ReplaySelf,Cookie(),Cookie()^0x9e3779b97f4a7c14ULL,1};}
pickup_wire::Epoch SourceEpoch(uint32_t gen){return {Cookie(),gen};}
pickup_wire::Epoch OtherEpoch(uint32_t gen){return {Cookie()^0x4000000000000000ULL,gen};}
void ClearOwners(){ToolChannelReset();PickupChannelReset();}
void Fail(const char* reason){if(replay.status.failed)return;replay.status.failed=true;replay.status.reason=reason;
    replay.status.replaying=false;ClearOwners();}
bool ItemCount(const FullPlayerEquipmentState& s,uint32_t key,uint32_t& count){
    for(unsigned i=0;i<s.reserveCount;++i)if(s.reserves[i].itemKey==key){count=s.reserves[i].count;return true;}
    for(unsigned i=0;i<s.materialCount;++i)if(s.materials[i].itemKey==key){count=s.materials[i].count;return true;}
    for(unsigned i=0;i<s.held.count;++i)if(s.held.items[i].key==key){count=s.held.items[i].count;return true;}return false;
}
bool SourcePacket(const pickup_wire::LoadKey& key,const pickup_wire::Epoch& source,const pickup_wire::Epoch& target,uint32_t generation){
    return key==SourceKey()&&source==SourceEpoch(generation)&&target==OtherEpoch(generation);
}
bool Write(const wr::Row& row){uint8_t bytes[wr::MaxBytes];const auto size=wr::EncodeRow(row,bytes,sizeof(bytes));
    if(!size||!wr::ValidRow(row,replay.header.start,replay.header.generation)||replay.header.rows==wr::MaxRows)return false;
    replay.output.write(reinterpret_cast<const char*>(bytes),size);if(!replay.output)return false;
    ++replay.header.rows;replay.status.durationMs=row.at;
    if(row.kind==wr::Kind::Tool)++replay.status.sourceTool;else ++replay.status.sourcePickup;return true;
}
bool LoadRecord(){
    std::ifstream index(ModuleDir()+"\\aimp-agent\\world-recording.path");std::string name;std::getline(index,name);
    if(name.rfind("world-recording-",0)!=0||name.size()>100||name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.")!=std::string::npos)return false;
    const auto path=ModuleDir()+"\\aimp-agent\\"+name;std::ifstream file(path,std::ios::binary);uint8_t header[wr::HeaderBytes];wr::Header h;
    if(!file.read(reinterpret_cast<char*>(header),sizeof(header))||!wr::DecodeHeader(header,h)||h.process!=GetCurrentProcessId()||h.cookie!=Cookie())return false;
    const auto gen=CharacterSpawnGeneration();if(h.generation!=gen&&(h.generation==UINT32_MAX||h.generation+1!=gen))return false;
    std::vector<ReplayRow> rows;rows.reserve(h.rows);pickup_ledger::Ledger ledger;uint64_t toolTransaction=0,pickupTransaction=0;
    uint32_t previous=0;unsigned tools=0,pickups=0;
    for(unsigned i=0;i<h.rows;++i){uint8_t bytes[wr::MaxBytes];
        if(!file.read(reinterpret_cast<char*>(bytes),wr::PrefixBytes))return false;
        const auto payload=unsigned(pickup_wire::Get(bytes+6,2));wr::Row row;
        if(payload>wr::MaxBytes-wr::PrefixBytes||!file.read(reinterpret_cast<char*>(bytes+wr::PrefixBytes),payload)||
           !wr::DecodeRow(bytes,wr::PrefixBytes+payload,row)||!wr::ValidRow(row,h.start,h.generation)||row.at<previous||row.at>h.duration)return false;
        if(row.kind==wr::Kind::Tool){const auto& p=row.tool;
            if(!SourcePacket(p.load,p.source,p.target,h.generation)||p.transaction<=toolTransaction)return false;
            toolTransaction=p.transaction;++tools;
        }else{const auto& p=row.pickup;
            if(!SourcePacket(p.load,p.source,p.target,h.generation)||p.transaction<=pickupTransaction)return false;
            auto request=p;request.kind=pickup_wire::Kind::Request;request.granted=request.remaining=0;
            if(ledger.Reserve(0,request,row.initial)!=pickup_ledger::Ledger::Decision::Permit||!ledger.Finish(0,p))return false;
            pickupTransaction=p.transaction;++pickups;
        }
        rows.push_back({row});previous=row.at;
    }
    if(file.peek()!=std::char_traits<char>::eof()||file.bad())return false;
    replay.rows=std::move(rows);replay.path=path;replay.header=h;replay.status.sourceStartMs=h.start;replay.status.durationMs=h.duration;
    replay.status.sourceTool=tools;replay.status.sourcePickup=pickups;return true;
}
// Only an actual HP0 already captured by the player recorder permits an idle
// source observer to close. It does not turn an unfinished grant into success.
bool RetireTerminalSource(){if(replay.sourceClosed)return true;const auto p=PlayerChannelReplayRead();
    if(!p.terminalRecorded)return false;
    const auto t=ToolNativeRead();const auto n=PickupNativeRead();
    if(t.failed||t.request||t.pending||t.applied||n.pending||n.result||replay.sourceLedger.collectors[0].pending)return false;
    if(n.failed&&std::strcmp(n.reason,"pickup_collector_lifetime_changed"))return false;
    replay.terminalClosing=true;
    // Closing one producer can succeed before the other's exact native
    // references drain. Keep this explicit closing state out of the ordinary
    // armed/open check; never reopen or discard the other owner's callbacks.
    if(ToolNativeCloseIdleSource()&&PickupNativeCloseIdleSource(true)){
        replay.sourceClosed=true;ClearOwners();
    }
    return true;
}
void RecordTick(){
    if(replay.sourceClosed)return;
    if(!Offline()||CharacterSpawnGeneration()!=replay.generation){Fail("world_record_lifetime_changed");return;}
    const auto source=PlayerChannelReplayRead();
    if(!source.recording||source.failed||source.sourceStartMs!=replay.header.start){Fail("world_record_player_source_changed");return;}
    if(RetireTerminalSource())return;
    const auto now=GetTickCount();if(now-replay.header.start>wr::LimitMs){Fail("world_record_duration_exceeded");return;}
    const auto t=ToolNativeRead();const auto n=PickupNativeRead();
    if(t.failed||n.failed){Fail(t.failed?t.reason:n.reason);return;}
    if(!t.armed||!t.open||!n.armed||!n.open){Fail("world_source_native_authority_lost");return;}
    if(t.request&&!t.pending&&!t.applied){const uint32_t age=now-t.local.sourceMs;
        if(age>=250){ToolNativeReject(t.local);Fail("world_tool_source_expired");return;}
        if(!ToolNativeSubmit(t.local,true,false,250-age)){Fail("world_tool_source_submit_refused");return;}
    }
    if(t.applied&&!t.retiring){wr::Row row;row.kind=wr::Kind::Tool;row.nativeExecuted=true;row.at=now-replay.header.start;row.tool=t.commit;
        if(!Write(row)||!ToolNativeFinish(t.commit)){Fail("world_tool_source_readback_or_write_failed");return;}}
    if(n.pending&&!n.retiring){const auto& c=replay.sourceLedger.collectors[0];
        if(c.highest!=n.request.transaction){uint32_t initial=0;
            if(!PickupNativeCheck(n.request,false,ReplayPeer,initial)||
               replay.sourceLedger.Reserve(0,n.request,initial)!=pickup_ledger::Ledger::Decision::Permit){Fail("world_pickup_source_entitlement_invalid");return;}
            replay.sourceInitial=initial;
        }
        if(!PickupNativeAuthorize(n.request.transaction,true)){Fail("world_pickup_source_permit_refused");return;}
    }
    if(n.result&&!n.retiring){
        if(now-n.completedMs>5000){Fail("world_pickup_equipment_capture_timeout");return;}
        FullPlayerEquipmentState equipment;uint32_t count=0;
        if(!FullPlayerEquipmentCapture(equipment,now)||int32_t(equipment.capturedMs-n.completedMs)<0)return;
        if(!ItemCount(equipment,n.request.itemKey,count)){Fail("world_pickup_equipment_key_missing");return;}
        if(!PlayerChannelRecordedEquipmentItem(equipment.revision,n.request.itemKey,count))return;
        wr::Row row;row.kind=wr::Kind::Pickup;row.at=now-replay.header.start;row.nativeExecuted=n.nativeExecuted;row.pickup=n.request;
        row.initial=replay.sourceInitial;row.before=n.inventoryBefore;row.after=n.inventoryAfter;row.completedAt=n.completedMs-replay.header.start;
        row.equipmentRevision=equipment.revision;row.equipmentCount=count;row.equipmentAt=equipment.capturedMs-replay.header.start;
        if(!replay.sourceLedger.Finish(0,n.request)||!Write(row)||!PickupNativeAcknowledge(n.request.transaction)){Fail("world_pickup_source_readback_or_write_failed");return;}
    }
}
tool_wire::Packet ReplayTool(const wr::Row& row){auto p=row.tool;p.load=replay.toolLoad;p.source=replay.remote;p.target=replay.local;
    p.sourceMs=replay.status.startedMs+(p.sourceMs-replay.header.start);return p;}
pickup_wire::Packet ReplayPickup(const wr::Row& row,bool result){auto p=row.pickup;p.load=replay.pickupLoad;p.source=replay.remote;p.target=replay.local;
    p.sourceMs=replay.status.startedMs+(p.sourceMs-replay.header.start);
    p.kind=result?pickup_wire::Kind::Result:pickup_wire::Kind::Request;if(!result){p.granted=p.remaining=0;
        p.age=uint16_t((std::min<uint32_t>)(GetTickCount()-p.sourceMs,65535));}return p;}
void RememberPickupResult(const wr::Row& row,uint32_t now){
    // Only reached after FullPlayerEquipmentAppliedItem proves this exact
    // revision/key/count on the same retained receiver and the real collector
    // ledger accepts the exact result. That equipment receipt is published
    // only after native private readback AND original-local count equality.
    // A later/current item count or an aggregate apply counter is insufficient.
    auto& s=replay.status;
    if(s.pickupReceiptCount==WorldPickupReceiptHistory){
        for(unsigned i=1;i<WorldPickupReceiptHistory;++i)s.pickupReceipts[i-1]=s.pickupReceipts[i];
        --s.pickupReceiptCount;++s.pickupReceiptEvicted;
    }
    auto& r=s.pickupReceipts[s.pickupReceiptCount++];r={};
    r.path=row.pickup.path;r.transaction=row.pickup.transaction;r.peer=ReplayPeer;
    r.remoteEpoch=replay.remote.session;r.localEpoch=replay.local.session;
    r.process=replay.header.process;r.generation=replay.generation;r.sourceGeneration=replay.header.generation;
    r.sourceStartMs=replay.header.start;r.startedMs=s.startedMs;r.checkedAt=now;
    r.sourceAt=row.pickup.sourceMs-replay.header.start;r.recordAt=row.at;r.equipmentAt=row.equipmentAt;
    r.body=replay.owner.body;r.inventory=replay.owner.inventory;r.localBody=replay.owner.local;
    r.actorId=replay.owner.id;r.localActorId=replay.owner.localId;
    r.itemKey=row.pickup.itemKey;r.requested=row.pickup.requested;r.granted=row.pickup.granted;r.remaining=row.pickup.remaining;
    r.equipmentRevision=row.equipmentRevision;r.equipmentCount=row.equipmentCount;
    r.privateItemReadback=r.localItemUnchangedAtApply=r.ledgerCompleted=true;
}
void ReplayTick(){
    const auto now=GetTickCount();const auto elapsed=now-replay.status.startedMs;const uint64_t ids[]={ReplayPeer};
    // Tool remains a client applying an authoritative world Commit. Pickup is
    // the authority observing the recorded collector and private inventory.
    ToolChannelTick(ReplayPeer,ids,1,true);PickupChannelTick(ReplaySelf,ids,1,true);
    const auto tool=ToolChannelRead();const auto pickup=PickupChannelRead();
    if(tool.failed||pickup.failed){Fail(tool.failed?tool.reason:pickup.reason);return;}
    bool pending=false,toolOccupied=false,pickupOccupied=false;
    for(auto& item:replay.rows){if(item.stage==2)continue;auto& row=item.row;pending=true;
        auto& occupied=row.kind==wr::Kind::Tool?toolOccupied:pickupOccupied;
        if(occupied)continue;occupied=true;
        const auto due=row.kind==wr::Kind::Tool?row.at:row.pickup.sourceMs-replay.header.start;
        if(due>elapsed)continue;
        if(!item.stage){
            if(row.kind==wr::Kind::Tool){const auto p=ReplayTool(row);uint8_t bytes[tool_wire::MaxBytes];const auto size=tool_wire::Encode(p,bytes,sizeof(bytes));
                if(!size||!ToolChannelReceive(ReplayPeer,bytes,size)||!ToolChannelReplayAccepted(p)){Fail("world_tool_replay_ingress_refused");return;}}
            else{const auto p=ReplayPickup(row,false);uint8_t bytes[pickup_wire::MaxBytes];const auto size=pickup_wire::Encode(p,bytes,sizeof(bytes));
                if(!size||!PickupChannelReceive(ReplayPeer,bytes,size)||!PickupChannelReplayAdmitted(p)){Fail("world_pickup_replay_request_refused");return;}}
            item.stage=1;item.began=now;
        }
        if(row.kind==wr::Kind::Tool){const auto p=ReplayTool(row);
            if(ToolChannelReplayApplied(p)){item.stage=2;++replay.status.toolApplied;continue;}}
        else if(elapsed>=row.at){
            const auto equipment=FullPlayerEquipmentRead();
            if(equipment.failed){Fail("world_pickup_private_equipment_failed");return;}
            if(equipment.receiptEvicted&&equipment.oldestReceiptRevision>row.equipmentRevision){Fail("world_pickup_equipment_receipt_evicted");return;}
            if(FullPlayerEquipmentAppliedItem(ReplayPeer,replay.remote.session,replay.generation,row.equipmentRevision,row.pickup.itemKey,row.equipmentCount)){
                const auto p=ReplayPickup(row,true);uint8_t bytes[pickup_wire::MaxBytes];const auto size=pickup_wire::Encode(p,bytes,sizeof(bytes));
                if(!size||!PickupChannelReceive(ReplayPeer,bytes,size)||!PickupChannelReplayCompleted(p)){Fail("world_pickup_replay_result_refused");return;}
                RememberPickupResult(row,now);
                item.stage=2;++replay.status.pickupPrivateApplied;continue;
            }
        }
        if(now-item.began>5000){Fail("world_native_result_timeout");return;}
    }
    if(pending){pending=false;for(const auto& row:replay.rows)pending|=row.stage!=2;}
    if(!pending&&elapsed>=replay.header.duration){replay.status.finished=true;replay.status.replaying=false;replay.status.reason="native_world_replay_complete";}
}
}}

namespace aimp {
bool WorldChannelReplayLeaseCurrent(uint64_t peer,uint64_t remoteEpoch,uint64_t localEpoch,uint32_t generation,uint32_t sourceGeneration){
    if(!replay.status.prepared||replay.status.failed||!Offline()||peer!=ReplayPeer||generation!=replay.generation||
       CharacterSpawnGeneration()!=generation||remoteEpoch!=replay.remote.session||localEpoch!=replay.local.session||
       sourceGeneration!=replay.remote.generation)return false;
    const auto timeline=PlayerChannelReplayRead();
    if(timeline.failed||!timeline.baselineReady||timeline.sourceStartMs!=replay.header.start||
       (!timeline.prepared&&!timeline.replaying&&!timeline.finished)||
       ((replay.status.replaying||replay.status.finished)&&timeline.startedMs!=replay.status.startedMs))return false;
    const auto p=PlayerChannelAdmissionRead();const auto n=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext context;
    const bool terminal=n.restartRequired&&!std::strcmp(n.reason,"player_death_restart_required")&&NativePlayerHealthTerminalDrainActive();
    return p.bound&&(!p.failed||terminal)&&p.peer==peer&&p.localEpoch==localEpoch&&p.peerEpoch==remoteEpoch&&
        p.generation==generation&&p.peerGeneration==sourceGeneration&&n.bound&&n.verified&&
        ((n.active&&!n.restartRequired&&!n.inputRevoked)||terminal)&&n.peerId==peer&&n.epoch==remoteEpoch&&n.generation==generation&&
        !n.nativeDestroyDispatched&&n.actorId==replay.owner.id&&FullPlayerCopyContext(context,!terminal)&&context.base==replay.owner.base&&
        context.body==replay.owner.body&&context.id==replay.owner.id&&context.local==replay.owner.local&&
        context.localId==replay.owner.localId&&context.inventory==replay.owner.inventory&&context.generation==generation;
}
const char* WorldChannelRecordStartAt(uint32_t start){
    const auto player=PlayerChannelReplayRead();
    if(replay.status.recording||replay.status.prepared||ToolChannelRead().prepared||PickupChannelRead().prepared||
       !Scope()||FullPlayerRemoteGetSnapshot().active||!player.recording||player.sourceStartMs!=start||
       !ToolNativeAvailable()||!PickupNativeAvailable()||!WorldChannelReplayRetireReady())return "world_record_busy_or_scope";
    if(GetTickCount()-start>250)return "world_record_source_clock_expired";
    replay={};replay.generation=CharacterSpawnGeneration();replay.header={GetCurrentProcessId(),replay.generation,start,0,0,Cookie()};
    replay.status.sourceStartMs=start;replay.status.recording=true;
    const auto key=SourceKey();const auto own=SourceEpoch(replay.generation),other=OtherEpoch(replay.generation);
    if(!ToolNativeArm(key,own,other,ReplayPeer)||!PickupNativeArmSource(key,own,other,ReplayPeer,start)||!ToolNativeOpen()||!PickupNativeOpen()){
        Fail("world_source_native_arm_refused");replay.status.recording=false;return replay.status.reason;}
    const auto name="world-recording-"+std::to_string(start)+"-"+std::to_string(replay.generation)+".bin";
    replay.path=ModuleDir()+"\\aimp-agent\\"+name;replay.output.open(replay.path,std::ios::binary|std::ios::trunc);
    uint8_t header[wr::HeaderBytes];const auto size=wr::EncodeHeader(replay.header,header,false);
    replay.output.write(reinterpret_cast<const char*>(header),size);
    std::ofstream index(ModuleDir()+"\\aimp-agent\\world-recording.path",std::ios::trunc);index<<name<<"\n";index.close();
    if(!size||!replay.output||!index){Fail("world_record_file_open_failed");replay.output.close();replay.status.recording=false;return replay.status.reason;}
    replay.status.reason="recording";return "recording";
}
bool WorldChannelSourceRetired(){
    if(!replay.status.recording)return true;
    if(replay.status.failed||(replay.terminalClosing&&!replay.sourceClosed))return false;
    const auto t=ToolNativeRead();const auto p=PickupNativeRead();
    return !t.request&&!t.pending&&!t.applied&&!p.pending&&!p.result&&!replay.sourceLedger.collectors[0].pending&&
        ToolNativeRetireReady()&&PickupNativeRetireReady();
}
const char* WorldChannelRecordStop(){
    if(!replay.status.recording)return replay.status.failed?replay.status.reason:"not_recording";
    if(!replay.status.failed)RecordTick();
    if(!replay.status.failed&&!WorldChannelSourceRetired())Fail("world_record_unfinished_native_transaction");
    if(!replay.status.failed&&!replay.sourceClosed){
        if(!ToolNativeCloseIdleSource()||!PickupNativeCloseIdleSource())Fail("world_record_source_close_refused");
        else replay.sourceClosed=true;
    }
    const auto duration=GetTickCount()-replay.header.start;
    if(!replay.status.failed){replay.header.duration=duration;replay.status.durationMs=duration;
        uint8_t header[wr::HeaderBytes];const auto size=wr::EncodeHeader(replay.header,header,true);
        if(!size)Fail("world_record_invalid_duration");else {replay.output.seekp(0);replay.output.write(reinterpret_cast<const char*>(header),size);replay.output.flush();
            if(!replay.output)Fail("world_record_seal_failed");}}
    replay.output.close();replay.status.recording=false;ClearOwners();
    if(!replay.status.failed)replay.status.reason="recorded";return replay.status.reason;
}
bool WorldChannelRecordingSource(uint32_t& start){start=0;if(replay.status.recording||replay.status.prepared||!Scope()||!LoadRecord())return false;
    start=replay.header.start;return true;}
const char* WorldChannelReplayPrepare(){
    if(replay.status.recording||replay.status.prepared||ToolChannelRead().prepared||PickupChannelRead().prepared||!Scope())return "world_replay_busy_or_scope";
    const auto player=PlayerChannelReplayRead();const auto p=PlayerChannelAdmissionRead();const auto n=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext context;
    if(!player.baselineReady||!p.bound||!p.physical||p.failed||p.peer!=ReplayPeer||!n.active||!n.bound||!n.baseline||!n.verified||
       n.restartRequired||n.inputRevoked||!FullPlayerCopyContext(context))return "world_replay_dependencies_pending";
    replay={};if(!LoadRecord())return "world_record_invalid";
    // Player replay deliberately remaps the recorded source to its synthetic
    // wire generation. The sealed source generation was checked by LoadRecord;
    // it must not be confused with that newly admitted peer-wire namespace.
    if(player.sourceStartMs!=replay.header.start||p.generation!=CharacterSpawnGeneration()||
       n.peerId!=ReplayPeer||n.epoch!=p.peerEpoch||n.generation!=p.generation||context.generation!=p.generation)return "world_replay_source_identity_changed";
    if(n.actorId!=context.id)return "world_replay_native_actor_identity_changed";
    replay.owner=context;replay.generation=p.generation;replay.local={p.localEpoch,p.generation};replay.remote={p.peerEpoch,p.peerGeneration};
    replay.toolLoad={ReplayPeer,p.peerEpoch,p.localEpoch,1};replay.pickupLoad={ReplaySelf,p.peerEpoch,p.localEpoch,1};
    replay.status.prepared=true;
    if(!ToolChannelReplayBind(replay.toolLoad,replay.local,replay.remote,ReplayPeer)||
       !PickupChannelReplayBind(replay.pickupLoad,replay.local,replay.remote,ReplayPeer)){Fail("world_replay_native_arm_refused");return replay.status.reason;}
    for(const auto& item:replay.rows)if(item.row.kind==wr::Kind::Pickup){uint32_t initial=0;
        if(!PickupNativeObserve(item.row.pickup.path,item.row.pickup.itemKey,initial)||initial!=item.row.initial){Fail("world_replay_pickup_baseline_changed");return replay.status.reason;}}
    replay.status.baselineReady=true;replay.status.reason="prepared";return "prepared";
}
const char* WorldChannelReplayRunAt(uint32_t start){
    if(!replay.status.prepared||!replay.status.baselineReady||replay.status.replaying||replay.status.failed||GetTickCount()-start>250||
       !WorldChannelReplayLeaseCurrent(ReplayPeer,replay.remote.session,replay.local.session,replay.generation,replay.remote.generation))return "world_replay_not_ready";
    replay.status.startedMs=start;replay.status.replaying=true;replay.status.reason="replaying";return "replaying";
}
void WorldChannelReplayStop(){if(replay.status.recording){WorldChannelRecordStop();return;}
    const bool owned=replay.status.prepared||replay.status.replaying||replay.status.baselineReady;
    replay.status.replaying=replay.status.prepared=replay.status.baselineReady=false;ClearOwners();
    if(owned&&!replay.status.failed)replay.status.reason=WorldChannelReplayRetireReady()?"stopped":"retiring_native_world";
}
void WorldChannelLocalTick(){
    if(replay.status.failed)return;
    if(replay.status.recording){RecordTick();return;}
    if(!replay.status.prepared){
        if(!std::strcmp(replay.status.reason,"retiring_native_world")&&WorldChannelReplayRetireReady())replay.status.reason="stopped";
        return;
    }
    if(!WorldChannelReplayLeaseCurrent(ReplayPeer,replay.remote.session,replay.local.session,replay.generation,replay.remote.generation)){
        Fail("world_replay_native_player_lifetime_changed");return;}
    if(replay.status.replaying)ReplayTick();
}
bool WorldChannelReplayRetireReady(){return !replay.status.recording&&!replay.status.prepared&&!replay.status.replaying&&
    ToolChannelRetireReady()&&PickupChannelRetireReady();}
WorldChannelReplaySnapshot WorldChannelReplayRead(){return replay.status;}
std::string WorldChannelReplayJson(){const auto& s=replay.status;std::ostringstream out;
    out<<"{\"recording\":"<<(s.recording?"true":"false")<<",\"prepared\":"<<(s.prepared?"true":"false")
       <<",\"replaying\":"<<(s.replaying?"true":"false")<<",\"baselineReady\":"<<(s.baselineReady?"true":"false")
       <<",\"finished\":"<<(s.finished?"true":"false")<<",\"failed\":"<<(s.failed?"true":"false")<<",\"state\":\""<<s.reason
       <<"\",\"sourceStartMs\":"<<s.sourceStartMs<<",\"startedMs\":"<<s.startedMs<<",\"durationMs\":"<<s.durationMs
       <<",\"sourceTool\":"<<s.sourceTool<<",\"sourcePickup\":"<<s.sourcePickup<<",\"toolApplied\":"<<s.toolApplied
       <<",\"pickupPrivateApplied\":"<<s.pickupPrivateApplied<<",\"pickupReceiptCount\":"<<s.pickupReceiptCount
       <<",\"pickupReceiptEvicted\":"<<s.pickupReceiptEvicted<<",\"pickupReceipts\":[";
    for(unsigned i=0;i<s.pickupReceiptCount;++i){const auto& r=s.pickupReceipts[i];if(i)out<<",";
        out<<"{\"transaction\":\""<<r.transaction<<"\",\"path\":\"";
        for(unsigned j=0;j<r.path.count;++j){char id[9];std::snprintf(id,sizeof(id),"%08X",r.path.ids[j]);if(j)out<<"/";out<<id;}
        out<<"\",\"peer\":\""<<r.peer<<"\",\"remoteEpoch\":\""<<r.remoteEpoch<<"\",\"localEpoch\":\""<<r.localEpoch
           <<"\",\"process\":"<<r.process<<",\"generation\":"<<r.generation<<",\"sourceGeneration\":"<<r.sourceGeneration
           <<",\"sourceStartMs\":"<<r.sourceStartMs<<",\"startedMs\":"<<r.startedMs<<",\"checkedAt\":"<<r.checkedAt
           <<",\"sourceAt\":"<<r.sourceAt<<",\"recordAt\":"<<r.recordAt<<",\"equipmentAt\":"<<r.equipmentAt
           <<",\"body\":"<<r.body<<",\"inventory\":"<<r.inventory<<",\"localBody\":"<<r.localBody
           <<",\"actorId\":"<<r.actorId<<",\"localActorId\":"<<r.localActorId<<",\"itemKey\":"<<r.itemKey
           <<",\"requested\":"<<r.requested<<",\"granted\":"<<r.granted<<",\"remaining\":"<<r.remaining
           <<",\"equipmentRevision\":"<<r.equipmentRevision<<",\"equipmentCount\":"<<r.equipmentCount
           <<",\"privateItemReadback\":"<<(r.privateItemReadback?"true":"false")
           <<",\"localItemUnchangedAtApply\":"<<(r.localItemUnchangedAtApply?"true":"false")
           <<",\"ledgerCompleted\":"<<(r.ledgerCompleted?"true":"false")<<"}";
    }
    out<<"],\"receiverLocalPickupValidated\":false,\"tools\":"<<ToolChannelJson()
       <<",\"pickups\":"<<PickupChannelJson()<<",\"retireReady\":"<<(WorldChannelReplayRetireReady()?"true":"false")<<"}";return out.str();
}
}
