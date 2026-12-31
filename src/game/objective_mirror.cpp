#include "game/objective_mirror.h"
#include "game/objective_state.h"
#include "game/active_level.h"
#include "net/objective_wire.h"
#include "net/transport.h"
#include "core/code_signature.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

namespace aimp { namespace {
namespace os=objective_state;
namespace ow=objective_wire;
uintptr_t base=0;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uintptr_t Base(){if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));return base;}

constexpr uint32_t kHeartbeatMs=2000;      // host: resend the current revision
constexpr uint32_t kStaleMs=6000;          // client: apply only a snapshot heard from within this window
constexpr uint32_t kStuckMs=5000;          // client: a revision that never converges pauses its apply this long
constexpr unsigned kAttemptsPerRevision=40;

enum class Side : uint8_t {Off,Host,Client};
Side side=Side::Off;uint64_t authority=0;bool gameplay=false;
struct Peer {uint64_t id=0;uint32_t revision=0,sentAt=0;};
Peer peers[4];unsigned peerCount=0;

// The natives (game/objective_state.h), verified once against the retail bytes. Verify runs on the first CATHODE
// pass, which may follow full_player_held's 410420 detour (admission): the mod's own detour passes there.
int nativeOk=-1;const char* nativeWhy="unchecked";
bool Matches(uint32_t rva,const char* bytes,unsigned n){uint8_t b[24]{};
    return n<=sizeof(b)&&Copy(base+rva,b,n)&&code_signature::MatchesHere(b,reinterpret_cast<const uint8_t*>(bytes),n,base+rva);}
bool MatchesGlobal(uint32_t rva,const char* head,unsigned headBytes,uint32_t global,const char* tail,unsigned tailBytes){
    // head, then the relocated VA of a global (its RVA + the live base), then tail.
    return Matches(rva,head,headBytes)&&Word(base+rva+headBytes)==base+global&&Matches(rva+headBytes+4,tail,tailBytes);
}
bool MatchesWorld(uint32_t rva,const char* head,unsigned headBytes,const char* tail,unsigned tailBytes){
    return MatchesGlobal(rva,head,headBytes,os::kWorld,tail,tailBytes);
}
void Verify(){
    if(nativeOk>=0)return;
    struct Check {uint32_t rva;const char* bytes;unsigned n;const char* what;};
    static const Check checks[]={
        {os::kSetPrimary,"\x53\x55\x8B\x6C\x24\x0C\x56\x57\x8B\xF9\x8D\xB7\xB4\x2D\x00\x00",16,"set_primary_38EE10"},
        {os::kSetSub,"\x8B\x44\x24\x08\x57\x8B\xF9\x85\xC0\x0F\x88\x96\x00\x00\x00\x83",16,"set_sub_38EF70"},
        {os::kClearSub,"\x8B\x44\x24\x04\x81\xEC\x1C\x01\x00\x00\x56\x8B\xF1\x85\xC0\x78",16,"clear_sub_38F020"},
        {os::kClearPrimary,"\x81\xEC\x88\x01\x00\x00\x53\x55\x56\x8B\xF1\x33\xDB\x57\x8D\x4C",16,"clear_primary_39CD70"},
        {os::kHubRefresh,"\x51\x55\x8B\xE9\x80\x7D\x0C\x00\x0F\x84\xF1\x00\x00\x00\x80\x7D",16,"hub_refresh_4270E0"},
        {os::kFindMovie,"\x83\xEC\x08\x53\x55\x56\x8B\xF1\x57\x8D\x5E\x04\x53\x89\x5C\x24",16,"find_movie_410420"},
    };
    for(const auto& c:checks)if(!Matches(c.rva,c.bytes,c.n)){nativeOk=0;nativeWhy=c.what;break;}
    // The MissionNumber getter (A1 [world] / 8B 48 78 / D9 81 3C 0C 00 00) and the HUD's own read of the
    // objective block (8B 0D [world] / 8B 41 44 / 05 B4 2D 00 00): the offsets this module reads.
    if(nativeOk<0&&!MatchesWorld(os::kMissionGetter,"\xA1",1,"\x8B\x48\x78\xD9\x81\x3C\x0C\x00\x00",9)){nativeOk=0;nativeWhy="mission_getter_1A4D20";}
    if(nativeOk<0&&!MatchesWorld(0x42713B,"\x8B\x0D",2,"\x8B\x41\x44\x05\xB4\x2D\x00\x00",8)){nativeOk=0;nativeWhy="hub_objective_read_42713B";}
    // Refresh's two globals, as the setter 38EE10 reads them (cmp byte [UI enabled],0 / mov ecx,[UI manager]).
    if(nativeOk<0&&!MatchesGlobal(os::kUiEnabledRead,"\x80\x3D",2,os::kUiEnabled,"\x00\x74\x40",3)){nativeOk=0;nativeWhy="ui_enabled_read_38EE87";}
    if(nativeOk<0&&!MatchesGlobal(os::kUiManagerRead,"\x8B\x0D",2,os::kUiManager,"\x68",1)){nativeOk=0;nativeWhy="ui_manager_read_38EE90";}
    if(nativeOk<0){nativeOk=1;nativeWhy="ok";}
    if(!nativeOk)AIMP_WARN("objectives: retail bytes differ at %s; the objective mirror stays off",nativeWhy);
}

uintptr_t Progress(){const auto world=Word(base+os::kWorld);return world?Word(world+os::kProgressOffset):0;}
uintptr_t MissionOwner(){const auto world=Word(base+os::kWorld);return world?Word(world+os::kMissionOwnerOffset):0;}
bool ReadLocal(os::State& out){
    const auto progress=Progress();
    if(!os::ReadProgress(progress,[](uintptr_t at,void* p,size_t n){return Copy(at,p,n);},out))return false;
    const auto owner=MissionOwner();float mission=0.f;
    out.missionValid=owner&&Copy(owner+os::kMissionOffset,&mission,4)&&std::isfinite(mission)&&mission>=0.f&&mission<1000.f;
    out.mission=out.missionValid?mission:0.f;
    return true;
}
uint32_t OwnLevelKey(){return ow::LevelKey(active_level::Manifest().level);}

// Host.
uint64_t stream=0;uint32_t revision=0,changes=0,lastChangeAt=0;bool hostHave=false;os::State hostState;
// Client.
ow::Receiver receiver;bool held=false;ow::Snapshot snapshot;uint32_t heardAt=0,acceptedAt=0;
bool converged=false;uint32_t convergedRevision=0,attempts=0,stuckAt=0;
// Both: the last own read (status), levers.
bool localHave=false;os::State localState;uint32_t localAt=0;
struct Lever {os::Op op=os::Op::None;unsigned index=0;char id[os::kIdBytes]{};float mission=0.f;};
Lever levers[4];unsigned leverCount=0;

struct Stats {
    uint32_t reads=0,readFailed=0,sent=0,sendFailed=0,heartbeats=0,received=0,rejected=0,wrongSender=0,accepted=0,same=0,stale=0,
             newStream=0,levelMismatch=0,staleSkips=0,applied[unsigned(os::Op::Count)]{},noEffect=0,faults=0,drift=0,stuck=0,
             convergences=0,lastApplyMs=0,maxApplyMs=0,leversApplied=0,leversRefused=0,refreshes=0;
    const char* lastRefusal="none";const char* lastOp="none";uint32_t lastOpIndex=0;
} stats;

// The retail setters. Plain thiscall calls in the CATHODE frame pass, as the objective entities make them.
using SetPrimaryFn=void(__thiscall*)(void*,const void*,uint32_t);
using SetSubFn=void(__thiscall*)(void*,const void*,int,uint32_t);
using ClearSubFn=void(__thiscall*)(void*,int,uint32_t);
using ClearPrimaryFn=void(__thiscall*)(void*,uint32_t,uint32_t);
using FindMovieFn=void*(__thiscall*)(void*,const char*);
using RefreshFn=void(__thiscall*)(void*);
bool CallNative(os::Op op,uintptr_t progress,const uint8_t* image,unsigned index,uint32_t flag,float mission){
    __try{
        switch(op){
        case os::Op::SetPrimary:reinterpret_cast<SetPrimaryFn>(base+os::kSetPrimary)(reinterpret_cast<void*>(progress),image,flag);break;
        case os::Op::ClearPrimary:reinterpret_cast<ClearPrimaryFn>(base+os::kClearPrimary)(reinterpret_cast<void*>(progress),1,0);break;
        case os::Op::SetSub:reinterpret_cast<SetSubFn>(base+os::kSetSub)(reinterpret_cast<void*>(progress),image,int(index),flag);break;
        case os::Op::ClearSub:reinterpret_cast<ClearSubFn>(base+os::kClearSub)(reinterpret_cast<void*>(progress),int(index),1);break;
        case os::Op::Mission:{const auto owner=MissionOwner();if(!owner)return false;*reinterpret_cast<float*>(owner+os::kMissionOffset)=mission;break;}
        default:return false;
        }
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// The HUD's objective list redraw (what the setters do after an announced change), for silent applies.
bool Refresh(){
    __try{
        uint8_t enabled=0;if(!Copy(base+os::kUiEnabled,&enabled,1)||!enabled)return false;
        const auto manager=Word(base+os::kUiManager);if(!manager)return false;
        void* hub=reinterpret_cast<FindMovieFn>(base+os::kFindMovie)(reinterpret_cast<void*>(manager),"hub");
        if(!hub)return false;
        reinterpret_cast<RefreshFn>(base+os::kHubRefresh)(hub);return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Apply(const os::Action& a,const os::State& want,uintptr_t progress){
    alignas(16) uint8_t image[os::kSubStride+0x80]{};uint32_t flag=0;
    if(a.op==os::Op::SetPrimary){os::PrimaryImage(want.primary,image);flag=want.primary.shown;}
    else if(a.op==os::Op::SetSub){os::SubImage(want.subs[a.index],image);flag=want.subs[a.index].shown;}
    return CallNative(a.op,progress,image,a.index,flag,want.mission);
}

// A lever: this process's own objectives through the same setters (announced, as a script's write).
void ApplyLevers(uintptr_t progress){
    Lever pending[std::size(levers)];unsigned n=0;
    {Lock l;n=leverCount;std::memcpy(pending,levers,sizeof(Lever)*n);leverCount=0;}
    for(unsigned i=0;i<n;++i){
        const auto& lv=pending[i];os::State want;if(localHave)want=localState;
        os::Action a{lv.op,lv.index};
        if(lv.op==os::Op::SetPrimary){os::SetText(want.primary.id,os::kIdBytes,lv.id,os::Len(lv.id,os::kIdBytes));want.primary.info[0]=0;
            want.primary.completed=0;want.primary.shown=1;}
        else if(lv.op==os::Op::SetSub){auto& s=want.subs[lv.index];s=os::Sub{};os::SetText(s.id,os::kIdBytes,lv.id,os::Len(lv.id,os::kIdBytes));
            s.shown=1;s.level=want.subs[0].level;}
        else if(lv.op==os::Op::Mission)want.mission=lv.mission;
        const bool ok=progress&&Apply(a,want,progress);
        Lock l;if(ok)++stats.leversApplied;else{++stats.leversRefused;stats.lastRefusal="lever_no_progress_object";}
        AIMP_INFO("objectives: twin lever %s slot %u '%s' %s",os::OpName(lv.op),lv.index,lv.id,ok?"applied":"refused");
    }
}

void ClientApply(uintptr_t progress,uint32_t now){
    os::State want;uint32_t wantRevision=0;
    {
        Lock l;
        if(side!=Side::Client||!held)return;
        if(now-heardAt>kStaleMs){++stats.staleSkips;stats.lastRefusal="snapshot_stale";return;}
        if(snapshot.levelKey!=OwnLevelKey()){++stats.levelMismatch;stats.lastRefusal="other_level";return;}
        if(stuckAt&&now-stuckAt<kStuckMs)return;
        if(stuckAt){stuckAt=0;attempts=0;}
        want=snapshot.state;wantRevision=snapshot.revision;
    }
    os::State local;if(!ReadLocal(local)){Lock l;++stats.readFailed;return;}
    bool changed=false;
    for(unsigned budget=0;budget<6;++budget){
        const auto a=os::Next(want,local);
        if(a.op==os::Op::None){
            Lock l;
            if(!converged||convergedRevision!=wantRevision){
                converged=true;convergedRevision=wantRevision;++stats.convergences;attempts=0;
                stats.lastApplyMs=now-acceptedAt;if(stats.lastApplyMs>stats.maxApplyMs)stats.maxApplyMs=stats.lastApplyMs;
            }
            break;
        }
        {
            Lock l;
            if(converged&&convergedRevision==wantRevision){++stats.drift;converged=false;}   // own script moved away
            if(++attempts>kAttemptsPerRevision){++stats.stuck;stuckAt=now?now:1;stats.lastRefusal="no_convergence";
                AIMP_WARN("objectives: revision %u does not converge (last op %s slot %u); paused %u ms",wantRevision,stats.lastOp,stats.lastOpIndex,kStuckMs);break;}
        }
        const bool ok=Apply(a,want,progress);
        os::State after;const bool read=ReadLocal(after);
        Lock l;
        if(!ok){++stats.faults;stats.lastRefusal="native_call_faulted";break;}
        ++stats.applied[unsigned(a.op)];stats.lastOp=os::OpName(a.op);stats.lastOpIndex=a.index;changed=true;
        if(!read){++stats.readFailed;break;}
        const auto again=os::Next(want,after);
        if(again.op==a.op&&again.index==a.index){++stats.noEffect;local=after;break;}
        local=after;
    }
    if(changed&&Refresh()){Lock l;++stats.refreshes;}
}
}  // namespace

void ObjectiveMirrorReset(){
    Lock l;side=Side::Off;authority=0;gameplay=false;peerCount=0;for(auto& p:peers)p={};
    stream=0;revision=0;hostHave=false;receiver={};held=false;snapshot={};heardAt=acceptedAt=0;
    converged=false;convergedRevision=0;attempts=0;stuckAt=0;
}

void ObjectiveMirrorPhase(uintptr_t module,void* manager,unsigned mode){
    if(!Base()||module!=base||mode==1||mode==2)return;
    if(Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    Verify();
    const auto now=GetTickCount();
    const auto progress=Progress();
    // The engine's recursive CATHODE lock, as the objective entities' own handlers run under it.
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
    bool levers_=false;{Lock l;levers_=leverCount!=0;}
    if(levers_&&nativeOk==1)ApplyLevers(progress);
    const bool on=nativeOk==1&&Config::Get().objectiveMirror;
    Side current;{Lock l;current=side;}
    if(on&&current==Side::Client&&progress)ClientApply(progress,now);
    LeaveCriticalSection(critical);
    // The own state after this pass: the host's snapshot source, and both sides' status.
    os::State s;const bool ok=progress&&ReadLocal(s);
    Lock l;
    if(!ok){++stats.readFailed;localHave=false;return;}
    ++stats.reads;localHave=true;localState=s;localAt=now;
    if(on&&side==Side::Host&&(!hostHave||!os::Same(hostState,s)||hostState.missionValid!=s.missionValid)){
        if(!stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        hostState=s;hostHave=true;revision=revision+1?revision+1:1;++changes;lastChangeAt=now;
    }
}

void ObjectiveMirrorTick(uint64_t auth,const uint64_t* admitted,unsigned count,bool play){
    Base();
    const auto self=SteamTransport::Get().SelfSteamId();
    const bool enabled=Config::Get().objectiveMirror;
    const auto now=GetTickCount();
    struct Out {uint64_t peer;bool heartbeat;};
    Out out[std::size(peers)];unsigned sending=0;ow::Snapshot snap;
    {
        Lock l;
        gameplay=play;
        Peer next[std::size(peers)];unsigned nextCount=0;
        for(unsigned i=0;i<count&&nextCount<std::size(next);++i){
            const auto id=admitted?admitted[i]:0;if(!id||id==self)continue;
            Peer p;p.id=id;for(unsigned k=0;k<peerCount;++k)if(peers[k].id==id)p=peers[k];
            next[nextCount++]=p;
        }
        std::memcpy(peers,next,sizeof(next));peerCount=nextCount;
        if(!auth||!self||!enabled){side=Side::Off;return;}
        if(auth!=authority){authority=auth;receiver={};held=false;converged=false;convergedRevision=0;attempts=0;stuckAt=0;}
        const bool host=auth==self;
        side=!play?Side::Off:host?(peerCount?Side::Host:Side::Off):Side::Client;
        if(side!=Side::Host||!hostHave||!stream||!revision)return;
        snap.stream=stream;snap.revision=revision;snap.levelKey=OwnLevelKey();snap.hostMs=lastChangeAt;snap.state=hostState;
        for(unsigned i=0;i<peerCount;++i){
            auto& p=peers[i];
            const bool fresh=p.revision!=revision,beat=!fresh&&now-p.sentAt>=kHeartbeatMs;
            if(!fresh&&!beat)continue;
            p.revision=revision;p.sentAt=now;out[sending++]={p.id,beat};
        }
    }
    if(!sending)return;
    static uint8_t bytes[ow::MaxBytes];   // session thread only
    const auto n=ow::Encode(snap,bytes,sizeof(bytes));
    for(unsigned i=0;i<sending;++i){
        const bool ok=n&&SteamTransport::Get().Send(out[i].peer,bytes,n,P2PSend::Reliable);
        Lock l;if(ok){++stats.sent;if(out[i].heartbeat)++stats.heartbeats;}else ++stats.sendFailed;
    }
}

bool ObjectiveMirrorReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||ow::Get(data,4)!=ow::Magic)return false;
    ow::Snapshot s;const bool decoded=ow::Decode(data,size,s);
    const auto self=SteamTransport::Get().SelfSteamId();
    Lock l;++stats.received;
    if(!decoded){++stats.rejected;stats.lastRefusal="malformed";return true;}
    if(!authority||authority==self||sender!=authority){++stats.wrongSender;stats.lastRefusal="sender_is_not_the_host";return true;}
    const auto verdict=receiver.Admit(s);
    const auto now=GetTickCount();
    switch(verdict){
    case ow::Receiver::Verdict::Stale:++stats.stale;return true;
    case ow::Receiver::Verdict::Same:++stats.same;heardAt=now;if(!held){snapshot=s;held=true;acceptedAt=now;}return true;
    case ow::Receiver::Verdict::NewStream:++stats.newStream;[[fallthrough]];
    case ow::Receiver::Verdict::Accept:
        ++stats.accepted;snapshot=s;held=true;heardAt=acceptedAt=now;attempts=0;stuckAt=0;
        if(convergedRevision!=s.revision)converged=false;
        return true;
    }
    return true;
}

bool ObjectiveMirrorOwns(const std::string& command){return command.rfind("twin-objective:",0)==0;}
const char* ObjectiveMirrorCommand(const std::string& command){
    if(!ObjectiveMirrorOwns(command))return "objective_unknown";
    const std::string rest=command.substr(15);
    Lever lv;
    auto slot=[&](const std::string& s,size_t& used)->int{char* end=nullptr;const long v=std::strtol(s.c_str(),&end,10);used=size_t(end-s.c_str());
        return used&&v>=0&&v<long(os::kSubCount)?int(v):-1;};
    auto text=[&](const std::string& s)->bool{if(s.empty()||s.size()>=os::kIdBytes)return false;
        for(char c:s)if(!(std::isalnum(uint8_t(c))||c=='_'||c=='-'))return false;
        os::SetText(lv.id,os::kIdBytes,s.c_str(),unsigned(s.size()));return true;};
    if(rest.rfind("primary:",0)==0){if(!text(rest.substr(8)))return "objective_bad_id";lv.op=os::Op::SetPrimary;}
    else if(rest=="clear-primary")lv.op=os::Op::ClearPrimary;
    else if(rest.rfind("sub:",0)==0){size_t used=0;const int i=slot(rest.substr(4),used);
        if(i<0||rest.size()<4+used+2||rest[4+used]!=':')return "objective_bad_slot";
        if(!text(rest.substr(4+used+1)))return "objective_bad_id";lv.op=os::Op::SetSub;lv.index=unsigned(i);}
    else if(rest.rfind("clear-sub:",0)==0){size_t used=0;const int i=slot(rest.substr(10),used);
        if(i<0||10+used!=rest.size())return "objective_bad_slot";lv.op=os::Op::ClearSub;lv.index=unsigned(i);}
    else if(rest.rfind("mission:",0)==0){char* end=nullptr;const float v=std::strtof(rest.c_str()+8,&end);
        if(end==rest.c_str()+8||*end||!std::isfinite(v)||v<0.f||v>=1000.f)return "objective_bad_mission";lv.op=os::Op::Mission;lv.mission=v;}
    else return "objective_unknown";
    Base();
    Lock l;
    if(nativeOk==0)return "objective_natives_differ";
    if(leverCount>=std::size(levers))return "objective_busy";
    levers[leverCount++]=lv;
    return "objective_queued";
}

std::string ObjectiveMirrorJson(){
    std::string out;char row[1024];
    auto esc=[](const char* s,unsigned cap){std::string r;for(unsigned i=0;i<cap&&s[i];++i){const char c=s[i];
        if(c=='"'||c=='\\')r+='\\';if(uint8_t(c)<0x20)continue;r+=c;}return r;};
    auto state=[&](const os::State& s){
        std::string o;char b[512];
        _snprintf_s(b,sizeof(b),_TRUNCATE,"{\"mission\":%s,\"primary\":{\"id\":\"%s\",\"info\":\"%s\",\"completed\":%u,\"shown\":%u},\"subs\":[",
            s.missionValid?(std::to_string(double(s.mission)).c_str()):"null",esc(s.primary.id,os::kIdBytes).c_str(),
            esc(s.primary.info,os::kPrimaryInfoBytes).c_str(),unsigned(s.primary.completed),unsigned(s.primary.shown));
        o+=b;bool first=true;
        for(unsigned i=0;i<os::kSubCount;++i){const auto& sub=s.subs[i];if(os::Empty(sub))continue;
            _snprintf_s(b,sizeof(b),_TRUNCATE,"%s{\"slot\":%u,\"id\":\"%s\",\"info\":\"%s\",\"completed\":%u,\"shown\":%u,\"hasMarker\":%u,"
                "\"marker\":[%.3f,%.3f,%.3f],\"level\":\"%08X\",\"kind\":%u}",first?"":",",i,esc(sub.id,os::kIdBytes).c_str(),
                esc(sub.info,os::kSubInfoBytes).c_str(),unsigned(sub.completed),unsigned(sub.shown),unsigned(sub.hasMarker),
                sub.marker[0],sub.marker[1],sub.marker[2],sub.level,sub.kind);
            o+=b;first=false;}
        o+="]}";return o;};
    Lock l;const auto now=GetTickCount();
    const bool agree=held&&localHave&&os::Same(snapshot.state,localState);
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"enabled\":%s,\"side\":\"%s\",\"native\":{\"ok\":%s,\"why\":\"%s\"},\"levelKey\":\"%08X\",\"localAgeMs\":%d,",
        Config::Get().objectiveMirror?"true":"false",side==Side::Host?"host":side==Side::Client?"client":"off",nativeOk==1?"true":"false",nativeWhy,
        OwnLevelKey(),localHave?int(now-localAt):-1);
    out+=row;
    out+="\"local\":";out+=localHave?state(localState):"null";
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"host\":{\"stream\":\"%016llX\",\"revision\":%u,\"changes\":%u,\"lastChangeAgeMs\":%d,\"peers\":%u,"
        "\"sent\":%u,\"heartbeats\":%u,\"sendFailed\":%u},",static_cast<unsigned long long>(stream),revision,changes,
        lastChangeAt?int(now-lastChangeAt):-1,peerCount,stats.sent,stats.heartbeats,stats.sendFailed);
    out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"\"client\":{\"held\":%s,\"revision\":%u,\"stream\":\"%016llX\",\"levelKey\":\"%08X\",\"heardAgeMs\":%d,"
        "\"agree\":%s,\"converged\":%s,\"convergedRevision\":%u,\"convergences\":%u,\"lastApplyMs\":%u,\"maxApplyMs\":%u,\"drift\":%u,"
        "\"noEffect\":%u,\"faults\":%u,\"stuck\":%u,\"refreshes\":%u,\"applied\":{",
        held?"true":"false",held?snapshot.revision:0u,static_cast<unsigned long long>(held?snapshot.stream:0ull),held?snapshot.levelKey:0u,
        held?int(now-heardAt):-1,agree?"true":"false",converged?"true":"false",convergedRevision,stats.convergences,stats.lastApplyMs,
        stats.maxApplyMs,stats.drift,stats.noEffect,stats.faults,stats.stuck,stats.refreshes);
    out+=row;
    for(unsigned o=1;o<unsigned(os::Op::Count);++o){
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":%u",o>1?",":"",os::OpName(os::Op(o)),stats.applied[o]);out+=row;}
    out+="},\"snapshot\":";out+=held?state(snapshot.state):"null";
    _snprintf_s(row,sizeof(row),_TRUNCATE,"},\"wire\":{\"received\":%u,\"rejected\":%u,\"wrongSender\":%u,\"accepted\":%u,\"same\":%u,\"stale\":%u,"
        "\"newStream\":%u,\"levelMismatch\":%u,\"staleSkips\":%u,\"lastRefusal\":\"%s\"},\"reads\":%u,\"readFailed\":%u,"
        "\"lever\":{\"applied\":%u,\"refused\":%u,\"queued\":%u},\"lastOp\":\"%s\",\"lastOpSlot\":%u}",
        stats.received,stats.rejected,stats.wrongSender,stats.accepted,stats.same,stats.stale,stats.newStream,stats.levelMismatch,stats.staleSkips,
        stats.lastRefusal,stats.reads,stats.readFailed,stats.leversApplied,stats.leversRefused,leverCount,stats.lastOp,stats.lastOpIndex);
    out+=row;
    return out;
}
}  // namespace aimp
