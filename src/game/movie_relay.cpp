#include "game/movie_relay.h"
#include "game/running_screens.h"
#include "game/movie_catalog.h"
#include "game/level_scripts.h"
#include "game/entity_path.h"
#include "game/trigger_policy.h"
#include "game/character_spawn.h"
#include "net/movie_sync.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

namespace aimp { namespace {
namespace mc=movie_catalog;
namespace ms=movie_sync;
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool PutByte(uintptr_t at,uint8_t v){if(!at)return false;__try{*reinterpret_cast<uint8_t*>(at)=v;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}

constexpr uint32_t kMovieVt=0xE00718,kMovieIface=0xE00380,kOnceVt=0xE62738,kOnceIface=0xE62398,kIface=0x14,kTriggerSlot=0x284,kEventSlot=0x280;
constexpr uint32_t kMovieTrigger=0x10D4C0,kMovieEvent=0x10D600,kOnceTrigger=0x1B4A00,kPlayerUpdate=0x452D30,kPlayerVt=0xEFC9D8,kPlayerUpdateSlot=0x6C;
constexpr uint32_t kSkipInput=0x134A7D0,kPauseController=0x12F194C,kMovieMask=0x10;
constexpr uint32_t kResolve=0x5236A0,kCallback=0x526FF0,kAssignHandle=0x673C0,kAssignTrigger=0xAA130,kPost=0x530640,kManager=0x134EF40,kCritical=0x134EF48;
constexpr unsigned kMethodKind=0x4000000;          // an owned method call (scene_relay.cpp)
constexpr uint32_t kSkippedEvent=0x200021;
// PlayerTriggerBox: +24 its collision id; enable/disable (1619D0/161A70 -> 3FD5E0) clear/set bit 28 of that record.
constexpr uint32_t kTriggerBoxVt=0xE3A2B8,kCollisionRecords=0x1308838,kCollisionStride=0x30,kCollisionOff=0x10000000;

using TriggerFn=bool(__thiscall*)(void*,void*,void*);
using UpdateFn=void(__thiscall*)(void*,float);
TriggerFn movieOriginal=nullptr,eventOriginal=nullptr,onceOriginal=nullptr;UpdateFn updateOriginal=nullptr;
thread_local bool replaying=false;

ms::Policy policy;
enum class Side : uint8_t {Off,Host,Client};
Side side=Side::Off;bool enabled=false,live=false,holdClock=false;uint64_t tickAt=0;
uint64_t authority=0,stream=0;uint32_t generation=0;
// What the policy wants done natively. Start work runs in the trigger pass, skip work in the player's update.
ms::Act want=ms::Act::None;ms::Pair wantMovie;ms::Act cut=ms::Act::None;
bool leverStart=false,leverSkip=false;
// The native player as its own update last showed it.
struct Player {uintptr_t screen=0;ms::Pair movie;bool active=false,paused=false,skippable=false,posted=false,started=false;uint64_t at=0;uint32_t updates=0,thread=0;} player;
bool skipPosted=false;          // this run's 0x21 was posted by the native skip (never by our cut)
struct Output {uint32_t key=0,count=0;uint64_t at=0;};
struct Movie {ms::Pair id;uint32_t triggers=0,refused=0,headTriggers=0,headHeld=0,events=0;Output outputs[8];unsigned outputCount=0;
    int headFired=-1;int8_t probe[16]{};uint64_t probedAt=0,triggeredAt=0,startedAt=0,endedAt=0;};
Movie movies[4];unsigned movieCount=0;
struct Stats {uint32_t phases=0,phasesPlaying=0,ticksPlaying=0,headApplied=0,headRefused=0,movieApplied=0,movieRefused=0,skipsPressed=0,skipsHeld=0,
    skipActs=0,cutActs=0,latePosted=0,sendFailed=0,rejected=0,levers=0;const char* lastRefusal="none";} stats;

uint64_t Now(){return GetTickCount64();}           // real time: the session clock stands still during a movie
const mc::Row* RowOf(ms::Pair id){const auto& t=level_scripts::Movies();for(unsigned i=0;i<t.count;++i)if(t.rows[i].leaf==id.leaf&&t.rows[i].parent==id.parent)return &t.rows[i];return nullptr;}
const mc::Row* HeadOf(ms::Pair head){const auto& t=level_scripts::Movies();for(unsigned i=0;i<t.count;++i)if(t.rows[i].head==head.leaf&&t.rows[i].parent==head.parent)return &t.rows[i];return nullptr;}
ms::Pair IdOf(const mc::Row& r){return {r.leaf,r.parent};}
Movie* MovieOf(ms::Pair id){for(unsigned i=0;i<movieCount;++i)if(movies[i].id==id)return &movies[i];
    if(movieCount>=std::size(movies))return nullptr;auto& m=movies[movieCount++];m={};m.id=id;for(auto& p:m.probe)p=-1;return &m;}
// The script pair of an entity whose leaf a catalog row names (cheap reject first: LogicOnce triggers are frequent).
bool PairOf(uintptr_t entity,ms::Pair& out){
    entity_path::Path path;uint32_t pair[2]{};
    if(!entity_path::Capture(entity,Read,path)||!trigger_policy::PathPair(path.ids.data(),path.count,pair))return false;
    out={pair[0],pair[1]};return true;
}
bool HeadLeaf(uint32_t leaf){const auto& t=level_scripts::Movies();for(unsigned i=0;i<t.count;++i)if(t.rows[i].head==leaf)return true;return false;}

uintptr_t Resolve(void* manager,ms::Pair id,uintptr_t& handle){
    using Fn=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
    const uint32_t key[2]={id.leaf,id.parent};handle=0;
    reinterpret_cast<Fn>(base+kResolve)(manager,&handle,key);
    return handle?Word(handle+0xC):0;
}
void Release(uintptr_t& handle){
    using Assign=void*(__thiscall*)(void*,const void*);const uintptr_t empty=0;
    if(handle)reinterpret_cast<Assign>(base+kAssignHandle)(&handle,&empty);
}
// Our head's fired flag: 1 fired, 0 not, -1 not readable or the movie is its own head (no flag).
int HeadFired(ms::Pair id){for(unsigned i=0;i<movieCount;++i)if(movies[i].id==id)return movies[i].headFired;return -1;}

// Any catalog head or movie: the policy's word, then the original.
bool __fastcall OnceTrigger(void* self,void*,void* handle,void* message){
    const auto entity=reinterpret_cast<uintptr_t>(self)-kIface;ms::Pair pair;const mc::Row* row=nullptr;
    if(HeadLeaf(Word(entity+0xC))&&Word(entity)==base+kOnceVt&&PairOf(entity,pair))row=HeadOf(pair);
    if(!row||!row->once||Byte(entity+kIface+0xC))return onceOriginal(self,handle,message);   // a fired LogicOnce starts nothing
    bool run;
    {Lock l;if(auto* m=MovieOf(IdOf(*row))){++m->headTriggers;}
     run=policy.LocalHead(IdOf(*row),replaying,Now());if(!run)if(auto* m=MovieOf(IdOf(*row)))++m->headHeld;}
    AIMP_INFO("movie relay: %s's chain head %s",row->name,replaying?"fired for the relay":run?"fired by this game's script":"held back: the host decides this movie");
    return run?onceOriginal(self,handle,message):true;
}
bool __fastcall MovieTrigger(void* self,void*,void* handle,void* message){
    const auto entity=reinterpret_cast<uintptr_t>(self)-kIface;ms::Pair pair;const mc::Row* row=nullptr;
    if(Word(entity)==base+kMovieVt&&PairOf(entity,pair))row=RowOf(pair);
    if(!row)return movieOriginal(self,handle,message);
    const auto now=Now();bool run=true;
    {Lock l;auto* m=MovieOf(pair);if(!row->once)run=policy.LocalHead(pair,replaying,now);
     if(run)run=policy.LocalMovie(pair,now);
     if(m){if(run){++m->triggers;m->triggeredAt=now;m->startedAt=m->endedAt=0;}else ++m->refused;}
     if(run){skipPosted=false;cut=ms::Act::None;player.active=false;}}
    AIMP_INFO("movie relay: %s (%s) %s",row->name,row->file,run?"starts":"held back");
    if(run)RunningScreensFilm(base);   // the film takes every screen away and gives them back afterwards: not the map
    return run?movieOriginal(self,handle,message):true;
}
bool __fastcall MovieEvent(void* self,void*,void* handle,void* message){
    const auto entity=reinterpret_cast<uintptr_t>(self)-kIface;ms::Pair pair;
    const auto info=Word(reinterpret_cast<uintptr_t>(message));const auto kind=info?Word(info+0x20)&0xFFFF:0;
    const bool known=Word(entity)==base+kMovieVt&&PairOf(entity,pair)&&RowOf(pair);
    const bool result=eventOriginal(self,handle,message);
    if(known){Lock l;if(auto* m=MovieOf(pair)){++m->events;if(kind==4)m->endedAt=Now();}
        if(kind==4){const bool skipped=skipPosted||Byte(entity+kIface+0xC);policy.LocalEnd(pair,skipped,Now());cut=ms::Act::None;
            AIMP_INFO("movie relay: movie %08X:%08X is over (%s)",pair.leaf,pair.parent,skipped?"skipped":"end");}}
    return result;
}
void __fastcall PlayerUpdate(void* self,void*,float dt){
    const auto screen=reinterpret_cast<uintptr_t>(self);
    const ms::Pair movie{Word(screen+0xF4),Word(screen+0xF8)};const auto skip=Word(base+kSkipInput);
    const bool active=Byte(screen+0xD4)!=0,known=active&&RowOf(movie);
    bool cutting=false;
    if(known&&skip){
        const bool started=Byte(screen+0xE0)!=0;bool press=false;
        {Lock l;if(leverSkip&&started){leverSkip=false;press=true;}}
        if(press)PutByte(skip+0x11,1);
        Lock l;
        if(started&&cut!=ms::Act::None){
            // Our decision through the player's own cancel; a cut posts no skipped (+D8 says it was posted already).
            if(cut==ms::Act::Cut){PutByte(screen+0xD8,1);cutting=true;++stats.cutActs;}else ++stats.skipActs;
            PutByte(screen+0xD6,1);PutByte(skip+0x11,1);cut=ms::Act::None;
        }else if(Byte(skip+0x11)&&Byte(screen+0xD6)){
            ++stats.skipsPressed;
            if(!started){PutByte(skip+0x11,0);}                                // nothing to cancel yet
            else if(!policy.LocalSkip(Now())){PutByte(skip+0x11,0);PutByte(skip+0x1C,0);++stats.skipsHeld;}   // the host decides
        }
    }
    const bool postedBefore=Byte(screen+0xD8)!=0;
    updateOriginal(self,dt);
    if(known&&skip&&Byte(screen+0xD8))PutByte(skip+0x11,0);   // the native skip clears its flag only with its one post
    Lock l;
    if(known&&!cutting&&!postedBefore&&Byte(screen+0xD8))skipPosted=true;
    player.screen=screen;player.movie=movie;player.active=Byte(screen+0xD4)!=0;player.paused=Byte(screen+0xD5)!=0;
    player.skippable=Byte(screen+0xD6)!=0;player.posted=Byte(screen+0xD8)!=0;player.started=Byte(screen+0xE0)!=0;
    player.at=Now();++player.updates;player.thread=GetCurrentThreadId();
    if(known&&player.started)if(auto* m=MovieOf(movie))if(!m->startedAt)m->startedAt=player.at;
}

// The trigger pass, CATHODE lock held: trigger a head or a movie natively as a script link would.
// replay: the relay's own start; else (the twin lever) it counts as this game's script.
const char* TriggerLocked(void* manager,const mc::Row& row,bool movieItself,bool replay){
    using Callback=uintptr_t*(__thiscall*)(void*,uintptr_t*,uintptr_t*,uint32_t,uint32_t,const void*);
    using Assign=void*(__thiscall*)(void*,const void*);
    const bool once=row.once&&!movieItself;uintptr_t handle=0,message=0;const uintptr_t empty=0;
    const auto entity=Resolve(manager,{once?row.head:row.leaf,row.parent},handle);
    const char* refusal=nullptr;
    if(!entity)refusal="entity_unresolved";
    else if(Word(entity)!=base+(once?kOnceVt:kMovieVt)||Word(entity+kIface)!=base+(once?kOnceIface:kMovieIface))refusal="entity_vtable_differs";
    else if(once&&Byte(entity+kIface+0xC))refusal="head_fired_already";
    else{
        reinterpret_cast<Callback>(base+kCallback)(manager,&message,&handle,kMethodKind,0,nullptr);
        if(!message)refusal="callback_refused";
        else{
            replaying=replay;
            const auto self=reinterpret_cast<void*>(entity+kIface);
            if(once)OnceTrigger(self,nullptr,&handle,&message);else MovieTrigger(self,nullptr,&handle,&message);
            replaying=false;reinterpret_cast<Assign>(base+kAssignTrigger)(&message,&empty);
        }
    }
    Release(handle);return refusal;
}
void Post(void* manager,ms::Pair id,uint32_t kind){
    using Fn=void(__thiscall*)(void*,const void*,const void*,uint32_t,uint32_t,uint32_t,double);
    const uint32_t key[2]={id.leaf,id.parent};
    reinterpret_cast<Fn>(base+kPost)(manager,key,key,kind,0,0,0.0);
}
// Head flags and, for the twins, the volumes the movie's end switches (read once a second).
void ProbeLocked(void* manager){
    const auto& t=level_scripts::Movies();const auto now=Now();
    for(unsigned i=0;i<t.count;++i){
        const auto& row=t.rows[i];Movie* m;{Lock l;m=MovieOf(IdOf(row));if(!m||(m->probedAt&&now-m->probedAt<1000))continue;m->probedAt=now;}
        int fired=-1;uintptr_t handle=0;
        if(row.once){const auto entity=Resolve(manager,{row.head,row.parent},handle);if(entity&&Word(entity)==base+kOnceVt)fired=Byte(entity+kIface+0xC)?1:0;Release(handle);}
        int8_t probe[16];for(auto& p:probe)p=-1;
        if(twin::Active())for(unsigned k=0;k<16&&row.probes[k];++k){
            const auto entity=Resolve(manager,{row.probes[k],row.parent},handle);
            const auto records=Word(base+kCollisionRecords),id=entity&&Word(entity)==base+kTriggerBoxVt?Word(entity+0x24):UINT32_MAX;
            uint32_t flags=0;if(records&&id<0x100000&&Read(records+id*kCollisionStride,&flags))probe[k]=flags&kCollisionOff?0:1;Release(handle);}
        Lock l;m->headFired=fired;std::memcpy(m->probe,probe,sizeof(probe));
    }
}
}  // namespace

void MovieRelayInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    struct Site {uint32_t rva;uint8_t bytes[7];unsigned size;};
    static const Site sites[]={
        {kMovieTrigger,{0x83,0xEC,0x0C,0x56,0x8B,0xF1,0xB9},7},       // sub esp,C; push esi; mov esi,ecx; mov ecx,<13583E8>
        {kMovieEvent,{0x53,0x8B,0x5C,0x24,0x0C,0x55,0x8B},7},         // push ebx; mov ebx,[esp+C]; push ebp; mov ebp,[ebx]
        {kOnceTrigger,{0x0F,0x57,0xC0,0x56,0x8B,0xF1,0x83},7},        // xorps xmm0,xmm0; push esi; mov esi,ecx; sub esp,8
        {kPlayerUpdate,{0x51,0xA1},2},                                // push ecx; mov eax,[12F0C88] (relocated)
    };
    bool ok=Word(base+kMovieIface+kTriggerSlot)==base+kMovieTrigger&&Word(base+kMovieIface+kEventSlot)==base+kMovieEvent&&
        Word(base+kOnceIface+kTriggerSlot)==base+kOnceTrigger&&Word(base+kPlayerVt+kPlayerUpdateSlot)==base+kPlayerUpdate&&
        Word(base+kPlayerUpdate+2)==base+0x12F0C88;
    for(const auto& s:sites){uint8_t bytes[7]{};ok=ok&&Copy(base+s.rva,bytes,s.size)&&!std::memcmp(bytes,s.bytes,s.size);}
    if(!ok){AIMP_WARN("movie relay: MoviePlayer, LogicOnce or movie_player code differs; movies run retail");return;}
    const auto hook=[](uint32_t rva,auto* detour,auto** original){return HookFunction(reinterpret_cast<void*>(base+rva),reinterpret_cast<void*>(detour),reinterpret_cast<void**>(original));};
    installed=hook(kMovieTrigger,&MovieTrigger,&movieOriginal)&&hook(kMovieEvent,&MovieEvent,&eventOriginal)&&
        hook(kOnceTrigger,&OnceTrigger,&onceOriginal)&&hook(kPlayerUpdate,&PlayerUpdate,&updateOriginal);
    AIMP_INFO("movie relay: hooks installed=%d; relay=%d",installed,Config::Get().movieRelay);
}

void MovieRelayNoteOutput(uintptr_t entity,uint32_t key){
    if(!installed||!key||Word(entity)!=base+kMovieVt)return;
    ms::Pair pair;if(!PairOf(entity,pair)||!RowOf(pair))return;
    Lock l;auto* m=MovieOf(pair);if(!m)return;Output* o=nullptr;
    for(unsigned i=0;i<m->outputCount;++i)if(m->outputs[i].key==key)o=&m->outputs[i];
    if(!o&&m->outputCount<std::size(m->outputs)){o=&m->outputs[m->outputCount++];*o={};o->key=key;}
    if(o){++o->count;o->at=Now();}
}

void MovieRelayReset(){Lock l;side=Side::Off;live=false;authority=0;holdClock=false;}   // the policy keeps its movie: it plays on alone

void MovieRelayTick(uint64_t host,const uint64_t* admitted,unsigned count,bool gameplay,bool retiring){
    if(!installed)return;
    const auto self=SteamTransport::Get().SelfSteamId();uint64_t peers[4]{};unsigned peerCount=0;
    for(unsigned i=0;i<count&&peerCount<std::size(peers);++i)if(admitted&&admitted[i]&&admitted[i]!=self)peers[peerCount++]=admitted[i];
    const auto now=Now();ms::State state;bool send=false;
    {
        Lock l;enabled=Config::Get().movieRelay;authority=host;tickAt=now;
        if(const auto g=CharacterSpawnGeneration();g!=generation){generation=g;policy.Clear();want=cut=ms::Act::None;movieCount=0;player.active=false;}
        ms::Input in;in.nowMs=now;in.host=host&&host==self;in.live=enabled&&host&&self&&gameplay&&peerCount;
        in.playerActive=player.active&&player.movie==policy.Movie();
        live=in.live;side=!in.live?Side::Off:in.host?Side::Host:Side::Client;
        if(policy.GetPhase()==ms::Phase::Playing)++stats.ticksPlaying;
        const auto out=policy.Update(in,[](ms::Pair id){return HeadFired(id);});
        // A host whose partner dropped mid-movie: its halted world cannot retire the copy either, so those deadlines wait for
        // the end too. Without a copy the clock runs: a host that watches alone answered a joining friend once and then not
        // again, because the second in between never passed.
        holdClock=out.freeze||(enabled&&retiring&&in.host&&in.playerActive&&policy.GetPhase()==ms::Phase::Playing);
        if(out.act==ms::Act::Skip||out.act==ms::Act::Cut)cut=out.act;
        else if(out.act!=ms::Act::None){want=out.act;wantMovie=out.movie;}
        if(out.send){
            if(!stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
            state=policy.Current(stream,now);send=true;}
    }
    if(!send)return;
    uint8_t bytes[ms::Bytes];const auto n=ms::Encode(state,bytes,sizeof(bytes));
    bool ok=n!=0;for(unsigned p=0;p<peerCount;++p)ok=SteamTransport::Get().Send(peers[p],bytes,n,P2PSend::Reliable)&&ok;
    if(!ok){Lock l;++stats.sendFailed;}
}

bool MovieRelayReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!ms::IsState(data,size))return false;
    ms::State s;const bool decoded=ms::Decode(data,size,s);const auto self=SteamTransport::Get().SelfSteamId();
    Lock l;
    if(!decoded||!enabled||!authority||sender==self||(authority!=self&&sender!=authority)||(s.phase!=ms::Phase::Idle&&!RowOf(s.movie))){++stats.rejected;return true;}
    policy.Receive(s,Now());return true;
}

void MovieRelayPhase(uintptr_t module,void* manager,unsigned mode){
    if(!installed||module!=base||mode==1||mode==2||Word(base+kManager)!=reinterpret_cast<uintptr_t>(manager))return;
    const auto& t=level_scripts::Movies();
    ms::Act act;ms::Pair movie;bool lever;
    {Lock l;++stats.phases;if(player.active)++stats.phasesPlaying;act=want;movie=wantMovie;want=ms::Act::None;lever=leverStart;leverStart=false;}
    if(!t.count)return;
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+kCritical);EnterCriticalSection(critical);
    ProbeLocked(manager);
    if(lever){const char* refusal=TriggerLocked(manager,t.rows[0],false,false);Lock l;++stats.levers;if(refusal)stats.lastRefusal=refusal;}
    const auto* row=act==ms::Act::None?nullptr:RowOf(movie);
    if(row&&act==ms::Act::LateSkipped){Post(manager,movie,kSkippedEvent);Lock l;++stats.latePosted;}
    else if(row){
        const bool itself=act==ms::Act::Movie;const char* refusal=TriggerLocked(manager,*row,itself,true);
        Lock l;
        if(!refusal)++(itself?stats.movieApplied:stats.headApplied);
        else{++(itself?stats.movieRefused:stats.headRefused);stats.lastRefusal=refusal;
            if(!std::strcmp(refusal,"head_fired_already"))policy.HeadRefused(movie,Now());}
    }
    LeaveCriticalSection(critical);
}

bool MovieRelayHoldsClock(){Lock l;return holdClock&&Now()-tickAt<2000;}   // a session that stopped ticking us holds nothing
bool MovieRelayHoldsImage(){Lock l;const auto p=policy.GetPhase();
    return enabled&&(p==ms::Phase::Playing||(p==ms::Phase::Head&&Now()-policy.Since()<ms::StartGiveUpMs));}

const char* MovieRelayScript(const char* command){
    if(!installed)return "movie_relay_not_installed";
    if(!std::strcmp(command,"start")){if(!level_scripts::Movies().count)return "no_movie_in_this_level";Lock l;leverStart=true;return "movie_start_requested";}
    if(!std::strcmp(command,"skip")){Lock l;if(!player.active)return "no_movie_plays";leverSkip=true;return "movie_skip_requested";}
    return "bad_movie_command";
}

std::string MovieRelayJson(){
    const auto controller=Word(base?base+kPauseController:0);const uint32_t requested=Word(controller),applied=Word(controller+4);
    const auto now=Now();char row[900];std::string out;
    const auto age=[now](uint64_t at){return at?static_cast<long long>(now-at):-1LL;};
    Lock l;const auto& c=policy.Stats();const auto& peer=policy.Peer();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"relay\":%s,\"side\":\"%s\",\"level\":\"%s\",\"phase\":\"%s\",\"outcome\":\"%s\",\"fired\":\"%s\","
        "\"run\":%u,\"movie\":\"%08X:%08X\",\"phaseAgeMs\":%lld,\"wish\":%s,\"catchUp\":%s,\"holdsClock\":%s,"
        "\"peer\":{\"have\":%s,\"phase\":\"%s\",\"outcome\":\"%s\",\"run\":%u,\"wish\":%s,\"ageMs\":%lld},",
        installed?"true":"false",enabled?"true":"false",side==Side::Host?"host":side==Side::Client?"client":"off",level_scripts::Movies().level,
        ms::Name(policy.GetPhase()),ms::Name(policy.GetOutcome()),ms::Name(policy.Fired()),policy.Run(),policy.Movie().leaf,policy.Movie().parent,
        age(policy.Since()),policy.Wish()?"true":"false",policy.CatchingUp()?"true":"false",holdClock?"true":"false",policy.PeerHave()?"true":"false",
        ms::Name(peer.phase),ms::Name(peer.outcome),peer.run,peer.wish?"true":"false",age(policy.PeerAt()));
    out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"\"player\":{\"screen\":\"%08X\",\"movie\":\"%08X:%08X\",\"active\":%s,\"started\":%s,\"paused\":%s,\"skippable\":%s,"
        "\"skipPosted\":%s,\"updates\":%u,\"ageMs\":%lld,\"thread\":%u},\"pause\":{\"requested\":\"%08X\",\"applied\":\"%08X\",\"movie\":%s},\"movies\":[",
        unsigned(player.screen),player.movie.leaf,player.movie.parent,player.active?"true":"false",player.started?"true":"false",player.paused?"true":"false",
        player.skippable?"true":"false",player.posted?"true":"false",player.updates,age(player.at),player.thread,requested,applied,applied&kMovieMask?"true":"false");
    out+=row;
    for(unsigned i=0;i<movieCount;++i){const auto& m=movies[i];const auto* r=RowOf(m.id);
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"name\":\"%s\",\"file\":\"%s\",\"headFired\":%d,\"headTriggers\":%u,\"headHeld\":%u,"
            "\"triggers\":%u,\"refused\":%u,\"events\":%u,\"triggeredAgeMs\":%lld,\"startedAgeMs\":%lld,\"endedAgeMs\":%lld,\"outputs\":{",
            i?",":"",m.id.leaf,m.id.parent,r?r->name:"",r?r->file:"",m.headFired,m.headTriggers,m.headHeld,m.triggers,m.refused,m.events,
            age(m.triggeredAt),age(m.startedAt),age(m.endedAt));out+=row;
        for(unsigned k=0;k<m.outputCount;++k){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%08X\":%u",k?",":"",m.outputs[k].key,m.outputs[k].count);out+=row;}
        out+="},\"volumes\":{";
        for(unsigned k=0;r&&k<16&&r->probes[k];++k){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%08X\":{\"on\":%d,\"afterEnd\":%d}",k?",":"",r->probes[k],m.probe[k],(r->probeOn>>k)&1);out+=row;}
        out+="}}";}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"counters\":{\"runs\":%u,\"asks\":%u,\"duplicatesHeld\":%u,\"skipsHeld\":%u,\"catchUps\":%u,\"ownRuns\":%u,\"refusals\":%u,"
        "\"cuts\":%u,\"skips\":%u,\"lateSkipped\":%u,\"startGiveUps\":%u,\"movieStarts\":%u,\"lostPlayer\":%u,\"received\":%u,\"stale\":%u,\"sent\":%u},",
        c.runs,c.asks,c.duplicatesHeld,c.skipsHeld,c.catchUps,c.ownRuns,c.refusals,c.cuts,c.skips,c.lateSkipped,c.startGiveUps,c.movieStarts,c.lostPlayer,
        c.received,c.stale,c.sent);out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"\"native\":{\"phases\":%u,\"phasesPlaying\":%u,\"ticksPlaying\":%u,\"headApplied\":%u,\"headRefused\":%u,\"movieApplied\":%u,"
        "\"movieRefused\":%u,\"skipsPressed\":%u,\"skipActs\":%u,\"cutActs\":%u,\"latePosted\":%u,\"sendFailed\":%u,\"rejected\":%u,\"levers\":%u,\"lastRefusal\":\"%s\"}}",
        stats.phases,stats.phasesPlaying,stats.ticksPlaying,stats.headApplied,stats.headRefused,stats.movieApplied,stats.movieRefused,stats.skipsPressed,
        stats.skipActs,stats.cutActs,stats.latePosted,stats.sendFailed,stats.rejected,stats.levers,stats.lastRefusal);out+=row;
    return out;
}
}  // namespace aimp
