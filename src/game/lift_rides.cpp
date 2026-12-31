#include "game/lift_rides.h"
#include "game/beat_relay.h"
#include "game/device_in_use.h"
#include "game/lift_policy.h"
#include "game/level_scripts.h"
#include "game/trigger_policy.h"
#include "game/entity_path.h"
#include "game/npc_position_native.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "game/player_teleport.h"
#include "game/door_trace.h"
#include "net/lift_wire.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/log.h"
#include <atomic>
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

namespace aimp { namespace {
namespace lc=lift_catalog;
namespace lp=lift_policy;
namespace lw=lift_wire;
uintptr_t base=0;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool Root(uintptr_t body,float out[3]){return body&&Copy(body+0x70,out,12)&&std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}
uintptr_t Base(){if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));return base;}

// Retail UI_Icon (door_trace.cpp UiStart): entity vtable, its +14 interface, its type word.
constexpr uint32_t kIconVt=0xE3D018,kIconIface=0xE3CC50,kIconType=0x5669DD46;
// 16BFE0 checks 4F0530(interface, handle*) before it emits start: the icon's own "may use" parameter.
const uint8_t kUsablePrologue[]={0x55,0x8B,0xEC,0x51,0x8B,0x55,0x08,0x8D,0x45,0xFF,0x50,0x68};

enum class Side : uint8_t {Off,Host,Client};
Side side=Side::Off;uint64_t authority=0;uint64_t peers[4]{};unsigned peerCount=0;
lp::LiftState lifts[lc::Capacity];
lp::ZoneState zones[lc::Capacity][2];lp::Arrive arrives[lc::Capacity];uint32_t zoneGiven=0,zoneRefused=0,zoneNatural=0;   // zones: of the world, not the session

// Entity -> catalog row caches (VariableThePlayer and UI_Icon entities), per load generation.
struct Cached {uintptr_t entity=0;uint32_t id=0,generation=0;uint8_t lift=0xFF,floor=0,what=0;};   // what: kind or button
Cached players[16],icons[16];unsigned playerNext=0,iconNext=0;
bool Lookup(Cached* cache,unsigned size,unsigned& next,uintptr_t entity,bool icon,unsigned& lift,unsigned& floor,uint8_t& what){
    const auto id=Word(entity+0xC),generation=CharacterSpawnGeneration();
    if(!lp::IsLiftLeaf(id))return false;
    for(unsigned i=0;i<size;++i){const auto& c=cache[i];
        if(c.entity==entity&&c.id==id&&c.generation==generation){if(c.lift==0xFF)return false;lift=c.lift;floor=c.floor;what=c.what;return true;}}
    entity_path::Path path;uint32_t pair[2]{};bool found=false;
    if(entity_path::Capture(entity,Read,path)&&trigger_policy::PathPair(path.ids.data(),path.count,pair)){
        if(icon){lw::Button b;found=lp::FindIcon(pair[0],pair[1],lift,floor,b);what=uint8_t(b);}
        else{lp::PlayerKind k;found=lp::FindPlayer(pair[0],pair[1],lift,floor,k);what=uint8_t(k);}
    }
    auto& c=cache[next++%size];c.entity=entity;c.id=id;c.generation=generation;c.lift=found?uint8_t(lift):0xFF;c.floor=uint8_t(floor);c.what=what;
    return found;
}

// Outbox / inbox.
struct Pending {lw::Message m;uint64_t peer=0;uint32_t at=0;};
Pending outbox[16];unsigned outCount=0;
Pending applyQueue[4];unsigned applyCount=0;      // host: accepted requests for the next frame pass
Pending rideQueue[4];unsigned rideCount=0;        // client: host rides to apply
uint64_t stream=0;uint32_t sequence=0,requestId=0,rideSerial=0;
lw::Receiver receiver;

struct Stats {
    uint32_t volumeEvents=0,hostPresses=0,suppressed=0,requestsSent=0,requestsReceived=0,applied=0,applyFailed=0,
             refused[unsigned(lw::Verdict::Count)]{},answersReceived=0,answerApplied=0,answerRefused=0,
             providerReads=0,copyAnswers=0,ridesDetected=0,ridesSent=0,ridesReceived=0,teleported=0,alreadyThere=0,
             notInCar=0,notRider=0,riderMismatch=0,teleportRefused=0,teleportBusy=0,rejected=0,duplicate=0,gap=0,sendFailed=0,overflow=0,heldPasses=0,stood=0,standRefused=0;
    const char* lastVerdict="none";const char* lastAction="none";const char* lastRefusal="none";
    uint8_t lastIconFlags=0;uint32_t lastRideAt=0;float lastDelta[3]{},lastTarget[3]{};
} stats;

void Queue(const lw::Message& m,uint64_t peer){
    if(outCount>=std::size(outbox)){++stats.overflow;return;}
    outbox[outCount++]={m,peer,GetTickCount()};
}
lw::Message Make(lw::Kind kind,unsigned lift){
    lw::Message m;m.kind=kind;m.lift=uint8_t(lift);m.generation=CharacterSpawnGeneration();m.ms=GetTickCount();return m;
}
uintptr_t BoundCopy(){
    FullPlayerNativeContext c;
    if(!FullPlayerCopyContext(c,false)||!c.body||c.generation!=CharacterSpawnGeneration())return 0;
    const auto r=FullPlayerRemoteGetSnapshot();
    return r.active&&r.bound&&!r.restartRequired&&r.generation==c.generation?c.body:0;
}
uint8_t Occupancy(unsigned lift,unsigned floor,uintptr_t host,uintptr_t copy){
    // The L-class events (who entered the car since the session began) or the car's geometry now.
    uint8_t bits=lifts[lift].occupancy[floor];float at[3]{};
    if(Root(host,at)&&lp::InBox(lp::T().lifts[lift].floors[floor],at,0.25f))bits|=1;
    if(Root(copy,at)&&lp::InBox(lp::T().lifts[lift].floors[floor],at,0.25f))bits|=2;
    return bits;
}

// Host: one accepted request, pressed natively on this machine's icon (frame pass, CATHODE lock held).
using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
using Callback=uintptr_t*(__thiscall*)(void*,uintptr_t*,uintptr_t*,uint32_t,uint32_t,const void*);
using Assign=void*(__thiscall*)(void*,const void*);
using Usable=bool(__thiscall*)(void*,void*);
// The copy's script pair is made up (character body +58): no script command finds it (lift_policy.h Stand).
bool MadeUp(uintptr_t copy){return copy&&trigger_policy::SyntheticPair(Word(copy+0x58));}
lp::Stand stand;struct {bool active=false;uint8_t lift=0,from=0;} landed;   // one press in flight per host (kPressBusyMs), under the lock
void GiveOutput(void* manager,const lp::Output& out,const char* what){
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
    const char* refusal=BeatRelayFireOutput(manager,out.entity.leaf,out.entity.parent,out.key);LeaveCriticalSection(critical);
    {Lock l;++(refusal?stats.standRefused:stats.stood);}
    AIMP_INFO("lift: %s for the friend's copy, which no script finds here: %s",what,refusal?refusal:"given");
}
void Stands(void* manager){
    lp::Output out;bool due,done;uint8_t given;
    {Lock l;due=lp::StandDue(stand,GetTickCount(),out);given=stand.given;done=landed.active;if(done)landed.active=false;}
    if(due)GiveOutput(manager,out,given>1?"the end of the press":"the press");
    if(done)GiveOutput(manager,lp::RideDone(landed.lift,landed.from),"the end of the ride");
}
// Host: the floor a ride goes to, if its zone is loaded already (the partner is there), will not report it: the car waits for that (lift_policy.h).
void Zones(void* manager){
    for(unsigned i=0;i<lp::T().count&&i<lc::Capacity;++i){
        lp::ZoneState z;unsigned f;
        {Lock l;if(!lp::ZoneLook(arrives[i],GetTickCount()))continue;f=arrives[i].floor;z=zones[i][f];}
        const auto& lift=lp::T().lifts[i];const auto& floor=lift.floors[f];const uint32_t key[2]={floor.zone.leaf,floor.zone.parent};
        auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
        uintptr_t handle=0;const uintptr_t empty=0;reinterpret_cast<Resolve>(base+0x5236A0)(manager,&handle,key);
        const bool owed=lp::ZoneOwed(z,handle?Word(handle+0xC):0),give=owed&&Config::Get().liftZoneReport;
        const char* refusal=give?BeatRelayCallPin(manager,floor.wait.leaf,floor.wait.parent,lp::kWaitZonePin):nullptr;
        if(handle)reinterpret_cast<Assign>(base+0x673C0)(&handle,&empty);
        LeaveCriticalSection(critical);
        {Lock l;++(!owed?zoneNatural:give&&!refusal?zoneGiven:zoneRefused);}
        AIMP_INFO("lift: %s rides to %s, whose zone %s",lift.name,floor.name,!owed?"is not loaded: it reports when it is":
            !give?"is loaded already and will not report: the car stays shut ([net] lift_zone_report = 0)":refusal?refusal:"is loaded already and will not report: reported for it");
    }
}
lw::Verdict PressLocked(void* manager,const lw::Message& request);
lw::Verdict Press(void* manager,const lw::Message& request){
    // The engine's recursive CATHODE lock, as the HUD's own start runs under it (door_trace.cpp UiStart).
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
    const auto verdict=Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager)?PressLocked(manager,request):lw::Verdict::Unresolved;
    LeaveCriticalSection(critical);return verdict;
}
lw::Verdict PressLocked(void* manager,const lw::Message& request){
    const auto& floor=lp::T().lifts[request.lift].floors[request.from];
    const lc::Pair& pair=request.button==lw::Button::Panel?floor.panelIcon:floor.calls[request.button==lw::Button::CallBack?1:0].icon;
    const uint32_t key[2]={pair.leaf,pair.parent};
    uintptr_t handle=0,message=0;const uintptr_t empty=0;
    reinterpret_cast<Resolve>(base+0x5236A0)(manager,&handle,key);
    const auto entity=handle?Word(handle+0xC):0;
    auto release=[&]{if(message)reinterpret_cast<Assign>(base+0xAA130)(&message,&empty);if(handle)reinterpret_cast<Assign>(base+0x673C0)(&handle,&empty);};
    if(!entity||Word(entity)!=base+kIconVt||Word(entity+0x14)!=base+kIconIface||Word(entity+0x10)!=kIconType){release();return lw::Verdict::Unresolved;}
    // The HUD's own pre-start checks: can_be_used (4F0530) and the entity's lock flag (+4 bit 9, read at 16C46E). The byte at +24 is no
    // lock: its bit 0 is "this machine's player looks at the icon" (events 0x36/0x37, the outputs highlight/unhighlight), and
    // reading it as one refused the friend's press whenever the host looked at the button (lift_small_client).
    const uint32_t entityFlags=Word(entity+4);uint8_t flags=uint8_t(entityFlags>>9&1);{Lock l;stats.lastIconFlags=flags;}
    const bool usable=reinterpret_cast<Usable>(base+0x4F0530)(reinterpret_cast<void*>(entity+0x14),&handle);
    if(!usable||flags){release();return lw::Verdict::Unusable;}
    reinterpret_cast<Callback>(base+0x526FF0)(manager,&message,&handle,0x200003,0,nullptr);   // a use event, source = the icon (as the HUD's)
    if(!message){release();return lw::Verdict::Unresolved;}
    {Lock l;auto& s=lifts[request.lift];s.owner=lp::Owner::Copy;s.pressAt=GetTickCount();s.pressFloor=request.from;s.pressButton=request.button;}
    const bool fired=DoorTraceUiStartOriginal(reinterpret_cast<void*>(entity+0x14),&handle,&message);
    release();
    if(!fired){Lock l;lifts[request.lift].owner=lp::Owner::None;return lw::Verdict::Unresolved;}
    if(MadeUp(BoundCopy())){Lock l;stand={true,request.lift,request.from,request.button,GetTickCount(),0};}
    return lw::Verdict::Applied;
}
// Client: the in-car panel box of the car this machine's own player stands in (lift_policy.h PanelFloor), as its own
// lift's arrived_at_* would leave it: LiftNumbers/PlayerTriggerBox_1 enabled and holding the player, so its
// on_entered shows the panel's UI_Icon. Frame pass, CATHODE lock taken, every 250 ms:
//   1. the box disabled (+18 null): a scripted 'enable' trigger (530640, kind = the method's ShortGuid; snapshot:
//      the box builds its volume, +18 phantom, +1C), at most every kPanelEnableRetryMs;
//   2. a later pass, the volume built: the box's enter event for the own player (530640, 0x1000000, as a volume
//      callback posts it) -- the new phantom never reports a body already inside (enabled, no PTB event, no prompt);
//   3. the player out of that car: the matching exit event (0x2000000), so on_exited hides the icon.
// A box that is live already is left to the engine for kPanelNativeEnterMs; no enter by then: 2.
constexpr uint32_t kPlayerTriggerBoxVt=0xE3A2B8;   // story_triggers.cpp HelperEntityVt (PTB)
constexpr uint32_t kVolumeEnter=0x1000000,kVolumeExit=0x2000000;
struct PanelEnable {uint32_t lastAt=0;bool enabled=false,entered=false;uint32_t subject[2]{};} panelEnables[lc::Capacity][2];
std::atomic<bool> panelReported[lc::Capacity][2]{};   // the engine reported this machine's player to the box, since it came in
uint32_t panelEnablePosts=0,panelEnableSkips=0,panelEnters=0,panelExits=0;
using EventFn=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);
// 0: no entity manager / not a PlayerTriggerBox, 1: box disabled, 2: box enabled (volume built).
int PanelBox(void* manager,const uint32_t key[2]){
    if(Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return 0;
    uintptr_t handle=0;const uintptr_t empty=0;
    reinterpret_cast<Resolve>(base+0x5236A0)(manager,&handle,key);
    const auto entity=handle?Word(handle+0xC):0;
    const int state=!entity||Word(entity)!=base+kPlayerTriggerBoxVt?0:Word(entity+0x18)?2:1;
    if(handle)reinterpret_cast<Assign>(base+0x673C0)(&handle,&empty);
    return state;
}
void ClientPanels(void* manager){
    static uint32_t checkedAt=0;const auto now=GetTickCount();
    if(now-checkedAt<250)return;checkedAt=now;
    const uint32_t body=npc_position_native::NativePlayer(base,Read);float own[3]{};
    if(!body||Word(body)!=base+0xEF5D80||!Root(body,own))return;
    const uint32_t subject[2]={Word(body+0x54),Word(body+0x58)};
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    for(unsigned l=0;l<lp::T().count&&l<lc::Capacity;++l){
        const int in=lp::PanelFloor(l,own);
        for(unsigned f=0;f<2;++f){
            auto& e=panelEnables[l][f];
            const uint32_t key[2]={lp::kPanelBoxLeaf,lp::T().lifts[l].floors[f].panelIcon.parent};
            enum class Post {None,Enable,Enter,Exit} post=Post::None;
            EnterCriticalSection(critical);
            if(int(f)!=in){
                // Left the car: balance the enter this module posted.
                if(e.entered&&PanelBox(manager,key)){
                    reinterpret_cast<EventFn>(base+0x530640)(manager,key,e.subject,kVolumeExit,0,0,0.0);post=Post::Exit;}
                if(e.entered||e.enabled||e.lastAt){e={};panelReported[l][f]=false;}
            }else{
                const int box=PanelBox(manager,key);
                if(box==1&&(!e.lastAt||now-e.lastAt>=lp::kPanelEnableRetryMs)){
                    reinterpret_cast<EventFn>(base+0x530640)(manager,key,key,lp::kEnableMethod,0,0,0.0);
                    e.enabled=true;e.entered=false;e.lastAt=now;post=Post::Enable;
                }else if(box==2&&(e.enabled?!e.entered:e.lastAt&&lp::PanelEnterDue(e.entered,panelReported[l][f],now-e.lastAt))){
                    reinterpret_cast<EventFn>(base+0x530640)(manager,key,subject,kVolumeEnter,0,0,0.0);
                    e.entered=true;e.subject[0]=subject[0];e.subject[1]=subject[1];post=Post::Enter;
                }else if(box==2&&!e.enabled&&!e.lastAt){e.lastAt=now;Lock lk;++panelEnableSkips;}
            }
            LeaveCriticalSection(critical);
            if(post==Post::None)continue;
            {Lock lk;if(post==Post::Enable)++panelEnablePosts;else if(post==Post::Enter)++panelEnters;else ++panelExits;}
            AIMP_INFO("lift: own player %s %s/%s: panel box %s",int(f)==in?"in":"left",lp::T().lifts[l].name,lp::T().lifts[l].floors[f].name,
                post==Post::Enable?"disabled here (own lift elsewhere): enable posted":post==Post::Enter?"enabled: own player's enter posted":"exit posted");
        }
    }
}
// The active level's lifts (level_scripts.h: TECH_COMMS, or another session level with [net] level_parity): lift_policy
// reads them; per-lift state, caches and queues start over when the table changes (both machines are in one level).
void Refresh(){
    const auto& table=level_scripts::Lifts();if(&lp::T()==&table)return;
    Lock l;if(&lp::T()==&table)return;lp::Use(table);
    for(auto& s:lifts)s={};for(auto& c:players)c={};for(auto& c:icons)c={};applyCount=rideCount=0;
    for(auto& row:zones)for(auto& z:row)z={};for(auto& a:arrives)a={};
    for(auto& row:panelEnables)for(auto& e:row)e={};for(auto& row:panelReported)for(auto& e:row)e=false;
    AIMP_INFO("lift: table of %s (%u lifts)",table.level[0]?table.level:"no level",table.count);
}
}  // namespace

void LiftRidesReset(){
    Refresh();
    Lock l;side=Side::Off;authority=0;peerCount=0;outCount=applyCount=rideCount=0;receiver={};stream=0;sequence=0;
    stand={};landed={};for(auto& a:arrives)a={};
    for(auto& s:lifts)s={};for(auto& row:panelEnables)for(auto& e:row)e={};for(auto& row:panelReported)for(auto& e:row)e=false;
}

void LiftRidesPanel(uint32_t leaf,uint32_t parent,bool local){
    if(leaf!=lp::kPanelBoxLeaf)return;
    Lock l;for(unsigned i=0;i<lp::T().count&&i<lc::Capacity;++i)for(unsigned f=0;f<2;++f)
        if(lp::T().lifts[i].floors[f].panelIcon.parent==parent){lp::PanelEntered(lifts[i],f);if(local)panelReported[i][f]=true;return;}
}

void LiftRidesOutput(uintptr_t entity,uint32_t key){
    if(key!=lp::kZoneLoaded&&key!=lp::kZoneUnloaded&&key!=lp::kDelayDone)return;
    if(!Base()||!entity)return;
    Refresh();if(!lp::Watched(Word(entity+0xC),key))return;
    entity_path::Path path;uint32_t pair[2]{};unsigned lift=0,floor=0;
    if(!entity_path::Capture(entity,Read,path)||!trigger_policy::PathPair(path.ids.data(),path.count,pair))return;
    if(key==lp::kDelayDone){if(lp::FindLive(pair[0],pair[1],lift,floor)){Lock l;lp::PanelEntered(lifts[lift],floor);}return;}
    if(!lp::FindZone(pair[0],pair[1],lift,floor))return;
    const bool loaded=key==lp::kZoneLoaded;{Lock l;zones[lift][floor]={entity,loaded};}
    AIMP_INFO("lift: the zone of %s/%s reports %s",lp::T().lifts[lift].name,lp::T().lifts[lift].floors[floor].name,loaded?"loaded":"unloaded");
}

void LiftRidesVolume(uint32_t leaf,uint32_t parent,uint8_t role,bool enter){
    unsigned lift=0,floor=0;if(!lp::FindBox(leaf,parent,lift,floor))return;
    if(role!=uint8_t(trigger_policy::Role::Local)&&role!=uint8_t(trigger_policy::Role::Copy))return;
    Lock l;++stats.volumeEvents;lp::Occupy(lifts[lift],floor,role==uint8_t(trigger_policy::Role::Copy),enter);
}

bool LiftRidesLocalUse(uintptr_t entity,uintptr_t message){
    if(!Base()||!entity||!message)return false;
    if(Word(entity)!=base+kIconVt||Word(entity+0x14)!=base+kIconIface||Word(entity+0x10)!=kIconType)return false;
    if((Word(message+0x20)&0xFFFF)!=3)return false;    // the HUD's use event
    unsigned lift=0,floor=0;uint8_t what=0;
    {Lock l;if(side==Side::Off||!Lookup(icons,std::size(icons),iconNext,entity,true,lift,floor,what))return false;}
    if(lp::T().lifts[lift].levelLoad)return false;          // the exit lift stays retail (level transition)
    Lock l;
    if(side==Side::Host){
        auto& s=lifts[lift];s.owner=lp::Owner::Host;s.pressAt=GetTickCount();s.pressFloor=uint8_t(floor);s.pressButton=lw::Button(what);
        ++stats.hostPresses;return false;
    }
    if(side!=Side::Client)return false;
    auto m=Make(lw::Kind::Request,lift);m.from=uint8_t(floor);m.button=lw::Button(what);m.id=++requestId?requestId:++requestId;
    Queue(m,authority);++stats.suppressed;
    AIMP_INFO("lift: the local %s of %s/%s suppressed; request %u sent to the host",
        what==0?"panel press":"call",lp::T().lifts[lift].name,lp::T().lifts[lift].floors[floor].name,m.id);
    return true;
}

bool LiftRidesPlayer(uintptr_t entity,uintptr_t& body){
    body=0;if(!Base()||!entity)return false;
    const auto id=Word(entity+0xC);if(!lp::IsLiftLeaf(id))return false;     // every other VariableThePlayer: one compare
    unsigned lift=0,floor=0;uint8_t what=0;
    {Lock l;if(side!=Side::Host||!Lookup(players,std::size(players),playerNext,entity,false,lift,floor,what))return false;}
    if(lp::T().lifts[lift].levelLoad)return false;
    const uintptr_t copy=BoundCopy();
    const uintptr_t host=npc_position_native::NativePlayer(base,Read);
    const auto now=GetTickCount();
    float copyAt[3]{};const bool copyKnown=Root(copy,copyAt);
    lw::Message ride;bool send=false;lp::PlayerOut out;
    {
        Lock l;++stats.providerReads;auto& s=lifts[lift];
        lp::LiftState view=s;view.occupancy[floor]=Occupancy(lift,floor,host,copy);
        lp::PlayerIn in;in.relay=Config::Get().liftRelay;in.copyBound=copy!=0;in.kind=lp::PlayerKind(what);in.floor=floor;in.now=now;
        out=lp::Player(in,view);
        if(out.ride){
            lp::Rode(s,floor,now);arrives[lift]={true,uint8_t(1-floor),now};s.owner=lp::Owner::None;++stats.ridesDetected;
            ride=Make(lw::Kind::Ride,lift);ride.from=uint8_t(floor);ride.to=uint8_t(1-floor);ride.riders=out.riders;
            ride.id=++rideSerial?rideSerial:++rideSerial;lp::Delta(lift,floor,ride.delta);
            if(copyKnown)std::memcpy(ride.copyRoot,copyAt,12);
            std::memcpy(stats.lastDelta,ride.delta,12);stats.lastRideAt=now;
            for(unsigned p=0;p<peerCount;++p)Queue(ride,peers[p]);
            send=true;
        }
        if(out.answer==lp::Answer::Copy)++stats.copyAnswers;
        if(send&&out.answer==lp::Answer::Copy&&MadeUp(copy))landed={true,uint8_t(lift),uint8_t(floor)};
    }
    if(send)AIMP_INFO("lift: %s rides from %s (riders host=%u client=%u); relayed",lp::T().lifts[lift].name,lp::T().lifts[lift].floors[floor].name,
        unsigned(out.riders&lw::RiderHost),unsigned((out.riders&lw::RiderClient)!=0));
    if(out.answer!=lp::Answer::Copy)return false;
    body=copy;return true;
}

void LiftRidesPhase(uintptr_t module,void* manager,unsigned mode){
    if(!Base()||module!=base||mode==1||mode==2)return;
    Refresh();
    if(Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    static int usable=-1;
    if(usable<0){uint8_t b[sizeof(kUsablePrologue)]{};usable=DeviceInUseHooked()||(Copy(base+0x4F0530,b,sizeof(b))&&!std::memcmp(b,kUsablePrologue,sizeof(b)))?1:0;
        if(!usable)AIMP_WARN("lift: UI_Icon usable check 4F0530 differs; friend requests are refused");}
    {bool client;{Lock l;client=side==Side::Client;}if(client){ClientPanels(manager);return;}}
    Stands(manager);Zones(manager);
    for(unsigned budget=0;budget<2;++budget){
        Pending p;
        {Lock l;if(side!=Side::Host||!applyCount)return;p=applyQueue[0];}
        lp::Hold hold;
        {Lock l;hold=lp::PanelHold(p.m.button,lifts[p.m.lift],GetTickCount()-p.at);if(hold==lp::Hold::Wait)++stats.heldPasses;}
        if(hold==lp::Hold::Wait)return;
        {Lock l;if(side!=Side::Host||!applyCount)return;std::memmove(applyQueue,applyQueue+1,sizeof(Pending)*(applyCount-1));--applyCount;}
        // Admitted again here: the copy may have walked away or the host pressed meanwhile.
        const uintptr_t copy=BoundCopy();float at[3]{};const bool known=Root(copy,at);
        lw::Verdict verdict;
        {
            Lock l;lp::RequestIn in;in.relay=Config::Get().liftRelay;in.lift=p.m.lift;in.floor=p.m.from;in.button=p.m.button;
            in.copyRoot=known?at:nullptr;in.now=GetTickCount();
            verdict=lp::Admit(in,lifts[p.m.lift]);
        }
        if(hold==lp::Hold::Expired)verdict=lw::Verdict::Busy;
        if(verdict==lw::Verdict::Applied)verdict=usable?Press(manager,p.m):lw::Verdict::Unusable;
        auto answer=Make(lw::Kind::Answer,p.m.lift);answer.from=p.m.from;answer.button=p.m.button;answer.id=p.m.id;answer.verdict=verdict;
        Lock l;Queue(answer,p.peer);
        if(verdict==lw::Verdict::Applied)++stats.applied;else{++stats.refused[unsigned(verdict)];if(verdict==lw::Verdict::Unresolved)++stats.applyFailed;}
        stats.lastVerdict=lw::VerdictName(verdict);
        AIMP_INFO("lift: the friend's %s of %s/%s (request %u): %s (icon flags %02X)",p.m.button==lw::Button::Panel?"panel press":"call",
            lp::T().lifts[p.m.lift].name,lp::T().lifts[p.m.lift].floors[p.m.from].name,p.m.id,lw::VerdictName(verdict),stats.lastIconFlags);
    }
}

void LiftRidesTick(uint64_t auth,const uint64_t* admitted,unsigned count,bool gameplay){
    Base();Refresh();
    const auto self=SteamTransport::Get().SelfSteamId();
    const bool relay=Config::Get().liftRelay&&Config::Get().triggerPolicy;
    Pending send[std::size(outbox)];unsigned sending=0;Pending ride;bool haveRide=false;
    {
        Lock l;
        peerCount=0;for(unsigned i=0;i<count&&peerCount<std::size(peers);++i)if(admitted&&admitted[i]&&admitted[i]!=self)peers[peerCount++]=admitted[i];
        if(!auth||!self||!relay||!gameplay){side=Side::Off;outCount=applyCount=rideCount=0;return;}
        if(auth!=authority){authority=auth;receiver={};outCount=applyCount=rideCount=0;for(auto& s:lifts)s={};}
        const bool host=auth==self;
        side=host?(peerCount?Side::Host:Side::Off):Side::Client;
        if(side==Side::Off){outCount=0;return;}
        if(!stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        for(unsigned i=0;i<outCount;++i){auto p=outbox[i];p.m.stream=stream;p.m.sequence=++sequence?sequence:++sequence;send[sending++]=p;}
        outCount=0;
        if(side==Side::Client&&rideCount){ride=rideQueue[0];haveRide=true;}
    }
    for(unsigned i=0;i<sending;++i){
        uint8_t bytes[lw::Bytes];const auto n=lw::Encode(send[i].m,bytes,sizeof(bytes),lp::T().count);
        const bool ok=n&&send[i].peer&&SteamTransport::Get().Send(send[i].peer,bytes,n,P2PSend::Reliable);
        Lock l;if(!ok)++stats.sendFailed;else if(send[i].m.kind==lw::Kind::Request)++stats.requestsSent;else if(send[i].m.kind==lw::Kind::Ride)++stats.ridesSent;
    }
    if(!haveRide)return;
    // Client: the host's ride for this machine's own player (one native fixed-point teleport).
    const auto generation=CharacterSpawnGeneration();
    PlayerTeleportInstall();
    const uint32_t body=PlayerTeleportAvailable()?npc_position_native::NativePlayer(base,Read):0;
    uint32_t id=0;float own[3]{};
    const char* action=nullptr;bool done=true;float target[3]{};
    if(!body||!Read(body+0x50,&id)||!id||!Root(body,own)){
        done=GetTickCount()-ride.at>=3000;   // the own player not readable yet: retry for a moment
        action=done?"no_local_player":nullptr;
    }else{
        const bool rider=(ride.m.riders&lw::RiderClient)!=0;
        const auto what=lp::Ride(ride.m.lift,ride.m.from,own,rider);
        if(what==lp::RideAction::AlreadyThere)action="already_there";
        else if(what==lp::RideAction::NotInCar)action=rider?"not_in_car":"not_rider";
        else{
            lp::Carry(ride.m.lift,ride.m.from,own,target);
            const auto state=PlayerTeleportRead().state;
            if(state==PlayerTeleportState::Queued||state==PlayerTeleportState::Verifying){
                done=GetTickCount()-ride.at>=3000;action=done?"teleport_busy":nullptr;
            }else if(PlayerTeleportQueuePoint(body,id,target,generation,lp::kTeleportProofMs))action=rider?"teleported":"teleported_rider_mismatch";
            else action="teleport_refused";
        }
    }
    if(!done)return;
    Lock l;
    if(rideCount){std::memmove(rideQueue,rideQueue+1,sizeof(Pending)*(rideCount-1));--rideCount;}
    if(!action)return;
    stats.lastAction=action;std::memcpy(stats.lastTarget,target,12);
    if(!std::strncmp(action,"teleported",10)){++stats.teleported;if(action[10])++stats.riderMismatch;
        auto& s=lifts[ride.m.lift];s.rode=true;s.rideAt=GetTickCount();}
    else if(!std::strcmp(action,"already_there"))++stats.alreadyThere;
    else if(!std::strcmp(action,"not_in_car")){++stats.notInCar;++stats.riderMismatch;}
    else if(!std::strcmp(action,"not_rider"))++stats.notRider;
    else if(!std::strcmp(action,"teleport_busy"))++stats.teleportBusy;
    else ++stats.teleportRefused;
    AIMP_INFO("lift: host ride %u of %s from %s: %s (own %.2f,%.2f,%.2f target %.2f,%.2f,%.2f riders %u)",ride.m.id,lp::T().lifts[ride.m.lift].name,
        lp::T().lifts[ride.m.lift].floors[ride.m.from].name,action,own[0],own[1],own[2],target[0],target[1],target[2],unsigned(ride.m.riders));
}

bool LiftRidesReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||lw::Get(data,4)!=lw::Magic)return false;
    lw::Message m;const bool decoded=lw::Decode(data,size,m,lp::T().count);
    Lock l;
    if(!decoded){++stats.rejected;stats.lastRefusal="malformed";return true;}
    if(side==Side::Off){++stats.rejected;stats.lastRefusal="relay_off";return true;}
    const bool fromHost=sender==authority;
    if(side==Side::Host?(fromHost||m.kind!=lw::Kind::Request):(!fromHost||m.kind==lw::Kind::Request)){
        ++stats.rejected;stats.lastRefusal="wrong_direction";return true;}
    uint32_t gap=0;const auto verdict=receiver.Admit(m,gap);
    if(verdict==lw::Receiver::Verdict::Duplicate){++stats.duplicate;return true;}
    stats.gap+=gap;
    const Pending p{m,sender,GetTickCount()};
    switch(m.kind){
    case lw::Kind::Request:
        ++stats.requestsReceived;
        if(applyCount>=std::size(applyQueue)){++stats.refused[unsigned(lw::Verdict::Busy)];auto a=Make(lw::Kind::Answer,m.lift);
            a.from=m.from;a.button=m.button;a.id=m.id;a.verdict=lw::Verdict::Busy;Queue(a,sender);return true;}
        applyQueue[applyCount++]=p;return true;
    case lw::Kind::Answer:
        ++stats.answersReceived;if(m.verdict==lw::Verdict::Applied)++stats.answerApplied;else ++stats.answerRefused;
        stats.lastVerdict=lw::VerdictName(m.verdict);return true;
    case lw::Kind::Ride:
        ++stats.ridesReceived;
        if(rideCount>=std::size(rideQueue)){++stats.overflow;return true;}
        rideQueue[rideCount++]=p;return true;
    }
    return true;
}

bool LiftRidesLately(uint32_t ms){Lock l;return stats.lastRideAt&&uint32_t(GetTickCount()-stats.lastRideAt)<ms;}
std::string LiftRidesJson(){
    std::string out;char row[1024];
    Lock l;const auto now=GetTickCount();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"enabled\":%s,\"side\":\"%s\",\"catalog\":%u,\"catalogLevel\":\"%s\",\"volumeEvents\":%u,\"hostPresses\":%u,"
        "\"requests\":{\"suppressed\":%u,\"sent\":%u,\"received\":%u,\"applied\":%u,\"applyFailed\":%u,\"refused\":{",
        Config::Get().liftRelay?"true":"false",side==Side::Host?"host":side==Side::Client?"client":"off",lp::T().count,lp::T().level,stats.volumeEvents,
        stats.hostPresses,stats.suppressed,stats.requestsSent,stats.requestsReceived,stats.applied,stats.applyFailed);
    out+=row;
    bool first=true;
    for(unsigned v=2;v<unsigned(lw::Verdict::Count);++v){if(!stats.refused[v])continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":%u",first?"":",",lw::VerdictName(lw::Verdict(v)),stats.refused[v]);out+=row;first=false;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"}},\"answers\":{\"received\":%u,\"applied\":%u,\"refused\":%u,\"lastVerdict\":\"%s\",\"lastIconFlags\":%u},"
        "\"provider\":{\"reads\":%u,\"copyAnswers\":%u},\"rides\":{\"detected\":%u,\"sent\":%u,\"received\":%u,\"teleported\":%u,"
        "\"alreadyThere\":%u,\"notInCar\":%u,\"notRider\":%u,\"riderMismatch\":%u,\"teleportRefused\":%u,\"teleportBusy\":%u,"
        "\"lastAction\":\"%s\",\"lastAgeMs\":%d,\"lastDelta\":[%.3f,%.3f,%.3f],\"lastTarget\":[%.3f,%.3f,%.3f]},"
        "\"wire\":{\"rejected\":%u,\"duplicate\":%u,\"gap\":%u,\"sendFailed\":%u,\"overflow\":%u,\"lastRefusal\":\"%s\"},"
        "\"panels\":{\"enabled\":%u,\"alreadyEnabled\":%u,\"enters\":%u,\"exits\":%u,\"heldPasses\":%u},\"stand\":{\"given\":%u,\"refused\":%u},\"zoneReports\":{\"given\":%u,\"refused\":%u,\"natural\":%u},\"lifts\":[",
        stats.answersReceived,stats.answerApplied,stats.answerRefused,stats.lastVerdict,unsigned(stats.lastIconFlags),stats.providerReads,stats.copyAnswers,
        stats.ridesDetected,stats.ridesSent,stats.ridesReceived,stats.teleported,stats.alreadyThere,stats.notInCar,stats.notRider,
        stats.riderMismatch,stats.teleportRefused,stats.teleportBusy,stats.lastAction,stats.lastRideAt?int(now-stats.lastRideAt):-1,
        stats.lastDelta[0],stats.lastDelta[1],stats.lastDelta[2],stats.lastTarget[0],stats.lastTarget[1],stats.lastTarget[2],
        stats.rejected,stats.duplicate,stats.gap,stats.sendFailed,stats.overflow,stats.lastRefusal,panelEnablePosts,panelEnableSkips,panelEnters,panelExits,stats.heldPasses,stats.stood,stats.standRefused,zoneGiven,zoneRefused,zoneNatural);
    out+=row;
    // The catalog's geometry (where a scenario aims and stands) and each lift's state.
    for(unsigned i=0;i<lp::T().count;++i){const auto& c=lp::T().lifts[i];const auto& s=lifts[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"name\":\"%s\",\"levelLoad\":%s,\"occupancy\":[%u,%u],\"owner\":%u,\"pressAgeMs\":%d,\"rideAgeMs\":%d,"
            "\"delta\":[%.3f,%.3f,%.3f],\"floors\":[",i?",":"",c.name,c.levelLoad?"true":"false",s.occupancy[0],s.occupancy[1],unsigned(s.owner),
            s.owner!=lp::Owner::None?int(now-s.pressAt):-1,s.rode?int(now-s.rideAt):-1,c.delta[0],c.delta[1],c.delta[2]);
        out+=row;
        for(unsigned f=0;f<2;++f){const auto& fl=c.floors[f];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"name\":\"%s\",\"box\":[%.3f,%.3f,%.3f],\"half\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,"
                "\"panelAim\":[%.3f,%.3f,%.3f],\"callAim\":[[%.3f,%.3f,%.3f],[%.3f,%.3f,%.3f]]}",f?",":"",fl.name,
                fl.boxCenter[0],fl.boxCenter[1],fl.boxCenter[2],fl.half[0],fl.half[1],fl.half[2],fl.boxYaw,fl.panelAim[0],fl.panelAim[1],fl.panelAim[2],
                fl.calls[0].aim[0],fl.calls[0].aim[1],fl.calls[0].aim[2],fl.calls[1].aim[0],fl.calls[1].aim[1],fl.calls[1].aim[2]);
            out+=row;}
        out+="]}";
    }
    out+="]}";
    return out;
}
}  // namespace aimp
