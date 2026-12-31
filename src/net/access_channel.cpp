#include "net/access_channel.h"
#include "net/access_wire.h"
#include "net/load_channel.h"
#include "net/transport.h"
#include "game/access_native.h"
#include "game/door_trace.h"
#include "game/door_catalog.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp {namespace {
constexpr uint32_t SendApartMs=30;     // a change goes out in its own frame; two of them at least this far apart
constexpr uint32_t SendEveryMs=250,RequestTimeoutMs=3000,RequestMaxAgeMs=2000;
struct Stats {
    bool active=false,host=false;uint64_t peer=0;unsigned sent=0,received=0,rejected=0,stateApplied=0;
    unsigned requestsSent=0,requestsReceived=0,requestsApplied=0,requestsDenied=0,requestsExpired=0;
    unsigned partyMerges=0;int lastRequestIndex=-1;const char* lastOutcome="none";const char* reason="idle";
} stats;
access_wire::LoadKey key;uint32_t sequence=0,nextSend=0,lastPeerSequence=0;
// What the partner was told last. Anything else goes out at once: an unlocked door waited up to 250 ms for the next round.
struct Told {bool any=false;uint32_t at=0;access_wire::Bitmap known{},values{};access_wire::Party party;access_wire::Gear gear;uint32_t outcome=0;} told;
bool News(const Told& now_,uint32_t now){return told.any&&uint32_t(now-told.at)>=SendApartMs&&
    (told.known!=now_.known||told.values!=now_.values||!(told.party==now_.party)||!(told.gear==now_.gear)||told.outcome!=now_.outcome);}
// Host
access_wire::Party clientParty;access_wire::Gear clientGear;access_wire::GearParty gearParty;bool clientPartyKnown=false;uint32_t lastRequestId=0,outcomeId=0;access_wire::Outcome outcome=access_wire::Outcome::None;
// Client
struct Pending {bool active=false;uint32_t id=0,started=0;AccessLocalRequest request;} pending;uint32_t nextRequestId=0;
access_wire::Party hostParty;bool hostStateKnown=false;
bool CurrentKey(uint64_t host,access_wire::LoadKey& out){
    const auto load=LoadChannelRead();out={load.hostNonce,load.clientNonce,load.sequence};
    return load.enabled&&load.gameplayReady&&!load.restartRequired&&load.host==host&&out.Valid();
}
void Clear(){stats={};key={};told={};sequence=nextSend=lastPeerSequence=0;clientParty={};clientGear={};gearParty={};clientPartyKnown=false;lastRequestId=outcomeId=0;
    outcome=access_wire::Outcome::None;pending={};hostParty={};hostStateKnown=false;
    AccessNativeClearDesired();AccessNativeClearPartyTarget();}
void SendState(const AccessNativeSnapshot& native,const access_wire::Party& unionParty){
    access_wire::State s;s.load=key;s.sequence=++sequence;s.known=native.known;s.values=native.values;s.party=unionParty;s.gear=gearParty.gear;
    s.requestId=outcomeId;s.outcome=outcome;uint8_t bytes[access_wire::StateBytes];const auto n=access_wire::Encode(s,bytes,sizeof(bytes));
    if(n&&SteamTransport::Get().Send(stats.peer,bytes,n,P2PSend::Reliable))++stats.sent;
}
void SendClient(const AccessNativeSnapshot& native,uint32_t now){
    access_wire::Client c;c.load=key;c.sequence=++sequence;c.party=native.party;c.gear=native.gear;
    if(pending.active){c.requestId=pending.id;c.index=uint16_t(pending.request.index);c.value=pending.request.value?1:0;
        const auto age=now-pending.request.capturedMs;c.ageMs=uint16_t(age>65535?65535:age);}
    uint8_t bytes[access_wire::ClientBytes];const auto n=access_wire::Encode(c,bytes,sizeof(bytes));
    if(n&&SteamTransport::Get().Send(stats.peer,bytes,n,P2PSend::Reliable)){++stats.sent;if(pending.active)++stats.requestsSent;}
}
void HostRequest(const access_wire::Client& c){
    if(!c.requestId||c.requestId<=lastRequestId)return;lastRequestId=c.requestId;++stats.requestsReceived;
    const auto native=AccessNativeRead();const unsigned index=c.index;const bool value=c.value!=0;
    float distance=-1;FullPlayerNativeContext context;
    if(FullPlayerCopyContext(context))distance=AccessNativeDoorDistance(access_catalog::DoorOf(index),context.body);
    // The copy may hang behind (a grab, an animation, a latency peak): where the friend itself stands counts too.
    const auto remote=FullPlayerRemoteGetSnapshot();DoorPathSnapshot door;
    if(remote.bound&&access_catalog::DoorOf(index)<door_catalog::Count()&&DoorPathRead(door_catalog::Paths()[access_catalog::DoorOf(index)],door)){
        const float own=DoorDistanceTo(door.entity,remote.target);if(own>=0&&(distance<0||own<distance))distance=own;}
    auto decision=c.ageMs>RequestMaxAgeMs?access_wire::Outcome::Busy:
        access_wire::Decide(index,value,access_wire::Bit(native.known,index),access_wire::Bit(native.values,index),distance);
    if(decision==access_wire::Outcome::Applied&&!AccessNativeQueueWrite(index,value))decision=access_wire::Outcome::Busy;
    outcomeId=c.requestId;outcome=decision;stats.lastRequestIndex=int(index);stats.lastOutcome=access_wire::OutcomeName(decision);
    if(decision==access_wire::Outcome::Applied||decision==access_wire::Outcome::AlreadyThere)++stats.requestsApplied;else ++stats.requestsDenied;
    AIMP_INFO("access: friend's request %s=%u on door %u (copy %.2f m): %s",access_catalog::KindName(access_catalog::KindOf(index)),
        unsigned(value),access_catalog::DoorOf(index),distance,access_wire::OutcomeName(decision));
}
}}
namespace aimp {
void AccessChannelReset(){Clear();}
void AccessChannelTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplayReady){
    const auto self=SteamTransport::Get().SelfSteamId();access_wire::LoadKey current;
    const uint64_t peer=host==self?(count?admitted[0]:0):host;
    if(!gameplayReady||!host||!peer||!CurrentKey(host,current)){if(stats.active)Clear();stats.reason="waiting_gameplay";return;}
    if(!stats.active||!(current==key)||stats.peer!=peer||stats.host!=(host==self)){
        Clear();stats.active=true;stats.host=host==self;stats.peer=peer;key=current;
        AIMP_INFO("access: door access channel open as %s",stats.host?"host":"client");}
    const auto now=GetTickCount();const auto native=AccessNativeRead();
    if(!stats.host){
        // A friend's own unlock/power-on: one request in flight.
        if(pending.active&&now-pending.started>=RequestTimeoutMs){AIMP_INFO("access: the host never answered our request for switch %u of door %u",unsigned(access_catalog::KindOf(pending.request.index)),access_catalog::DoorOf(pending.request.index));pending={};++stats.requestsExpired;stats.lastOutcome="expired";}
        AccessLocalRequest request;
        if(!pending.active&&AccessNativePopRequest(request)){pending={true,++nextRequestId,now,request};stats.lastRequestIndex=int(request.index);nextSend=now;}
        const Told mine{true,now,{},{},native.party,native.gear,0};
        if(int32_t(now-nextSend)>=0||(native.partyValid&&News(mine,now))){nextSend=now+SendEveryMs;SendClient(native,now);told=mine;}
        stats.reason=hostStateKnown?"following_host":"waiting_host_state";return;
    }
    auto unionParty=native.party;if(clientPartyKnown&&access_wire::Merge(unionParty,clientParty))++stats.partyMerges;
    if(native.partyValid){
        gearParty.Observe(0,native.gear);if(clientPartyKnown)gearParty.Observe(1,clientGear);
        AccessNativeSetPartyTarget(unionParty,gearParty.gear);}
    const Told ours{true,now,native.known,native.values,unionParty,gearParty.gear,outcomeId};
    if(int32_t(now-nextSend)>=0||(native.partyValid&&News(ours,now))){nextSend=now+SendEveryMs;if(native.partyValid){SendState(native,unionParty);told=ours;}}
    stats.reason="host";
}
bool AccessChannelReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4)return false;uint32_t magic=0;std::memcpy(&magic,data,4);
    if(magic!=access_wire::StateMagic&&magic!=access_wire::ClientMagic)return false;
    if(!stats.active||sender!=stats.peer){++stats.rejected;return true;}
    if(magic==access_wire::ClientMagic){
        access_wire::Client c;if(!stats.host||!access_wire::Decode(data,size,c)||!(c.load==key)){++stats.rejected;return true;}
        ++stats.received;if(c.sequence<=lastPeerSequence)return true;lastPeerSequence=c.sequence;
        clientParty=c.party;clientGear=c.gear;clientPartyKnown=true;HostRequest(c);return true;
    }
    access_wire::State s;if(stats.host||!access_wire::Decode(data,size,s)||!(s.load==key)){++stats.rejected;return true;}
    ++stats.received;if(s.sequence<=lastPeerSequence)return true;lastPeerSequence=s.sequence;
    AccessNativeSetDesired(s.known,s.values);AccessNativeSetPartyTarget(s.party,s.gear);hostParty=s.party;hostStateKnown=true;++stats.stateApplied;
    if(pending.active&&s.requestId==pending.id&&s.outcome!=access_wire::Outcome::None){
        stats.lastOutcome=access_wire::OutcomeName(s.outcome);
        AIMP_INFO("access: the host's answer to our %s=%u on door %u: %s",access_catalog::KindName(access_catalog::KindOf(pending.request.index)),unsigned(pending.request.value),access_catalog::DoorOf(pending.request.index),stats.lastOutcome);
        if(s.outcome==access_wire::Outcome::Applied||s.outcome==access_wire::Outcome::AlreadyThere)++stats.requestsApplied;else ++stats.requestsDenied;
        pending={};
    }
    return true;
}
std::string AccessChannelJson(){
    const auto n=AccessNativeRead();unsigned opens=0,closes=0,captured=0;DoorGateCounters(opens,closes,captured);const auto starts=DoorStartsRead();
    auto hex=[](const access_wire::Bitmap& b){std::string s;char h[3];for(auto v:b){snprintf(h,sizeof(h),"%02x",v);s+=h;}return s;};
    std::string keycards="[";for(unsigned i=0;i<n.party.keycards;++i){if(i)keycards+=",";keycards+=std::to_string(n.party.uids[i]);}keycards+="]";
    std::string levels="[";for(unsigned t=0;t<access_wire::Tools;++t){if(t)levels+=",";levels+=std::to_string(n.party.levels[t]);}levels+="]";
    unsigned known=0,locked=0;for(unsigned i=0;i<access_wire::Bits;++i){known+=access_wire::Bit(n.known,i);locked+=access_wire::Bit(n.values,i);}
    char head[1600];snprintf(head,sizeof(head),
        "{\"active\":%s,\"role\":\"%s\",\"reason\":\"%s\",\"sent\":%u,\"received\":%u,\"rejected\":%u,\"stateApplied\":%u,"
        "\"requestsSent\":%u,\"requestsReceived\":%u,\"requestsApplied\":%u,\"requestsDenied\":%u,\"requestsExpired\":%u,\"lastRequestIndex\":%d,\"lastOutcome\":\"%s\",\"partyMerges\":%u,"
        "\"native\":{\"installed\":%s,\"gateClosed\":%s,\"reason\":\"%s\",\"resolved\":%u,\"known\":%u,\"set\":%u,\"applied\":%u,\"applyFailed\":%u,\"blocked\":%u,\"captured\":%u,\"echoes\":%u,\"hostWrites\":%u,\"grants\":%u,\"desiredDiff\":%u},"
        "\"doorGate\":{\"blockedOpens\":%u,\"blockedCloses\":%u,\"captured\":%u,\"followed\":%u,\"held\":%u,\"starts\":%u,\"startMs\":%u,\"startMaxMs\":%u,\"startSlow\":%u,\"startDoor\":%d},\"toolsHas\":%u,",
        stats.active?"true":"false",stats.host?"host":"client",stats.reason,stats.sent,stats.received,stats.rejected,stats.stateApplied,
        stats.requestsSent,stats.requestsReceived,stats.requestsApplied,stats.requestsDenied,stats.requestsExpired,stats.lastRequestIndex,stats.lastOutcome,stats.partyMerges,
        n.installed?"true":"false",n.gateClosed?"true":"false",n.reason,n.resolved,known,locked,n.applied,n.applyFailed,n.blocked,n.captured,n.echoes,n.hostWrites,n.grants,n.desiredDiff,
        opens,closes,captured,DoorGateFollowed(),DoorGateHeld(),starts.count,starts.lastMs,starts.maxMs,starts.slow,starts.door,unsigned(n.party.toolsHas));
    return std::string(head)+"\"keycards\":"+keycards+",\"toolLevels\":"+levels+",\"switchKnown\":\""+hex(n.known)+"\",\"switchValues\":\""+hex(n.values)+
        "\",\"gear\":"+AccessNativeGearJson()+",\"doors\":"+AccessNativeDoorsJson()+"}";
}
}
