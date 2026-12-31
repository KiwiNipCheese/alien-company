#include "net/pickup_channel.h"
#include "net/session_timeouts.h"
#include "net/pickup_ledger.h"
#include "net/player_channel.h"
#include "net/load_channel.h"
#include "net/transport.h"
#include "net/world_channel_replay.h"
#include "game/pickup_native.h"
#include "game/character_spawn.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
using namespace aimp::session_timeouts;

namespace aimp {namespace {
PickupChannelSnapshot stats;
pickup_wire::LoadKey load;pickup_wire::Epoch local,remote;
uint64_t self=0,peer=0;bool opened=false,offline=false;
pickup_ledger::Ledger ledger;
struct Exchange {pickup_wire::Packet request;bool active=false,result=false,sent=false;uint32_t started=0,nextSend=0;};   // sent: the transport has the request
std::atomic<bool> atOnce{false};     // [net] pickup_at_once (PickupChannelConfigure, session.cpp): the friend's own loot does not wait for the host
Exchange outgoing;uint32_t remoteReservedAt=0;
bool Has(const uint64_t* ids,unsigned count,uint64_t id){if(!ids)return false;for(unsigned i=0;i<count;++i)if(ids[i]==id)return true;return false;}
void Fail(const char* why){if(!stats.failed){AIMP_WARN("pickup channel: failed: %s",why);stats.failed=true;stats.ready=false;stats.reason=why;PickupNativeClear();}}
bool Current(){if(offline)return WorldChannelReplayLeaseCurrent(peer,remote.session,local.session,local.generation,remote.generation);
    const auto l=LoadChannelRead();const auto p=PlayerChannelAdmissionRead();
    return l.enabled&&l.gameplayReady&&!l.restartRequired&&l.host==load.host&&l.hostNonce==load.hostNonce&&
        l.clientNonce==load.clientNonce&&l.sequence==load.sequence&&p.bound&&!p.failed&&
        p.host==load.host&&p.peer==peer&&p.localEpoch==local.session&&p.peerEpoch==remote.session&&
        p.generation==local.generation&&p.peerGeneration==remote.generation&&CharacterSpawnGeneration()==local.generation;
}
bool Send(uint64_t id,pickup_wire::Packet packet){
    if(packet.kind==pickup_wire::Kind::Request){const uint32_t age=GetTickCount()-packet.sourceMs;packet.age=uint16_t(age>65535?65535:age);}
    uint8_t bytes[pickup_wire::MaxBytes];const auto n=pickup_wire::Encode(packet,bytes,sizeof(bytes));
    if(n&&(offline||SteamTransport::Get().Send(id,bytes,n,P2PSend::Reliable))){++stats.sent;return true;}return false;
}
bool CollectorEpoch(const pickup_wire::Packet& p,bool remoteCollector){return p.load==load&&
    p.source==(remoteCollector?remote:local)&&p.target==(remoteCollector?local:remote);}
void Reply(const pickup_wire::Packet& request,pickup_wire::Kind kind){auto p=request;p.kind=kind;Send(peer,p);}
bool Reserve(const pickup_wire::Packet& p,unsigned collector){
    auto& c=ledger.collectors[collector];
    if(p.transaction==c.highest){
        if(!pickup_wire::SameRequest(c.request,p)){++stats.rejected;return false;}
        if(collector)Reply(p,c.denied?pickup_wire::Kind::Deny:pickup_wire::Kind::Permit);
        else if(!c.finished)PickupNativeAuthorize(p.transaction,!c.denied);
        return true;
    }
    // Its copy here may be held by an animation or a grab, or be behind: no reason to refuse what is the friend's own and in its hands.
    const bool follow=collector&&!offline;if(follow)ledger.Follow(collector,p);
    if(p.transaction<c.highest||c.pending){++stats.rejected;return false;}
    uint32_t initial=follow?p.requested:0;
    const bool admitted=follow||((!collector||PlayerChannelAdmitInteraction(peer,p.source.session,p.sourceMs,p.age,GetTickCount()))&&
        PickupNativeCheck(p,collector!=0,peer,initial));
    auto decision=admitted?ledger.Reserve(collector,p,initial):pickup_ledger::Ledger::Decision::Invalid;
    if(decision==pickup_ledger::Ledger::Decision::Invalid){
        if(!ledger.Deny(collector,p)){++stats.rejected;return false;}decision=pickup_ledger::Ledger::Decision::Denied;
    }
    if(decision!=pickup_ledger::Ledger::Decision::Permit&&decision!=pickup_ledger::Ledger::Decision::Denied){++stats.rejected;return false;}
    const bool allowed=decision==pickup_ledger::Ledger::Decision::Permit;
    if(collector){remoteReservedAt=GetTickCount();Reply(p,allowed?pickup_wire::Kind::Permit:pickup_wire::Kind::Deny);}
    else if(!PickupNativeAuthorize(p.transaction,allowed)){Fail("pickup_local_permit_rejected");return false;}
    return true;
}
}
bool PickupChannelPrepare(uint64_t host,const uint64_t* admitted,unsigned count){
    if(stats.failed)return false;
    const auto native=PickupNativeRead();if(native.failed){Fail(native.reason);return false;}
    if(stats.prepared){if(host!=load.host||!Has(admitted,count,peer)||!Current()){Fail("pickup_admission_changed");return false;}return true;}
    const auto l=LoadChannelRead();const auto p=PlayerChannelAdmissionRead();const auto id=SteamTransport::Get().SelfSteamId();
    if(!host||!id||!l.enabled||!l.gameplayReady||l.restartRequired||!p.ready||p.failed||!p.bound||
       l.host!=host||p.host!=host||!p.peer||!Has(admitted,count,p.peer)||!PickupNativeRetireReady())return false;
    const pickup_wire::LoadKey key{host,l.hostNonce,l.clientNonce,l.sequence};
    const pickup_wire::Epoch own{p.localEpoch,p.generation},other{p.peerEpoch,p.peerGeneration};
    if(!PickupNativeArm(key,own,other,p.peer))return false;
    load=key;local=own;remote=other;self=id;peer=p.peer;stats.prepared=stats.ready=true;stats.reason="prepared_input_closed";return true;
}
bool PickupChannelGameplayOpen(){
    if(!stats.prepared||stats.failed||!Current())return false;
    if(opened)return true;if(!PickupNativeOpen())return false;opened=true;stats.reason="ready";return true;
}
void PickupChannelReset(){PickupNativeClear();stats={};load={};local={};remote={};self=peer=0;opened=offline=false;
    ledger={};outgoing={};remoteReservedAt=0;}
bool PickupChannelRetireReady(){return PickupNativeRetireReady();}
void PickupChannelConfigure(bool on){atOnce=on;}
bool PickupChannelReplayBind(const pickup_wire::LoadKey& key,const pickup_wire::Epoch& own,const pickup_wire::Epoch& other,uint64_t id){
    if(stats.prepared||stats.failed||!WorldChannelReplayLeaseCurrent(id,other.session,own.session,own.generation,other.generation)||
       !PickupNativeRetireReady()||!PickupNativeArm(key,own,other,id)||!PickupNativeOpen())return false;
    load=key;local=own;remote=other;peer=id;self=key.host;offline=opened=true;stats.prepared=stats.ready=true;stats.reason="offline_collector_receipts_ready";return true;
}
bool PickupChannelReplayAdmitted(const pickup_wire::Packet& p){const auto& c=ledger.collectors[1];return offline&&!stats.failed&&Current()&&
    pickup_wire::SameRequest(c.request,p)&&(c.pending||c.denied||c.finished);}
bool PickupChannelReplayCompleted(const pickup_wire::Packet& p){const auto& c=ledger.collectors[1];return offline&&!stats.failed&&Current()&&c.finished&&
    pickup_wire::SameRequest(c.result,p)&&c.result.granted==p.granted&&c.result.remaining==p.remaining;}
PickupChannelSnapshot PickupChannelRead(){return stats;}
bool PickupChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||pickup_wire::Get(data,4)!=pickup_wire::Magic)return false;
    pickup_wire::Packet p;
    if(!stats.prepared||!opened||stats.failed||sender!=peer||!Current()||!pickup_wire::Decode(data,size,p)||
       pickup_catalog::Index(p.path)<0){++stats.rejected;return true;}
    ++stats.received;
    if(self==load.host){
        if(!CollectorEpoch(p,true)){++stats.rejected;return true;}
        if(p.kind==pickup_wire::Kind::Request){Reserve(p,1);return true;}
        if(p.kind==pickup_wire::Kind::Result){
            if(!ledger.Finish(1,p)){++stats.rejected;return true;}
            remoteReservedAt=0;Reply(p,pickup_wire::Kind::Ack);return true;
        }
    }else if(sender==load.host&&CollectorEpoch(p,false)&&!offline&&atOnce.load()){return true;     // taken already
    }else if(sender==load.host&&CollectorEpoch(p,false)&&outgoing.active&&pickup_wire::SameRequest(outgoing.request,p)){
        if(p.kind==pickup_wire::Kind::Permit||p.kind==pickup_wire::Kind::Deny){
            if(!outgoing.result&&!PickupNativeAuthorize(p.transaction,p.kind==pickup_wire::Kind::Permit))Fail("pickup_native_permit_rejected");
            return true;
        }
        if(p.kind==pickup_wire::Kind::Ack&&outgoing.result){const auto n=PickupNativeRead();
            if(n.result&&p.granted==n.request.granted&&p.remaining==n.request.remaining&&PickupNativeAcknowledge(p.transaction)){
                stats.granted+=p.granted;outgoing={};stats.reason="ready";return true;}
        }
    }
    ++stats.rejected;return true;
}
void PickupChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady){
    // Native trigger phase, not this tick, releases references after reset.
    if(stats.failed)return;
    if(!PickupChannelPrepare(host,admitted,count))return;
    if(!gameplayReady||!opened)return;
    const auto now=GetTickCount();const auto n=PickupNativeRead();
    if(n.failed){Fail(n.reason);return;}
    if(!n.armed||!n.open){Fail("pickup_native_authority_lost");return;}
    // Readback may already be available while the original native references
    // are still being destroyed. Do not send or acknowledge that result early.
    if(n.retiring)return;
    if(offline&&(n.pending||n.result)){Fail("pickup_unrecorded_local_request_during_replay");return;}
    if((n.pending||n.result)&&self!=load.host&&atOnce.load()){
        // The friend's own loot: told to the host and taken in the same frame. Request and result travel on the ordered transport, so
        // nothing has to come back, and the next item can be taken at once (while a receipt was on its way a press did nothing).
        if(!outgoing.active||outgoing.request.transaction!=n.request.transaction){outgoing={};outgoing.active=true;outgoing.started=now;outgoing.request=n.request;
            outgoing.request.kind=pickup_wire::Kind::Request;outgoing.request.granted=outgoing.request.remaining=0;}
        if(!outgoing.sent)outgoing.sent=Send(peer,outgoing.request);
        if(outgoing.sent&&n.pending)PickupNativeAuthorize(n.request.transaction,true);
        if(outgoing.sent&&n.result&&(outgoing.result||(outgoing.result=Send(peer,n.request)))&&PickupNativeAcknowledge(n.request.transaction)){
            stats.granted+=n.request.granted;
            AIMP_INFO("pickup: %u of item %08X taken %u ms after the press",n.request.granted,n.request.itemKey,now-n.request.sourceMs);
            outgoing={};stats.reason="ready";}
    }else if(n.pending||n.result){
        if(!outgoing.active){outgoing={};outgoing.active=true;outgoing.request=n.request;outgoing.request.kind=pickup_wire::Kind::Request;
            outgoing.request.granted=outgoing.request.remaining=0;outgoing.started=outgoing.nextSend=now;}
        if(!pickup_wire::SameRequest(outgoing.request,n.request)){Fail("pickup_native_transaction_changed");return;}
        if(n.result){if(!outgoing.result)outgoing.nextSend=now;outgoing.result=true;
            if(self==load.host){
                if(!ledger.Finish(0,n.request)||!PickupNativeAcknowledge(n.request.transaction)){Fail("pickup_local_result_unproven");return;}
                stats.granted+=n.request.granted;outgoing={};
            }else if(static_cast<int32_t>(now-outgoing.nextSend)>=0){Send(peer,n.request);outgoing.nextSend=now+100;}
        }else if(self==load.host){if(!Reserve(outgoing.request,0)){Fail("pickup_local_reservation_failed");return;}}
        else if(static_cast<int32_t>(now-outgoing.nextSend)>=0){Send(peer,outgoing.request);outgoing.nextSend=now+100;}
    }
    if(outgoing.active&&now-outgoing.started>kPeerReceiptMs){Fail("pickup_result_ack_timeout");return;}
    auto& collector=ledger.collectors[1];
    if(self==load.host&&!offline&&atOnce.load()&&collector.pending&&now-remoteReservedAt>kPeerReceiptMs)collector.pending=false;   // it never finished that one: nothing here waits for it
    if(!collector.finished&&(collector.pending||collector.denied)&&now-remoteReservedAt>kPeerReceiptMs){Fail("pickup_remote_result_timeout");return;}
}
std::string PickupChannelJson(){const auto n=PickupNativeRead();char out[1024];
    std::snprintf(out,sizeof(out),"{\"prepared\":%s,\"ready\":%s,\"failed\":%s,\"state\":\"%s\",\"sent\":%u,\"received\":%u,\"rejected\":%u,\"granted\":%u,\"native\":{\"installed\":%s,\"armed\":%s,\"open\":%s,\"pending\":%s,\"result\":%s,\"retiring\":%s,\"failed\":%s,\"observed\":%u,\"state\":\"%s\",\"transaction\":%llu,\"item\":%u,\"requested\":%u,\"granted\":%u,\"remaining\":%u}}",
        stats.prepared?"true":"false",stats.ready?"true":"false",stats.failed?"true":"false",stats.reason,stats.sent,stats.received,stats.rejected,stats.granted,
        n.installed?"true":"false",n.armed?"true":"false",n.open?"true":"false",n.pending?"true":"false",n.result?"true":"false",n.retiring?"true":"false",n.failed?"true":"false",n.observed,n.reason,
        n.request.transaction,n.request.itemKey,n.request.requested,n.request.granted,n.request.remaining);
    return out;
}
}
