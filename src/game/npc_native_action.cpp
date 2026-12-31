#include "game/npc_native_action.h"
#include "game/alien_activity_descriptor.h"
#include "game/player_hiding_kill_native.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "net/native_action_wire.h"
#include "net/transport.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
using namespace native_action_wire;
uintptr_t base=0;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}

// The registry entry of a generic actor's body (npc_position_native.h), or 0.
bool CaptureBody(uintptr_t body,NpcPositionActor& out){
    const auto generation=CharacterSpawnGeneration();
    for(unsigned i=0;i<18;++i){const auto entry=base+0x1307A48+i*0xB0;if(Word(entry)!=body)continue;
        return npc_position_native::CaptureGeneric(base,entry,generation,Read,out)&&out.body==body;}
    return false;
}
// spec+1C (player) / spec+1F (the engine's own authority byte).
bool OwnedNpc(uintptr_t body,bool owned){uint8_t flags[4]{};const auto profile=Word(body+0x64);
    return Word(body)==base+0xEF5D80&&profile&&Copy(profile+0x1C,flags,4)&&!flags[0]&&(flags[3]!=0)==owned&&Word(profile+4)==1;}

struct HostCurrent {uintptr_t body=0,action=0;uint8_t serial=0;uint32_t revision=0,leaf=0,parent=0,beganMs=0;};
struct Slot {
    uint32_t leaf=0,parent=0;
    bool pending=false;Event begin;uint32_t arrived=0;
    bool active=false;uint32_t revision=0;uintptr_t body=0;uint32_t startedMs=0;float startError=0;
    bool endKnown=false;uint32_t endRevision=0,endMs=0,retireAttempts=0;bool cancelled=false;
};
struct State {
    const char* role="off";bool hostArmed=false,clientArmed=false;
    uint64_t stream=0,authority=0,peer=0;uint32_t sequence=0,revision=0;
    HostCurrent current;
    Event out[8];unsigned outCount=0;
    uint64_t inStream=0;uint32_t inHigh=0;
    Slot slots[2];
    // Host: observed constructions, those captured, and why others were not.
    uint32_t observed=0,captured=0,skipCmd=0,skipPaired=0,skipHidingKill=0,skipNotGeneric=0,decodeRefused=0,ends=0,sent=0,sendFailed=0,overflow=0;
    uint32_t lastHostDurationMs=0;
    // Client: begins received, started natively, too late, failed, finished, cancelled.
    uint32_t received=0,rejected=0,duplicate=0,started=0,late=0,applyFailed=0,finished=0,cancelled=0,retireFailed=0,endsReceived=0,noSlot=0,superseded=0;
    uint32_t lastPlayedMs=0,lastStartLagMs=0;float lastStartError=0,maxStartError=0;
    // Starts of a replica still hidden (+2D9): the host's Alien dropping out of its
    // vent. Their root error is where the replica's exit begins (vent travel follow).
    uint32_t startsHidden=0;float maxStartErrorHidden=0;
    const char* lastRefusal="none";
} st;
std::atomic<uintptr_t> ownedBody{0};

void Push(const Event& e){
    if(st.outCount>=std::size(st.out)){std::memmove(st.out,st.out+1,sizeof(Event)*(std::size(st.out)-1));--st.outCount;++st.overflow;}
    st.out[st.outCount++]=e;
}
// Host: the current 18 left +36C (destroyed or replaced): End of its revision.
void HostEndCheck(uint32_t now){
    auto& c=st.current;if(!c.revision)return;
    if(Word(c.body+0x36C)==c.action&&Word(c.action)==base+0xEADB58&&Byte(c.action+0x19)==c.serial&&Byte(c.action+0x1A)==18)return;
    Event e;e.type=Type::End;e.revision=c.revision;e.sourceMs=now;e.leaf=c.leaf;e.parent=c.parent;
    Push(e);++st.ends;st.lastHostDurationMs=now-c.beganMs;c={};
}
Slot* SlotOf(uint32_t leaf,uint32_t parent,bool create){
    for(auto& s:st.slots)if(s.leaf==leaf&&s.parent==parent)return &s;
    if(!create)return nullptr;
    for(auto& s:st.slots)if(!s.leaf&&!s.active){s={};s.leaf=leaf;s.parent=parent;return &s;}
    return nullptr;
}
}

void NpcNativeActionObserved(uintptr_t module,uintptr_t action,const void* description,uint32_t extra){
    if(!module||!action||!description)return;if(!base)base=module;if(base!=module)return;
    {AcquireSRWLockShared(&lock);const bool armed=st.hostArmed;ReleaseSRWLockShared(&lock);if(!armed)return;}
    const auto body=Word(action+4);
    if(Word(action)!=base+0xEADB58||Byte(action+0x1A)!=18||!OwnedNpc(body,true))return;
    const char* skip=nullptr;NpcPositionActor actor;AlienActivityDescriptor d;
    if(Word(body+0x3570)||Word(body+0x3574))skip="cmd";                     // the authored command path (286010)
    else if(Byte(body+0x297))skip="paired";
    else if(!CaptureBody(body,actor))skip="not_generic";
    else if(PlayerHidingKillNativeOwns(actor))skip="hiding_kill";
    else if(!AlienActivityDescriptorDecode(base,description,extra,d))skip="decode";
    const auto now=GetTickCount();
    Lock l;++st.observed;
    if(skip){
        if(!std::strcmp(skip,"cmd"))++st.skipCmd;else if(!std::strcmp(skip,"paired"))++st.skipPaired;else if(!std::strcmp(skip,"hiding_kill"))++st.skipHidingKill;
        else if(!std::strcmp(skip,"not_generic"))++st.skipNotGeneric;else ++st.decodeRefused;
        return;
    }
    if(!st.hostArmed)return;
    HostEndCheck(now);
    if(st.current.revision){   // replaced within the same frame: retire the old one first
        Event end;end.type=Type::End;end.revision=st.current.revision;end.sourceMs=now;end.leaf=st.current.leaf;end.parent=st.current.parent;Push(end);++st.ends;}
    Event e;e.type=Type::Begin;e.revision=++st.revision;if(!e.revision)e.revision=++st.revision;e.sourceMs=now;e.leaf=actor.leaf;e.parent=actor.parent;
    std::memcpy(e.root,actor.root,12);e.yaw=actor.yaw;e.hiddenBody=Byte(body+0x2D9)!=0;e.hiddenMode=Byte(body+0x2DA)!=0;e.descriptor=d;
    Push(e);++st.captured;
    st.current={body,action,Byte(action+0x19),e.revision,actor.leaf,actor.parent,now};
    if(st.captured<=8)AIMP_INFO("native action: host Alien action18 revision %u captured (hidden %d/%d, root %.2f,%.2f,%.2f)",
        e.revision,int(e.hiddenBody),int(e.hiddenMode),e.root[0],e.root[1],e.root[2]);
}
void NpcNativeActionReset(){
    Lock l;st.hostArmed=st.clientArmed=false;st.role="off";st.outCount=0;st.current={};st.authority=0;st.inStream=0;st.inHigh=0;
    for(auto& s:st.slots){s.pending=false;s.endKnown=false;if(!s.active)s={};}
}
void NpcNativeActionTick(uint64_t authority,const uint64_t* admitted,unsigned count){
    if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto self=SteamTransport::Get().SelfSteamId();const auto r=FullPlayerRemoteGetSnapshot();
    bool peerAdmitted=false;for(unsigned i=0;i<count;++i)peerAdmitted|=admitted&&admitted[i]&&admitted[i]==r.peerId;
    const bool bound=r.active&&r.bound&&!r.restartRequired&&!r.inputRevoked&&peerAdmitted&&r.generation==CharacterSpawnGeneration();
    Event send[std::size(st.out)];unsigned sending=0;uint64_t peer=0;
    {Lock l;
        if(!authority||!self){st.hostArmed=st.clientArmed=false;st.role="off";st.outCount=0;return;}
        if(st.authority!=authority){st.authority=authority;st.inStream=0;st.inHigh=0;st.outCount=0;st.current={};}
        if(authority!=self){st.role="client";st.hostArmed=false;st.clientArmed=bound&&r.peerId==authority;st.outCount=0;return;}
        st.role="host";st.clientArmed=false;st.hostArmed=bound;
        if(!bound){st.outCount=0;st.current={};return;}
        if(!st.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);st.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        HostEndCheck(GetTickCount());peer=r.peerId;
        for(unsigned i=0;i<st.outCount;++i){auto e=st.out[i];e.stream=st.stream;e.sequence=++st.sequence;if(!e.sequence)e.sequence=++st.sequence;send[sending++]=e;}
        st.outCount=0;
    }
    for(unsigned i=0;i<sending;++i){uint8_t bytes[MaxBytes];const auto n=Encode(send[i],bytes,sizeof(bytes));
        const bool ok=n&&SteamTransport::Get().Send(peer,bytes,n,P2PSend::Reliable);
        Lock l;if(ok)++st.sent;else ++st.sendFailed;}
}
bool NpcNativeActionReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||npc_position::Get(data,4)!=Magic)return false;
    Event e;const bool decoded=Decode(data,size,e);const auto now=GetTickCount();
    Lock l;
    if(!decoded){++st.rejected;st.lastRefusal="malformed";return true;}
    if(!st.clientArmed||sender!=st.authority){++st.rejected;st.lastRefusal="not_client_of_sender";return true;}
    if(st.inStream!=e.stream){st.inStream=e.stream;st.inHigh=0;}
    if(st.inHigh&&int32_t(e.sequence-st.inHigh)<=0){++st.duplicate;return true;}
    st.inHigh=e.sequence;
    auto* s=SlotOf(e.leaf,e.parent,e.type==Type::Begin);if(!s){++st.noSlot;return true;}
    if(e.type==Type::Begin){++st.received;if(s->pending)++st.superseded;s->pending=true;s->begin=e;s->arrived=now;}
    else{++st.endsReceived;s->endKnown=true;s->endRevision=e.revision;s->endMs=e.sourceMs;}
    return true;
}
NpcNativeActionPhase NpcNativeActionSchedulePhase(const NpcPositionActor& a,uint32_t presented){
    if(!base||!a.body||a.kind!=1)return NpcNativeActionPhase::None;
    Slot s;
    {AcquireSRWLockShared(&lock);const bool armed=st.clientArmed;Slot* p=nullptr;
        for(auto& x:st.slots)if(x.leaf==a.leaf&&x.parent==a.parent){p=&x;break;}
        if(p)s=*p;ReleaseSRWLockShared(&lock);if(!p||(!armed&&!s.active))return NpcNativeActionPhase::None;}
    if(s.active){
        const auto state=s.body==a.body?AlienActivityAnimationGenericRead(a,s.revision):AlienActivityGenericState::None;
        if(state==AlienActivityGenericState::Playing){
            // The host's controller replaced its 18 (a vent entry continues as hidden
            // travel 75): ours would hold its last frame, so it retires at End's
            // presented time.
            if(s.endKnown&&s.endRevision==s.revision&&EndOverdue(s.endMs,presented))return NpcNativeActionPhase::Retire;
            return NpcNativeActionPhase::Owns;
        }
        Lock l;auto* p=SlotOf(a.leaf,a.parent,false);
        if(p&&p->active&&p->revision==s.revision){
            p->active=false;ownedBody.store(0);
            if(state==AlienActivityGenericState::Failed){++st.applyFailed;st.lastRefusal="replayed_action_failed";}
            else{++st.finished;st.lastPlayedMs=GetTickCount()-p->startedMs;}
            if(p->endKnown&&p->endRevision==p->revision)p->endKnown=false;
        }
        s.active=false;if(p)s=*p;
    }
    if(!s.pending)return NpcNativeActionPhase::None;
    const auto timing=BeginTiming(s.begin.sourceMs,presented);
    if(timing==Start::Wait){
        // A Begin the clock never reaches (no timeline) is the ordinary follow's.
        if(uint32_t(GetTickCount()-s.arrived)<=1500)return NpcNativeActionPhase::None;
    }
    if(timing!=Start::Now){
        Lock l;auto* p=SlotOf(a.leaf,a.parent,false);
        if(p&&p->pending&&p->begin.revision==s.begin.revision){p->pending=false;++st.late;st.lastRefusal=timing==Start::Late?"begin_presented_late":"begin_never_presented";}
        return NpcNativeActionPhase::None;
    }
    return NpcNativeActionPhase::Start;
}
bool NpcNativeActionStart(const NpcPositionActor& a){
    Event begin;uint32_t arrived=0;
    {Lock l;auto* p=SlotOf(a.leaf,a.parent,false);if(!p||!p->pending||p->active)return false;begin=p->begin;arrived=p->arrived;p->pending=false;}
    float root[3]{};const bool rootValid=Copy(a.body+0x70,root,12);
    const float error=rootValid?npc_position::Distance(root,begin.root):-1.f;
    const bool fromHidden=Byte(a.body+0x2D9)!=0;
    const bool ok=AlienActivityAnimationGenericApply(a,begin.revision,begin.descriptor);
    const auto now=GetTickCount();
    Lock l;auto* p=SlotOf(a.leaf,a.parent,false);
    if(!ok){++st.applyFailed;st.lastRefusal=AlienActivityAnimationRead().reason;
        AIMP_WARN("native action: replica action18 revision %u refused (%s); the ordinary follow continues",begin.revision,st.lastRefusal);return false;}
    ++st.started;st.lastStartError=error;if(error>st.maxStartError)st.maxStartError=error;st.lastStartLagMs=now-arrived;
    if(fromHidden){++st.startsHidden;if(error>st.maxStartErrorHidden)st.maxStartErrorHidden=error;}
    if(p){p->active=true;p->revision=begin.revision;p->body=a.body;p->startedMs=now;p->startError=error;p->cancelled=false;p->retireAttempts=0;}
    ownedBody.store(a.body);
    if(st.started<=8)AIMP_INFO("native action: replica action18 revision %u started natively (root %.2f m from the host's, %u ms after arrival, %s)",begin.revision,error,now-arrived,fromHidden?"from hidden":"visible");
    return true;
}
bool NpcNativeActionPendingRoot(const NpcPositionActor& a,float root[3]){
    AcquireSRWLockShared(&lock);bool found=false;
    for(const auto& s:st.slots)if(s.leaf==a.leaf&&s.parent==a.parent&&s.pending&&!s.active){memcpy(root,s.begin.root,12);found=true;break;}
    ReleaseSRWLockShared(&lock);return found;
}
bool NpcNativeActionCancel(const NpcPositionActor& a){
    uint32_t revision=0;
    {AcquireSRWLockShared(&lock);for(const auto& s:st.slots)if(s.active&&s.body==a.body)revision=s.revision;ReleaseSRWLockShared(&lock);}
    return revision&&AlienActivityAnimationGenericCancel(a,revision);
}
void NpcNativeActionRetired(const NpcPositionActor& a,bool transitioned){
    Lock l;auto* p=SlotOf(a.leaf,a.parent,false);if(!p||!p->active||p->body!=a.body)return;
    if(!transitioned&&++p->retireAttempts<30)return;   // the transition waits (special condition); bounded
    if(transitioned){++st.cancelled;st.lastPlayedMs=GetTickCount()-p->startedMs;}
    else{++st.retireFailed;st.lastRefusal="replayed_action_retire_failed";}
    p->active=false;p->endKnown=false;ownedBody.store(0);
}
bool NpcNativeActionWindingDown(){AcquireSRWLockShared(&lock);const bool off=!st.clientArmed;ReleaseSRWLockShared(&lock);return off;}
bool NpcNativeActionOwns(const NpcPositionActor& a){
    if(!a.body||ownedBody.load()!=a.body)return false;
    uint32_t revision=0;
    {AcquireSRWLockShared(&lock);for(const auto& s:st.slots)if(s.active&&s.body==a.body)revision=s.revision;ReleaseSRWLockShared(&lock);}
    return revision&&AlienActivityAnimationGenericRead(a,revision)==AlienActivityGenericState::Playing;
}
std::string NpcNativeActionJson(){
    char row[1280];const auto animation=AlienActivityAnimationRead();
    Lock l;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"role\":\"%s\",\"hostArmed\":%s,\"clientArmed\":%s,\"available\":%s,"
        "\"host\":{\"observed\":%u,\"captured\":%u,\"skipCmd\":%u,\"skipPaired\":%u,\"skipHidingKill\":%u,\"skipNotGeneric\":%u,\"decodeRefused\":%u,"
        "\"ends\":%u,\"sent\":%u,\"sendFailed\":%u,\"overflow\":%u,\"current\":%u,\"lastDurationMs\":%u},"
        "\"client\":{\"received\":%u,\"endsReceived\":%u,\"rejected\":%u,\"duplicate\":%u,\"noSlot\":%u,\"superseded\":%u,\"started\":%u,\"late\":%u,"
        "\"applyFailed\":%u,\"finished\":%u,\"cancelled\":%u,\"retireFailed\":%u,\"owning\":%s,\"lastPlayedMs\":%u,\"lastStartLagMs\":%u,\"lastStartErrorM\":%.3f,\"maxStartErrorM\":%.3f,\"startsHidden\":%u,\"maxStartErrorHiddenM\":%.3f,"
        "\"lastRefusal\":\"%s\"},\"animation\":{\"starts\":%llu,\"releases\":%llu,\"active\":%s,\"failed\":%s,\"reason\":\"%s\"}}",
        st.role,st.hostArmed?"true":"false",st.clientArmed?"true":"false",animation.available?"true":"false",
        st.observed,st.captured,st.skipCmd,st.skipPaired,st.skipHidingKill,st.skipNotGeneric,st.decodeRefused,st.ends,st.sent,st.sendFailed,st.overflow,
        st.current.revision,st.lastHostDurationMs,
        st.received,st.endsReceived,st.rejected,st.duplicate,st.noSlot,st.superseded,st.started,st.late,st.applyFailed,st.finished,st.cancelled,st.retireFailed,
        ownedBody.load()?"true":"false",st.lastPlayedMs,st.lastStartLagMs,st.lastStartError,st.maxStartError,st.startsHidden,st.maxStartErrorHidden,st.lastRefusal,
        static_cast<unsigned long long>(animation.starts),static_cast<unsigned long long>(animation.releases),
        animation.active?"true":"false",animation.failed?"true":"false",animation.reason);
    return row;
}
}
