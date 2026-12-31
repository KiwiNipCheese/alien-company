#include "net/tool_channel.h"
#include "net/session_timeouts.h"
#include "net/tool_wire.h"
#include "net/player_channel.h"
#include "net/load_channel.h"
#include "net/transport.h"
#include "net/world_channel_replay.h"
#include "game/tool_native.h"
#include "game/character_spawn.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
using namespace aimp::session_timeouts;
namespace aimp {namespace {
ToolChannelSnapshot stats;tool_wire::LoadKey load;
// [net] tool_refusal_recover / twin [debug] tool_refusals (ToolChannelConfigure, session.cpp).
bool recoverRefusals=false;unsigned twinRefusals=0,twinRefusalsLeft=0;uint64_t twinRefusedTransaction=0;tool_wire::Epoch local,remote;uint64_t self=0,peer=0;bool opened=false,offline=false;
struct Exchange {tool_wire::Packet packet;bool active=false,applied=false,acknowledged=false;uint32_t began=0,nextSend=0;};
Exchange hostRows[2],outgoing,incoming;tool_wire::Packet lastApplied[2];
bool Has(const uint64_t* ids,unsigned count,uint64_t id){if(!ids)return false;for(unsigned i=0;i<count;++i)if(ids[i]==id)return true;return false;}
void Fail(const char* why){if(!stats.failed){AIMP_WARN("tool channel: failed: %s",why);stats.failed=true;stats.ready=false;stats.reason=why;ToolNativeClear();}}
bool Current(){if(offline)return WorldChannelReplayLeaseCurrent(peer,remote.session,local.session,local.generation,remote.generation);
    const auto l=LoadChannelRead();const auto p=PlayerChannelAdmissionRead();return l.enabled&&l.gameplayReady&&!l.restartRequired&&
    l.host==load.host&&l.hostNonce==load.hostNonce&&l.clientNonce==load.clientNonce&&l.sequence==load.sequence&&p.bound&&!p.failed&&
    p.host==load.host&&p.peer==peer&&p.localEpoch==local.session&&p.peerEpoch==remote.session&&p.generation==local.generation&&
    p.peerGeneration==remote.generation&&CharacterSpawnGeneration()==local.generation;}
bool Epochs(const tool_wire::Packet& p,bool other){return p.load==load&&p.source==(other?remote:local)&&p.target==(other?local:remote);}
bool Send(tool_wire::Packet p,tool_wire::Kind kind){p.kind=kind;if(kind==tool_wire::Kind::Request){const auto age=GetTickCount()-p.sourceMs;p.age=uint16_t(age>65535?65535:age);}
    uint8_t bytes[tool_wire::MaxBytes];const auto n=tool_wire::Encode(p,bytes,sizeof(bytes));if(n&&(offline||SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable))){++stats.sent;return true;}return false;}
void Reject(tool_wire::Packet p,tool_wire::Refusal why){p.refusal=why;Send(p,tool_wire::Kind::Reject);}
int Station(const tool_wire::Packet& p){return tool_catalog::Index(p.path,tool_catalog::Node::MechanismLock);}
// A won hack the host could not apply yet: kept and tried again every tick, given back only after WinHoldMs. Well inside the
// friend's own wait for an answer (kPeerReceiptMs).
constexpr uint32_t WinHoldMs=20000;
struct Held {tool_wire::Packet packet;bool active=false;uint32_t since=0;const char* why=nullptr;};Held held[2];uint64_t givenBack=0;   // the friend's last win that was given back
bool TryHeld(bool other){auto& wait=held[other?1:0];if(!wait.active)return false;
    const auto p=wait.packet;const auto now=GetTickCount();const char* why="";const char* who=other?"the friend's":"our";
    if(ToolNativeSubmit(p,false,other,0,&why)){
        if(wait.why)AIMP_INFO("tool channel: %s hack of station %d is applied after %u ms",who,Station(p),now-wait.since);
        auto& row=hostRows[other?1:0];row={};row.packet=p;row.active=true;row.began=now;wait={};return true;}
    if(!wait.why||strcmp(wait.why,why))AIMP_INFO("tool channel: %s hack of station %d waits: %s",who,Station(p),why);
    wait.why=why;if(now-wait.since<WinHoldMs)return false;
    AIMP_WARN("tool channel: %s hack of station %d is given back after %u ms: %s",who,Station(p),now-wait.since,why);
    wait={};++stats.rejected;
    if(other){givenBack=p.transaction;Reject(p,tool_wire::Refusal::NoTime);return false;}
    bool recovered=false;ToolNativeReject(p,&recovered);
    if(recovered){++stats.refused;stats.lastRefusal="local_completion_not_applied_in_time";}else Fail("tool_local_completion_not_applied_in_time");
    return false;}
bool HostAccept(const tool_wire::Packet& p,bool other){auto& row=hostRows[other?1:0];
    if(row.active){if(p.transaction==row.packet.transaction){if(!tool_wire::Same(p,row.packet)){++stats.rejected;return false;}
            if(row.applied)Send(row.packet,tool_wire::Kind::Commit);return true;}
        if(p.transaction<row.packet.transaction||!row.acknowledged){++stats.rejected;return false;}}
    // Twin fault ([debug] tool_refusals, AIMP_TWIN only): the host refuses the friend's first N completions
    // of a load as if they had expired, so a scenario proves the friend's recovery deterministically.
    if(other&&twinRefusalsLeft&&p.transaction!=twinRefusedTransaction){--twinRefusalsLeft;twinRefusedTransaction=p.transaction;
        ++stats.rejected;++stats.twinRefused;Reject(p,tool_wire::Refusal::TwinFault);return false;}
    if(other&&p.transaction==twinRefusedTransaction){Reject(p,tool_wire::Refusal::TwinFault);return false;}
    if(other&&givenBack&&p.transaction<=givenBack){Reject(p,tool_wire::Refusal::NoTime);return false;}   // still on its way when the answer left
    // The hack is won: the player's own game has proved the station, the player and the native chain. What the host's copy does
    // at this moment (held by the hacking animation, late behind a latency peak) is no reason to
    // take it back. Only native submission reserves a transaction; until that works the win is kept (TryHeld).
    auto& wait=held[other?1:0];
    if(!wait.active||!tool_wire::Same(wait.packet,p)){
        wait={p,true,GetTickCount(),nullptr};uint32_t age=0;
        if(other)AIMP_INFO("tool channel: the friend won hack station %d (%u ms ago by its clock%s)",Station(p),unsigned(p.age),
            PlayerChannelAdmitInteraction(peer,p.source.session,p.sourceMs,p.age,GetTickCount(),&age,kOrderedEventMaxAgeMs)?"":
            "; its copy here is held by an animation or a grab, or behind: the win counts all the same");}
    return TryHeld(other);
}
}
bool ToolChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count){
    if(stats.failed)return false;const auto n=ToolNativeRead();if(n.failed){Fail(n.reason);return false;}
    if(stats.prepared){if(host!=load.host||!Has(admitted,count,peer)||!Current()){Fail("tool_admission_changed");return false;}return true;}
    const auto l=LoadChannelRead();const auto p=PlayerChannelAdmissionRead();const auto id=SteamTransport::Get().SelfSteamId();
    if(!host||!id||!l.enabled||!l.gameplayReady||l.restartRequired||!p.ready||p.failed||!p.bound||l.host!=host||p.host!=host||
       !p.peer||!Has(admitted,count,p.peer)||!ToolNativeRetireReady())return false;
    const tool_wire::LoadKey key{host,l.hostNonce,l.clientNonce,l.sequence};const tool_wire::Epoch own{p.localEpoch,p.generation},other{p.peerEpoch,p.peerGeneration};
    if(!ToolNativeArm(key,own,other,p.peer))return false;load=key;local=own;remote=other;self=id;peer=p.peer;
    stats.prepared=stats.ready=true;stats.reason="prepared_input_closed";return true;
}
bool ToolChannelGameplayOpen(){if(!stats.prepared||stats.failed||!Current())return false;if(opened)return true;
    if(!ToolNativeOpen())return false;opened=true;stats.reason="ready";return true;}
void ToolChannelConfigure(bool recover,unsigned refusals){recoverRefusals=recover;ToolNativeConfigure(recover);
    if(refusals!=twinRefusals){twinRefusals=refusals>8?8:refusals;twinRefusalsLeft=twinRefusals;}}
void ToolChannelReset(){ToolNativeClear();stats={};load={};local={};remote={};self=peer=0;opened=offline=false;
    twinRefusalsLeft=twinRefusals;twinRefusedTransaction=0;
    for(auto& r:hostRows)r={};for(auto& h:held)h={};givenBack=0;for(auto& p:lastApplied)p={};outgoing={};incoming={};}
bool ToolChannelRetireReady(){return ToolNativeRetireReady();}
bool ToolChannelReplayBind(const tool_wire::LoadKey& key,const tool_wire::Epoch& own,const tool_wire::Epoch& other,uint64_t id){
    if(stats.prepared||stats.failed||key.host!=id||!WorldChannelReplayLeaseCurrent(id,other.session,own.session,own.generation,other.generation)||
       !ToolNativeRetireReady()||!ToolNativeArm(key,own,other,id)||!ToolNativeOpen())return false;
    load=key;local=own;remote=other;peer=id;self=id^1;offline=opened=true;stats.prepared=stats.ready=true;stats.reason="offline_native_world_ready";return true;
}
bool ToolChannelReplayApplied(const tool_wire::Packet& p){return offline&&!stats.failed&&Current()&&tool_wire::Same(lastApplied[1],p);}
bool ToolChannelReplayAccepted(const tool_wire::Packet& p){return offline&&!stats.failed&&Current()&&
    ((incoming.active&&tool_wire::Same(incoming.packet,p))||tool_wire::Same(lastApplied[1],p));}
ToolChannelSnapshot ToolChannelRead(){return stats;}
bool ToolChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||tool_wire::Get(data,4)!=tool_wire::Magic)return false;tool_wire::Packet p;
    if(!stats.prepared||!opened||stats.failed||sender!=peer||!Current()||!tool_wire::Decode(data,size,p)){++stats.rejected;return true;}
    ++stats.received;
    if(self==load.host){
        if(p.kind==tool_wire::Kind::Request&&Epochs(p,true)){HostAccept(p,true);return true;}
        if(p.kind==tool_wire::Kind::Ack){for(auto& row:hostRows)if(row.active&&row.applied&&tool_wire::Same(row.packet,p)){
            if(!row.acknowledged)++stats.completed;row.acknowledged=true;return true;}}
    }else if(sender==load.host){
        const bool own=Epochs(p,false),other=Epochs(p,true);
        if(p.kind==tool_wire::Kind::Reject&&own&&outgoing.active&&tool_wire::Same(outgoing.packet,p)){
            AIMP_WARN("tool channel: the host gave our hack of station %d back: %s",Station(p),tool_wire::RefusalName(p.refusal));
            bool recovered=false;ToolNativeReject(outgoing.packet,&recovered);
            // Recoverable: the host kept its world (nothing was reserved or applied for this transaction),
            // ours stayed locked too; only this completion is lost and the channel goes on.
            if(recovered){outgoing={};++stats.refused;stats.lastRefusal="host_refused_completion";return true;}
            Fail("tool_host_rejected_native_completion");return true;}
        if(p.kind==tool_wire::Kind::Commit&&(own||other)){
            auto& last=lastApplied[other?1:0];
            if(last.transaction&&p.transaction<=last.transaction){if(tool_wire::Same(last,p))Send(p,tool_wire::Kind::Ack);else ++stats.rejected;return true;}
            if(own&&(!outgoing.active||!tool_wire::Same(outgoing.packet,p))){++stats.rejected;return true;}
            if(incoming.active){if(!tool_wire::Same(incoming.packet,p))++stats.rejected;return true;}
            if(!ToolNativeSubmit(p,false,other,0)){++stats.rejected;return true;}
            incoming={};incoming.packet=p;incoming.active=true;incoming.began=GetTickCount();return true;
        }
    }
    ++stats.rejected;return true;
}
void ToolChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady){
    if(stats.failed||!ToolChannelPrepare(host,admitted,count)||!gameplayReady||!opened)return;
    const auto n=ToolNativeRead();const auto now=GetTickCount();
    if(n.failed){Fail(n.reason);return;}if(!n.armed||!n.open){Fail("tool_native_authority_lost");return;}if(n.retiring)return;
    if(n.dropped){
        // Host only (a client commit carries no source check): a queued commit whose source expired before
        // dispatch was refused natively (recoverable refusals). Nothing native ran; answer it as a Reject.
        if(self!=load.host){Fail("tool_client_commit_dropped");return;}
        bool found=false;
        for(unsigned r=0;r<2&&!found;++r){auto& row=hostRows[r];if(!row.active||row.applied||!tool_wire::Same(row.packet,n.droppedCommit))continue;
            found=true;
            if(r==1)Reject(row.packet,tool_wire::Refusal::NoTime);
            else {bool recovered=false;ToolNativeReject(row.packet,&recovered);if(!recovered){Fail("tool_local_completion_dropped");return;}}
            row={};++stats.refused;stats.lastRefusal="source_expired_before_dispatch";}
        if(!found||!ToolNativeDropAnswered(n.droppedCommit)){Fail("tool_host_native_transaction_changed");return;}
        return;
    }
    if(offline&&n.request){Fail("tool_unrecorded_local_completion_during_replay");return;}
    if(n.request){
        if(self==load.host){HostAccept(n.local,false);if(stats.failed)return;}else{
            if(!outgoing.active){outgoing={};outgoing.packet=n.local;outgoing.active=true;outgoing.began=outgoing.nextSend=now;}
            if(!tool_wire::Same(outgoing.packet,n.local)){Fail("tool_local_request_changed");return;}
            if(int32_t(now-outgoing.nextSend)>=0){Send(outgoing.packet,tool_wire::Kind::Request);outgoing.nextSend=now+50;}
        }
    }
    if(self==load.host&&held[1].active){TryHeld(true);if(stats.failed)return;}   // the friend's requests may have stopped coming meanwhile
    if(n.applied){
        if(self==load.host){bool found=false;for(auto& row:hostRows)if(row.active&&!row.applied&&tool_wire::Same(row.packet,n.commit)){
            found=true;if(!ToolNativeFinish(n.commit)){Fail("tool_host_native_finish_failed");return;}row.applied=true;AIMP_INFO("tool channel: hack station %d is open here",Station(row.packet));row.nextSend=now;break;}
            if(!found){Fail("tool_host_native_transaction_changed");return;}
        }else if(incoming.active&&tool_wire::Same(incoming.packet,n.commit)){
            if(Send(incoming.packet,tool_wire::Kind::Ack)){
                if(!ToolNativeFinish(n.commit)){Fail("tool_client_native_finish_failed");return;}
                const bool other=Epochs(incoming.packet,true);lastApplied[other?1:0]=incoming.packet;
                if(!other)outgoing={};incoming={};++stats.completed;
            }
        }else {Fail("tool_client_native_transaction_changed");return;}
    }
    if(self==load.host){for(auto& row:hostRows)if(row.active&&!row.acknowledged){
        if(now-row.began>kPeerReceiptMs){Fail("tool_world_peer_ack_timeout");return;}
        if(row.applied&&int32_t(now-row.nextSend)>=0){Send(row.packet,tool_wire::Kind::Commit);row.nextSend=now+100;}}}
    else if((outgoing.active&&now-outgoing.began>kPeerReceiptMs)||(incoming.active&&now-incoming.began>kPeerReceiptMs))Fail("tool_world_commit_timeout");
}
std::string ToolChannelJson(){const auto n=ToolNativeRead();char out[1200];
    std::snprintf(out,sizeof(out),"{\"prepared\":%s,\"ready\":%s,\"failed\":%s,\"state\":\"%s\",\"sent\":%u,\"received\":%u,\"rejected\":%u,\"completed\":%u,"
        "\"refused\":%u,\"twinRefused\":%u,\"lastRefusal\":\"%s\",\"recoverRefusals\":%s,\"native\":{\"installed\":%s,\"armed\":%s,\"open\":%s,\"request\":%s,\"pending\":%s,\"applied\":%s,\"failed\":%s,\"retiring\":%s,\"observed\":%u,\"state\":\"%s\"}}",
        stats.prepared?"true":"false",stats.ready?"true":"false",stats.failed?"true":"false",stats.reason,stats.sent,stats.received,stats.rejected,stats.completed,
        stats.refused,stats.twinRefused,stats.lastRefusal,recoverRefusals?"true":"false",
        n.installed?"true":"false",n.armed?"true":"false",n.open?"true":"false",n.request?"true":"false",n.pending?"true":"false",n.applied?"true":"false",
        n.failed?"true":"false",n.retiring?"true":"false",n.observed,n.reason);
    // Twin census of the active level's hack stations, the twin hack lever and LogicOnce watches.
    std::string s(out);s.pop_back();return s+","+ToolNativeStationsJson()+"}";
}
}
