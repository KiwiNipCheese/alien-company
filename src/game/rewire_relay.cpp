#include "game/rewire_relay.h"
#include "game/trigger_policy.h"
#include "game/character_spawn.h"
#include "net/rewire_wire.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/code_signature.h"
#include "core/log.h"
#include <algorithm>
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <iterator>

namespace aimp { namespace {
namespace rw=rewire_wire;
// Retail AI.exe (SHA256 dde66521..., preferred base 00400000), RVAs verified with capstone:
//   RewireSystem    primary E0A7C0, interface E0A420 (ctor 113B60 allocates the 0x34-byte state at entity+20):
//                   state +5 on byte, +8 running_cost, +C system type, +10/+14 the entity's 8-byte key (8C3360);
//                   +280 113DD0 UI event handler: event 3 -> byte 1 + output on 4D2F60, event 4 -> byte 0 +
//                   output off 4D2F90 (the 0x200000 bit only feeds a no-op trace); +398 113C50 / +39C 113C60
//                   turn_on/turn_off_system write the byte only; +324/+328 save/load the byte.
//   RewireLocation primary E0ACC8, interface E0A930 (ctor 113FA0, init +218 16D5E0): state +4 power counter
//                   (sum of its systems' costs at init; save/load +324/+328), +14/+18 its key, +1C..+28 up to
//                   four system state pointers; +280 114270 UI event handler: event 3 -> counter -= x and
//                   output 4D2FE0, event 4 -> counter += x and output 4D3010, where x is the dword after the
//                   event's 8-byte payload (the system key): retail reads past it, so the counter takes heap
//                   residue, not the cost (tools/snapshot/native_paths_check.py rewire). Nothing reads it but
//                   save/load; the relay needs the handler to run (its output), not the counter.
//   Rewire UI       43F4C0 (Rewire_PowerOn) / 435E60 (Rewire_PowerOff): 930640(system key, system key, 0x200003/4,
//                   0, 0, 0.0) then 930640(location key, location key, same kind, 8, &system key, 0.0); the keys
//                   are the states' (436000 fills the UI tables from them). The power reservoir the Flash side
//                   reads (callback_get_power_in_resevoir 417550): UI manager [134A78C] lookup 410420("rewire"
//                   E0B314) +458.
//   930640 post (kind | 0x10000000, queued for the next trigger pass), 5236A0 key -> entity handle (+C entity),
//   673C0 handle assignment.
constexpr uint32_t kSystemVt=0xE0A7C0,kSystemIface=0xE0A420,kLocationVt=0xE0ACC8,kLocationIface=0xE0A930;
constexpr uint32_t kSystemEvent=0x113DD0,kLocationEvent=0x114270,kPost=0x530640,kResolve=0x5236A0,kAssign=0x673C0;
constexpr uint32_t kFind=0x410420,kRewireName=0xE0B314,kUiManager=0x134A78C,kReservoir=0x458;
constexpr uint32_t kManager=0x134EF40,kCathode=0x134EF48;
constexpr uint32_t kUiBit=0x200000;
constexpr uint32_t kHud=0x12F0DE8,kUse=0x27084,kUseRewire=3;   // which device this machine's player is at (3764F0)
constexpr uint32_t ExpectedMs=3000,PairMs=1000,SendAfterMs=300;

using EventFn=bool(__thiscall*)(void*,void*,void*);
using PostFn=void(__thiscall*)(void*,const void*,const void*,uint32_t,uint32_t,const void*,double);
using ResolveFn=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
using AssignFn=void*(__thiscall*)(void*,const void*);
using FindFn=uint32_t(__thiscall*)(void*,const char*);

uintptr_t base=0;bool installed=false,leverReady=false;const char* installReason="not_installed";
EventFn originalSystem=nullptr,originalLocation=nullptr;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(at<0x10000)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
// 530640 (alien_replica_owner) and 410420 (full_player_held) carry this mod's own detours once those install.
bool Signature(uint32_t rva,const uint8_t* bytes,size_t n){uint8_t b[16]{};return n<=sizeof(b)&&Copy(base+rva,b,n)&&code_signature::MatchesHere(b,bytes,n,base+rva);}

enum class Side : uint8_t {Off,Host,Client};
std::atomic<uint8_t> sideNow{0};
Side CurrentSide(){return Side(sideNow.load(std::memory_order_acquire));}
const char* SideName(Side s){return s==Side::Host?"host":s==Side::Client?"client":"off";}

// ---- native views (reads only) ----
struct System {uintptr_t entity=0,state=0;rw::Key key;};
struct Location {uintptr_t entity=0,state=0;rw::Key key;};
bool SystemOf(uintptr_t entity,System& out){
    out={};if(!entity||Word(entity)!=base+kSystemVt||Word(entity+0x14)!=base+kSystemIface)return false;
    const auto state=Word(entity+0x20);if(!state)return false;
    out={entity,state,{Word(state+0x10),Word(state+0x14)}};return out.key.Valid();
}
bool LocationOf(uintptr_t entity,Location& out){
    out={};if(!entity||Word(entity)!=base+kLocationVt||Word(entity+0x14)!=base+kLocationIface)return false;
    const auto state=Word(entity+0x20);if(!state)return false;
    out={entity,state,{Word(state+0x14),Word(state+0x18)}};return out.key.Valid();
}
bool Holds(const Location& l,uintptr_t systemState){for(unsigned i=0;i<4;++i)if(systemState&&Word(l.state+0x1C+4*i)==systemState)return true;return false;}
int On(const System& s){uint8_t v=2;return Copy(s.state+5,&v,1)&&v<=1?int(v):-1;}
int32_t Cost(const System& s){const auto v=int32_t(Word(s.state+8));return v>=0&&v<=1000?v:-1;}
int32_t Power(const Location& l){uint32_t v=0;return Copy(l.state+4,&v,4)?int32_t(v):0;}

// ---- relayed applies the handlers must let through (entity + event), and the host's relay on consumption ----
struct Expected {uintptr_t entity=0;uint8_t ev=0;uint32_t until=0;bool relay=false;rw::Message toggle;};
Expected expected[16];
bool TakeExpected(uintptr_t entity,uint8_t ev,Expected& out){
    const auto now=GetTickCount();
    for(auto& e:expected)if(e.entity==entity&&e.ev==ev&&int32_t(e.until-now)>0){out=e;e={};return true;}
    return false;
}

// ---- local UI toggles waiting for their location event (client: refused requests; host: own toggles) ----
struct Capture {rw::Message m;uintptr_t systemState=0;uint8_t ev=0;uint32_t at=0;bool paired=false;};
Capture captures[8];unsigned captureCount=0;
// Location events dispatched before their system's (the queue may run the UI's second post first).
rw::LocationsSeen<8> seenLocations;

struct Pending {rw::Message m;uint64_t peer=0;uint32_t at=0;};
Pending outbox[16];unsigned outCount=0;
Pending applyQueue[4];unsigned applyCount=0;     // host: friend requests for the next frame pass
Pending toggleQueue[8];unsigned toggleCount=0;   // client: host toggles for the next frame pass
uint64_t stream=0;uint32_t sequence=0,requestId=0,toggleSerial=0;rw::Receiver receiver;
Side side=Side::Off;uint64_t authority=0;uint64_t peers[4]{};unsigned peerCount=0;
int32_t ledger=0;   // host: power the friend's applied toggles freed (+) / drew (-) since the load
uint32_t ledgerGeneration=0;

struct Watch {rw::Key system,location;bool used=false,resolved=false,holds=false;int on=-1;int32_t cost=-1,power=0;};
Watch watches[4];
struct TwinOp {rw::Key system,location;int on=0;bool toggle=false;};
TwinOp twinOps[4];unsigned twinOpCount=0;
std::atomic<uint32_t> censusWanted{0};uint32_t censusAt=0;int32_t lastReservoir=-1;

struct Stats {
    uint32_t refused=0,locationRefused=0,unpaired=0,paired=0,requestsSent=0,requestsReceived=0,applied=0,refusedVerdict[unsigned(rw::Verdict::Count)]{},
             answersReceived=0,answerApplied=0,answerRefused=0,togglesSent=0,togglesReceived=0,togglesPosted=0,togglesAlreadyThere=0,
             togglesUnresolved=0,relayApplied[2]{},locationRelayApplied=0,hostUi[2]{},localUi=0,expectedExpired=0,rejected=0,duplicate=0,
             gap=0,sendFailed=0,overflow=0,leverSerial=0;
    const char* lastVerdict="none";const char* lastAction="none";const char* lastRefusal="none";const char* leverReason="idle";
    int32_t lastBudget=-1,lastCost=-1;
} stats;

int32_t Reservoir();
rw::Message Make(rw::Kind kind){rw::Message m;m.kind=kind;m.generation=CharacterSpawnGeneration();m.ms=GetTickCount();return m;}
void Queue(const rw::Message& m,uint64_t peer){if(outCount>=std::size(outbox)){++stats.overflow;return;}outbox[outCount++]={m,peer,GetTickCount()};}
// Caller holds the lock. A location event of this toggle that already ran pairs it at once.
void AddCapture(rw::Message m,uintptr_t systemState,uint8_t ev){
    if(captureCount>=std::size(captures)){++stats.overflow;return;}
    const auto now=GetTickCount();rw::SeenLocation hit;
    const bool paired=seenLocations.Take(ev,now,PairMs,[&](const rw::SeenLocation& r){Location l;l.state=r.state;return Holds(l,systemState);},hit);
    if(paired){m.location=hit.location;++stats.paired;}
    captures[captureCount++]={m,systemState,ev,now,paired};
}

// ---- the two hooked UI event handlers ----
bool __fastcall SystemEvent(void* self,void*,void* handle,void* trigger){
    const auto message=trigger?Word(reinterpret_cast<uintptr_t>(trigger)):0;const auto kind=message?Word(message+0x20):0;
    const uint8_t ev=uint8_t(kind&0xFFFF);
    System s;
    if(!(kind&kUiBit)||(ev!=3&&ev!=4)||!SystemOf(reinterpret_cast<uintptr_t>(self)-0x14,s))return originalSystem(self,handle,trigger);
    const bool on=ev==3;const auto who=CurrentSide();
    Expected hit;bool ours=false;{Lock l;ours=TakeExpected(s.entity,ev,hit);}
    if(ours){
        // Our relayed apply: the native handler writes the byte and fires the on/off output, as for the UI.
        const bool r=originalSystem(self,handle,trigger);const int now=On(s);
        {Lock l;++stats.relayApplied[on];if(hit.relay&&who==Side::Host){for(unsigned p=0;p<peerCount;++p)Queue(hit.toggle,peers[p]);}}
        AIMP_INFO("rewire: relayed %s of system %08X/%08X applied natively (byte %d, output %s fired)%s",on?"power on":"power off",
            s.key.leaf,s.key.parent,now,on?"on":"off",hit.relay&&who==Side::Host?"; relayed to the friend":"");
        return r;
    }
    if(who==Side::Client){
        // The friend's own UI toggle: no byte, no output here; the host decides.
        auto m=Make(rw::Kind::Request);m.on=on?1:0;m.system=s.key;m.cost=Cost(s);
        const auto hud=Word(base+kHud);if(hud&&Word(hud+kUse)==kUseRewire)m.budget=Reservoir();   // what the open box has left, this toggle not yet counted
        {Lock l;m.id=++requestId?requestId:++requestId;AddCapture(m,s.state,ev);++stats.refused;}
        AIMP_INFO("rewire: local %s of system %08X/%08X refused; request sent to the host (power left %d)",on?"power on":"power off",s.key.leaf,s.key.parent,m.budget);
        return true;
    }
    const bool r=originalSystem(self,handle,trigger);
    if(who==Side::Host){
        auto m=Make(rw::Kind::Toggle);m.on=on?1:0;m.system=s.key;m.cost=Cost(s);
        {Lock l;m.id=++toggleSerial?toggleSerial:++toggleSerial;AddCapture(m,s.state,ev);++stats.hostUi[on];}
        AIMP_INFO("rewire: host's own %s of system %08X/%08X applied natively; relayed",on?"power on":"power off",s.key.leaf,s.key.parent);
    }else{Lock l;++stats.localUi;}
    return r;
}
bool __fastcall LocationEvent(void* self,void*,void* handle,void* trigger){
    const auto message=trigger?Word(reinterpret_cast<uintptr_t>(trigger)):0;const auto kind=message?Word(message+0x20):0;
    const uint8_t ev=uint8_t(kind&0xFFFF);
    Location loc;
    if(!(kind&kUiBit)||(ev!=3&&ev!=4)||!LocationOf(reinterpret_cast<uintptr_t>(self)-0x14,loc))return originalLocation(self,handle,trigger);
    const auto who=CurrentSide();
    Expected hit;bool ours=false;{Lock l;ours=TakeExpected(loc.entity,ev,hit);}
    if(ours){const bool r=originalLocation(self,handle,trigger);Lock l;++stats.locationRelayApplied;return r;}
    if(who==Side::Off)return originalLocation(self,handle,trigger);
    {
        // The UI posts the system's event, then the location's, but the queue may dispatch either first: pair it
        // with the newest unpaired toggle of the same event whose system this location holds, or keep it for the
        // system's event still to come (AddCapture; unpaired once it expires in the tick).
        Lock l;const auto now=GetTickCount();bool found=false;
        for(unsigned i=captureCount;i-->0;){auto& c=captures[i];
            if(!c.paired&&c.ev==ev&&now-c.at<PairMs&&Holds(loc,c.systemState)){c.m.location=loc.key;c.paired=true;found=true;++stats.paired;break;}}
        if(!found&&!seenLocations.Add({loc.key,loc.state,ev,now})){++stats.overflow;++stats.unpaired;}
        if(who==Side::Client)++stats.locationRefused;
    }
    if(who==Side::Client)return true;     // the friend's location counter follows the host's toggle instead
    return originalLocation(self,handle,trigger);
}

// ---- native application (frame pass, CATHODE held) ----
uintptr_t ResolveKey(void* manager,const rw::Key& k){
    if(!k.Valid())return 0;uintptr_t handle=0;const uintptr_t empty=0;const uint32_t key[2]={k.leaf,k.parent};
    reinterpret_cast<ResolveFn>(base+kResolve)(manager,&handle,key);
    const auto entity=handle?Word(handle+0xC):0;
    if(handle)reinterpret_cast<AssignFn>(base+kAssign)(&handle,&empty);
    return entity;
}
int32_t Reservoir(){
    const auto ui=Word(base+kUiManager);if(!ui)return -1;
    const auto entry=reinterpret_cast<FindFn>(base+kFind)(reinterpret_cast<void*>(ui),reinterpret_cast<const char*>(base+kRewireName));
    if(!entry)return -1;const auto v=int32_t(Word(entry+kReservoir));return v>=0&&v<=100000?v:-1;
}
// Exactly the Rewire UI's power on/off (43F4C0/435E60): the system's event, then the location's with the system key.
// mark: the handlers let these two through (a relayed apply); relay: the host sends `toggle` once its system handler ran.
void Post(void* manager,const System& s,const Location* loc,bool on,bool mark,bool relay,const rw::Message& toggle){
    const uint8_t ev=on?3:4;const uint32_t kind=on?0x200003u:0x200004u;
    const uint32_t systemKey[2]={s.key.leaf,s.key.parent};
    if(mark){Lock l;const auto until=GetTickCount()+ExpectedMs;unsigned placed=0;
        for(auto& e:expected){if(e.entity)continue;
            if(placed==0)e={s.entity,ev,until,relay,toggle};else e={loc->entity,ev,until,false,{}};
            if(++placed==(loc?2u:1u))break;}
        if(placed<(loc?2u:1u))++stats.overflow;}
    reinterpret_cast<PostFn>(base+kPost)(manager,systemKey,systemKey,kind,0,nullptr,0.0);
    if(loc){const uint32_t locationKey[2]={loc->key.leaf,loc->key.parent};
        reinterpret_cast<PostFn>(base+kPost)(manager,locationKey,locationKey,kind,8,systemKey,0.0);}
}
bool ResolvePair(void* manager,const rw::Key& systemKey,const rw::Key& locationKey,System& s,Location& loc,bool& haveLocation,bool& holds){
    haveLocation=false;holds=true;
    if(!SystemOf(ResolveKey(manager,systemKey),s)||!(s.key==systemKey))return false;
    if(locationKey.Empty())return true;
    haveLocation=LocationOf(ResolveKey(manager,locationKey),loc)&&loc.key==locationKey;
    holds=haveLocation&&Holds(loc,s.state);return true;
}
void HostApply(void* manager,const Pending& p){
    System s;Location loc;bool haveLocation=false,holds=false;
    rw::DecideIn in;in.resolved=ResolvePair(manager,p.m.system,p.m.location,s,loc,haveLocation,holds);
    in.locationOk=in.resolved&&holds;in.requested=p.m.on!=0;
    const int now=in.resolved?On(s):-1;in.resolved=in.resolved&&now>=0;in.current=now==1;
    in.cost=in.resolved?Cost(s):0;if(in.cost<0)in.cost=0;
    if(CharacterSpawnGeneration()!=ledgerGeneration){ledgerGeneration=CharacterSpawnGeneration();Lock l;ledger=0;}
    in.asked=p.m.budget;in.reservoir=Reservoir();{Lock l;in.ledger=ledger;lastReservoir=in.reservoir;}
    const auto verdict=rw::Decide(in);
    auto answer=Make(rw::Kind::Answer);answer.id=p.m.id;answer.on=p.m.on;answer.system=p.m.system;answer.location=p.m.location;
    const auto free=rw::FreePower(in);   // the wire carries -1 (unknown) .. 100000
    answer.verdict=verdict;answer.cost=in.resolved?in.cost:-1;answer.budget=free<0?(in.reservoir<0&&in.asked<0?-1:0):(free>100000?100000:free);
    if(verdict==rw::Verdict::Applied){
        auto toggle=Make(rw::Kind::Toggle);toggle.on=p.m.on;toggle.system=s.key;toggle.location=haveLocation?loc.key:rw::Key{};toggle.cost=in.cost;
        {Lock l;toggle.id=++toggleSerial?toggleSerial:++toggleSerial;ledger=rw::LedgerAfter(ledger,in.requested,in.cost);}
        Post(manager,s,haveLocation?&loc:nullptr,in.requested,true,true,toggle);
    }
    Lock l;Queue(answer,p.peer);stats.lastVerdict=rw::VerdictName(verdict);stats.lastBudget=answer.budget;stats.lastCost=answer.cost;
    if(verdict==rw::Verdict::Applied)++stats.applied;else ++stats.refusedVerdict[unsigned(verdict)];
    AIMP_INFO("rewire: the friend's %s of system %08X/%08X (request %u, location %08X/%08X, cost %d, free power %d): %s",
        p.m.on?"power on":"power off",p.m.system.leaf,p.m.system.parent,p.m.id,p.m.location.leaf,p.m.location.parent,in.cost,answer.budget,
        rw::VerdictName(verdict));
}
void ClientApply(void* manager,const Pending& p){
    System s;Location loc;bool haveLocation=false,holds=false;const char* action="posted";
    if(!ResolvePair(manager,p.m.system,p.m.location,s,loc,haveLocation,holds)||On(s)<0)action="system_unresolved";
    else if(On(s)==int(p.m.on))action="already_there";   // this machine's own script got there first
    else{
        if(!p.m.location.Empty()&&!holds)haveLocation=false;   // the system alone, as the host's handler ran it
        Post(manager,s,haveLocation?&loc:nullptr,p.m.on!=0,true,false,{});
    }
    Lock l;stats.lastAction=action;
    if(!std::strcmp(action,"posted"))++stats.togglesPosted;else if(!std::strcmp(action,"already_there"))++stats.togglesAlreadyThere;else ++stats.togglesUnresolved;
    AIMP_INFO("rewire: host toggle %u (%s of system %08X/%08X): %s",p.m.id,p.m.on?"power on":"power off",p.m.system.leaf,p.m.system.parent,action);
}
void TwinPhase(void* manager){
    TwinOp ops[std::size(twinOps)];unsigned n=0;
    {Lock l;n=twinOpCount;std::memcpy(ops,twinOps,sizeof(TwinOp)*n);twinOpCount=0;}
    for(unsigned i=0;i<n;++i){const auto& op=ops[i];if(!op.toggle)continue;
        System s;Location loc;bool haveLocation=false,holds=false;const char* reason="ui_toggle_posted";
        if(!ResolvePair(manager,op.system,op.location,s,loc,haveLocation,holds)||On(s)<0)reason="lever_system_unresolved";
        else if(!op.location.Empty()&&!holds)reason="lever_location_not_the_systems";
        else if(On(s)==op.on)reason="lever_already_there";
        else Post(manager,s,haveLocation?&loc:nullptr,op.on!=0,false,false,{});   // as this machine's own UI
        Lock l;stats.leverReason=reason;
        AIMP_INFO("rewire: twin lever %s of system %08X/%08X: %s",op.on?"power on":"power off",op.system.leaf,op.system.parent,reason);
    }
    const auto wanted=censusWanted.load(std::memory_order_relaxed);const auto now=GetTickCount();
    if(!wanted||now-wanted>3000||now-censusAt<250)return;
    censusAt=now;const auto reservoir=Reservoir();
    Watch copy[std::size(watches)];{Lock l;for(unsigned i=0;i<std::size(watches);++i)copy[i]=watches[i];lastReservoir=reservoir;}
    for(auto& w:copy){if(!w.used)continue;System s;Location loc;bool haveLocation=false,holds=false;
        w.resolved=ResolvePair(manager,w.system,w.location,s,loc,haveLocation,holds)&&On(s)>=0;
        w.holds=w.resolved&&haveLocation&&holds;w.on=w.resolved?On(s):-1;w.cost=w.resolved?Cost(s):-1;w.power=w.holds?Power(loc):0;}
    Lock l;for(unsigned i=0;i<std::size(watches);++i)if(watches[i].used&&watches[i].system==copy[i].system){
        watches[i].resolved=copy[i].resolved;watches[i].holds=copy[i].holds;watches[i].on=copy[i].on;watches[i].cost=copy[i].cost;watches[i].power=copy[i].power;}
}
void ClearQueues(){outCount=applyCount=toggleCount=captureCount=0;seenLocations.Clear();for(auto& e:expected)e={};}
// "<leaf>.<parent hash>" (the engine's key; the mailbox takes 64 characters, too few for two full paths) or a full
// dotted path (the key computed as entity_path's PathPair does).
bool KeyOf(const char* text,size_t length,rw::Key& key){
    uint32_t ids[64]{};unsigned count=0;if(!rw::ParsePath(text,length,ids,64,count))return false;
    if(count==2){key={ids[0],ids[1]};return true;}
    uint32_t pair[2]{};if(!trigger_policy::PathPair(ids,count,pair))return false;key={pair[0],pair[1]};return key.Valid();
}
}  // namespace

bool RewireRelayInstall(uintptr_t image){
    if(installed||leverReady)return image==base;if(!image)return false;base=image;
    // Both handlers: push ebx; mov ebx,[esp+0C]; push ebp; mov ebp,[esp+0C]; push esi (5-byte first instruction pair,
    // no branch into it). The post/resolve prologues carry relocated SEH addresses: the fixed bytes only.
    const uint8_t handler[]={0x53,0x8B,0x5C,0x24,0x0C,0x55,0x8B,0x6C,0x24,0x0C,0x56};
    const uint8_t seh[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    const uint8_t assign[]={0x55,0x8B,0x6C,0x24,0x08,0x56,0x8B,0xF1,0x3B,0xEE};
    const uint8_t find[]={0x83,0xEC,0x08,0x53,0x55,0x56,0x8B,0xF1};
    const uint8_t name[]={'r','e','w','i','r','e',0};
    if(!Signature(kSystemEvent,handler,sizeof(handler))||!Signature(kLocationEvent,handler,sizeof(handler))||
       !Signature(kPost,seh,sizeof(seh))||!Signature(kResolve,seh,sizeof(seh))||!Signature(kAssign,assign,sizeof(assign))||
       !Signature(kFind,find,sizeof(find))||!Signature(kRewireName,name,sizeof(name))||
       Word(base+kSystemIface+0x280)!=base+kSystemEvent||Word(base+kLocationIface+0x280)!=base+kLocationEvent||
       Word(base+kSystemIface+0x398)!=base+0x113C50||Word(base+kSystemIface+0x39C)!=base+0x113C60){
        installReason="signature_mismatch";AIMP_WARN("rewire: native signature mismatch; rewire relay and lever off");return false;}
    leverReady=true;
    if(!Config::Get().rewireRelay){installReason="relay_off";AIMP_INFO("rewire: relay off ([net] rewire_relay = 0); twin lever only");return true;}
    bool ok=HookFunction(reinterpret_cast<void*>(base+kSystemEvent),reinterpret_cast<void*>(&SystemEvent),reinterpret_cast<void**>(&originalSystem));
    ok=ok&&HookFunction(reinterpret_cast<void*>(base+kLocationEvent),reinterpret_cast<void*>(&LocationEvent),reinterpret_cast<void**>(&originalLocation));
    installed=ok;installReason=ok?"installed":"hook_failed";
    AIMP_INFO("rewire: relay hooks installed=%d (RewireSystem 113DD0, RewireLocation 114270 UI events)",int(ok));
    return ok;
}

void RewireRelayReset(){
    Lock l;side=Side::Off;sideNow.store(0,std::memory_order_release);authority=0;peerCount=0;ClearQueues();receiver={};stream=0;sequence=0;ledger=0;
}

void RewireRelayTick(uint64_t auth,const uint64_t* admitted,unsigned count,bool gameplay){
    const auto self=SteamTransport::Get().SelfSteamId();
    Pending send[std::size(outbox)];unsigned sending=0;
    {
        Lock l;
        peerCount=0;for(unsigned i=0;i<count&&peerCount<std::size(peers);++i)if(admitted&&admitted[i]&&admitted[i]!=self)peers[peerCount++]=admitted[i];
        if(!auth||!self||!installed||!gameplay){if(side!=Side::Off)ClearQueues();side=Side::Off;sideNow.store(0,std::memory_order_release);return;}
        if(auth!=authority){authority=auth;receiver={};ClearQueues();ledger=0;}
        side=auth==self?(peerCount?Side::Host:Side::Off):Side::Client;sideNow.store(uint8_t(side),std::memory_order_release);
        if(side==Side::Off){ClearQueues();return;}
        const auto now=GetTickCount();
        for(auto& e:expected)if(e.entity&&int32_t(e.until-now)<=0){e={};++stats.expectedExpired;}
        stats.unpaired+=seenLocations.Expire(now,PairMs);   // location events whose system's event never came
        // Captured UI toggles leave once their location event paired them (or it never came).
        unsigned keep=0;
        for(unsigned i=0;i<captureCount;++i){auto& c=captures[i];
            if(!c.paired&&now-c.at<SendAfterMs){captures[keep++]=c;continue;}
            if(side==Side::Client&&c.m.kind==rw::Kind::Request)Queue(c.m,authority);
            else if(side==Side::Host&&c.m.kind==rw::Kind::Toggle)for(unsigned p=0;p<peerCount;++p)Queue(c.m,peers[p]);}
        captureCount=keep;
        if(!stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        for(unsigned i=0;i<outCount;++i){auto p=outbox[i];p.m.stream=stream;p.m.sequence=++sequence?sequence:++sequence;send[sending++]=p;}
        outCount=0;
    }
    for(unsigned i=0;i<sending;++i){
        uint8_t bytes[rw::Bytes];const auto n=rw::Encode(send[i].m,bytes,sizeof(bytes));
        const bool ok=n&&send[i].peer&&SteamTransport::Get().Send(send[i].peer,bytes,n,P2PSend::Reliable);
        Lock l;if(!ok)++stats.sendFailed;else if(send[i].m.kind==rw::Kind::Request)++stats.requestsSent;else if(send[i].m.kind==rw::Kind::Toggle)++stats.togglesSent;
    }
}

bool RewireRelayReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||rw::Get(data,4)!=rw::Magic)return false;
    rw::Message m;const bool decoded=rw::Decode(data,size,m);
    Lock l;
    if(!decoded){++stats.rejected;stats.lastRefusal="malformed";return true;}
    if(side==Side::Off){++stats.rejected;stats.lastRefusal="relay_off";return true;}
    const bool fromHost=sender==authority;
    if(side==Side::Host?(fromHost||m.kind!=rw::Kind::Request):(!fromHost||m.kind==rw::Kind::Request)){++stats.rejected;stats.lastRefusal="wrong_direction";return true;}
    uint32_t gap=0;if(receiver.Admit(m,gap)==rw::Receiver::Verdict::Duplicate){++stats.duplicate;return true;}
    stats.gap+=gap;const Pending p{m,sender,GetTickCount()};
    switch(m.kind){
    case rw::Kind::Request:
        ++stats.requestsReceived;
        if(applyCount>=std::size(applyQueue)){auto a=Make(rw::Kind::Answer);a.id=m.id;a.on=m.on;a.system=m.system;a.location=m.location;
            a.verdict=rw::Verdict::Busy;Queue(a,sender);++stats.refusedVerdict[unsigned(rw::Verdict::Busy)];return true;}
        applyQueue[applyCount++]=p;return true;
    case rw::Kind::Answer:
        ++stats.answersReceived;if(m.verdict==rw::Verdict::Applied)++stats.answerApplied;else ++stats.answerRefused;
        stats.lastVerdict=rw::VerdictName(m.verdict);stats.lastBudget=m.budget;return true;
    case rw::Kind::Toggle:
        ++stats.togglesReceived;
        if(toggleCount>=std::size(toggleQueue)){++stats.overflow;return true;}
        toggleQueue[toggleCount++]=p;return true;
    }
    return true;
}

void RewireRelayPhase(uintptr_t module,void* manager,unsigned mode){
    if(!leverReady||module!=base||mode==1||mode==2||!CharacterSpawnGeneration())return;
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+kCathode);EnterCriticalSection(critical);
    if(Word(base+kManager)==reinterpret_cast<uintptr_t>(manager)){
        TwinPhase(manager);
        for(unsigned budget=0;budget<4;++budget){
            Pending p;bool host=false,have=false;
            {Lock l;if(side==Side::Host&&applyCount){p=applyQueue[0];std::memmove(applyQueue,applyQueue+1,sizeof(Pending)*(applyCount-1));--applyCount;host=have=true;}
             else if(side==Side::Client&&toggleCount){p=toggleQueue[0];std::memmove(toggleQueue,toggleQueue+1,sizeof(Pending)*(toggleCount-1));--toggleCount;have=true;}}
            if(!have)break;
            if(host)HostApply(manager,p);else ClientApply(manager,p);
        }
    }
    LeaveCriticalSection(critical);
}

const char* RewireTwinCommand(const std::string& command){
    if(!leverReady)return "rewire_unavailable";
    const bool toggle=command.rfind("twin-rewire-toggle:",0)==0,watch=command.rfind("twin-rewire-watch:",0)==0;
    if(!toggle&&!watch)return "unknown_twin_command";
    std::string args=command.substr(toggle?19:18);
    if(watch&&args=="clear"){Lock l;for(auto& w:watches)w={};return "rewire_watch_cleared";}
    // <system path>:<location path>[:<0|1>]
    const auto a=args.find(':');if(a==std::string::npos)return "rewire_bad_args";
    const auto b=args.find(':',a+1);
    if(toggle!=(b!=std::string::npos))return "rewire_bad_args";
    rw::Key system,location;
    if(!KeyOf(args.c_str(),a,system))return "rewire_bad_system_key";
    if(!KeyOf(args.c_str()+a+1,(b==std::string::npos?args.size():b)-a-1,location))return "rewire_bad_location_key";
    int on=0;if(toggle){const auto v=args.substr(b+1);if(v!="0"&&v!="1")return "rewire_bad_state";on=v=="1";}
    Lock l;
    bool watched=false;for(auto& w:watches)if(w.used&&w.system==system){watched=true;break;}
    if(!watched)for(auto& w:watches)if(!w.used){w={};w.used=true;w.system=system;w.location=location;watched=true;break;}
    if(watch)return watched?"rewire_watch_queued":"rewire_watch_full";
    if(twinOpCount>=std::size(twinOps))return "rewire_busy";
    twinOps[twinOpCount++]={system,location,on,true};++stats.leverSerial;stats.leverReason="queued";
    return "rewire_toggle_queued";
}

std::string RewireRelayJson(){
    censusWanted.store(std::max<uint32_t>(GetTickCount(),1),std::memory_order_relaxed);
    std::string out;char row[1600];
    Lock l;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"enabled\":%s,\"installed\":%s,\"lever\":%s,\"install\":\"%s\",\"side\":\"%s\","
        "\"local\":{\"refused\":%u,\"locationRefused\":%u,\"paired\":%u,\"unpaired\":%u,\"hostUiOn\":%u,\"hostUiOff\":%u,\"retailUi\":%u},"
        "\"requests\":{\"sent\":%u,\"received\":%u,\"applied\":%u,\"refused\":{",
        Config::Get().rewireRelay?"true":"false",installed?"true":"false",leverReady?"true":"false",installReason,SideName(side),
        stats.refused,stats.locationRefused,stats.paired,stats.unpaired,stats.hostUi[1],stats.hostUi[0],stats.localUi,
        stats.requestsSent,stats.requestsReceived,stats.applied);
    out+=row;bool first=true;
    for(unsigned v=2;v<unsigned(rw::Verdict::Count);++v){if(!stats.refusedVerdict[v])continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":%u",first?"":",",rw::VerdictName(rw::Verdict(v)),stats.refusedVerdict[v]);out+=row;first=false;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"}},\"answers\":{\"received\":%u,\"applied\":%u,\"refused\":%u,\"lastVerdict\":\"%s\",\"lastBudget\":%d,\"lastCost\":%d},"
        "\"toggles\":{\"sent\":%u,\"received\":%u,\"posted\":%u,\"alreadyThere\":%u,\"unresolved\":%u,\"lastAction\":\"%s\"},"
        "\"native\":{\"relayAppliedOn\":%u,\"relayAppliedOff\":%u,\"locationRelayApplied\":%u,\"expectedExpired\":%u},"
        "\"power\":{\"reservoir\":%d,\"ledger\":%d},"
        "\"wire\":{\"rejected\":%u,\"duplicate\":%u,\"gap\":%u,\"sendFailed\":%u,\"overflow\":%u,\"lastRefusal\":\"%s\"},"
        "\"twinLever\":{\"serial\":%u,\"reason\":\"%s\"},\"watch\":[",
        stats.answersReceived,stats.answerApplied,stats.answerRefused,stats.lastVerdict,stats.lastBudget,stats.lastCost,
        stats.togglesSent,stats.togglesReceived,stats.togglesPosted,stats.togglesAlreadyThere,stats.togglesUnresolved,stats.lastAction,
        stats.relayApplied[1],stats.relayApplied[0],stats.locationRelayApplied,stats.expectedExpired,lastReservoir,ledger,
        stats.rejected,stats.duplicate,stats.gap,stats.sendFailed,stats.overflow,stats.lastRefusal,stats.leverSerial,stats.leverReason);
    out+=row;first=true;
    for(const auto& w:watches){if(!w.used)continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"system\":\"%08X.%08X\",\"location\":\"%08X.%08X\",\"resolved\":%s,\"holds\":%s,"
            "\"on\":%d,\"cost\":%d,\"locationPower\":%d}",first?"":",",w.system.leaf,w.system.parent,w.location.leaf,w.location.parent,
            w.resolved?"true":"false",w.holds?"true":"false",w.on,w.cost,w.power);
        out+=row;first=false;}
    return out+"]}";
}
}  // namespace aimp
