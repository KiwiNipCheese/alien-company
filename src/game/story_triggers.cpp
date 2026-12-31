#include "game/story_triggers.h"
#include "game/trigger_policy.h"
#include "game/vent_passage.h"
#include "game/exit_waits.h"
#include "game/level_scripts.h"
#include "game/friend_acts.h"
#include "game/lift_rides.h"
#include "game/entity_path.h"
#include "game/npc_position_native.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/beat_relay.h"
#include "game/burning.h"
#include "game/burning_policy.h"
#include "game/second_turn.h"
#include "game/way_waits.h"
#include "game/player_teleport.h"
#include "game/character_spawn.h"
#include "net/trigger_wire.h"
#include "net/transport.h"
#include "net/session_timeouts.h"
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
using namespace trigger_policy;
namespace tc=trigger_catalog;
// The active level's table (level_scripts.h: TECH_COMMS, or another session level with [net] level_parity).
// A box whose group is off ([net] friend_acts) acts as before: mission 30's were nobody's, the explosion each player's own.
const tc::Row* FindActive(uint32_t leaf,uint32_t parent){
    const auto* row=trigger_policy::Find(level_scripts::Triggers(),leaf,parent);const auto group=friend_acts::OfVolume(leaf,parent);
    if(row&&!Config::Get().wayWaits&&way_waits::OwnWall(leaf,parent)){static tc::Row both;both=*row;both.cls=tc::Class::S;return &both;}
    if(!row||friend_acts::On(BeatRelayFriendActs(),group))return row;
    if(group==friend_acts::Comms30)return nullptr;
    static tc::Row own;own=*row;own.cls=tc::Class::P;return &own;}
uintptr_t base=0;bool attempted=false,fireHooks=false,eventHook=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
constexpr unsigned RoleCount=unsigned(Role::Count);

// Who is who, refreshed from the frame pass (at most every 50 ms).
struct Ids {uintptr_t local=0,copy=0;uint32_t localPair[2]{},copyPair[2]{};uintptr_t npc[18]{};uint32_t npcPair[18][2]{};unsigned npcCount=0;
            uint32_t generation=0,at=0;bool copyBound=false;};
Ids ids;
vent_passage::Passages vents;uint32_t ventGeneration=0;
Side side=Side::Off;uint32_t copyGoneAt=0;
second_turn::Ledge ledges[std::size(second_turn::Places)];second_turn::Rescue rescue;way_waits::Way ways[way_catalog::Capacity];     // ways that shut behind the first player (way_waits.h); where an NPC's lift sets a player down (second_turn.h), this load
uint32_t alone[4][2]{};unsigned aloneCount=0;        // boxes the host waited in for a friend who is gone: entered for him once
Role PairRole(const uint32_t p[2]){
    if(!p[0]&&!p[1])return Role::Other;
    if(ids.local&&p[0]==ids.localPair[0]&&p[1]==ids.localPair[1])return Role::Local;
    if(ids.copy&&p[0]==ids.copyPair[0]&&p[1]==ids.copyPair[1])return Role::Copy;
    for(unsigned i=0;i<ids.npcCount;++i)if(p[0]==ids.npcPair[i][0]&&p[1]==ids.npcPair[i][1])return Role::Npc;
    return Role::Other;
}
Role BodyRole(uintptr_t body){
    if(!body)return Role::Other;
    if(body==ids.local)return Role::Local;
    if(body==ids.copy)return Role::Copy;
    for(unsigned i=0;i<ids.npcCount;++i)if(body==ids.npc[i])return Role::Npc;
    return Word(body)==base+0xEF5D80?Role::Npc:Role::Other;
}

// Census.
struct Volume {uint32_t leaf=0,parent=0;const tc::Row* row=nullptr;uint32_t events[2][RoleCount]{},fired[2][RoleCount]{},use[RoleCount]{};
               uint32_t firedReplay=0,notFired=0,dropped=0,relayed=0,replayed=0,firedReplayEnter=0,relayedEnter=0,replayedEnter=0;uint8_t occupancy=0;
               uint8_t before[2]{};};   // client: fired by its own script before it was admitted to this world
Volume volumes[512];unsigned volumeCount=0,volumeOverflow=0;
void ForgetFired();
uint32_t countedGeneration=0;        // the load the occupancy belongs to
void NewCount(){const auto g=CharacterSpawnGeneration();if(g==countedGeneration)return;countedGeneration=g;ForgetFired();for(unsigned i=0;i<volumeCount;++i){auto& v=volumes[i];v.occupancy=0;v.before[0]=v.before[1]=0;}aloneCount=0;for(auto& l:ledges)l={};rescue={};for(auto& w:ways){w.owed=false;w.freeSince=0;}}
Volume* VolumeOf(uint32_t leaf,uint32_t parent,const tc::Row* row){
    for(unsigned i=0;i<volumeCount;++i)if(volumes[i].leaf==leaf&&volumes[i].parent==parent){volumes[i].row=row;return &volumes[i];}
    if(volumeCount>=std::size(volumes)){++volumeOverflow;return nullptr;}
    auto& v=volumes[volumeCount++];v={};v.leaf=leaf;v.parent=parent;v.row=row;return &v;
}
struct Filter {uint32_t leaf=0,parent=0,fired[2][RoleCount]{};};
Filter filters[48];unsigned filterCount=0,filterOverflow=0;
struct Recent {uint32_t tick=0,leaf=0,parent=0;bool enter=true,fired=false,known=false;Role role=Role::Other,fireRole=Role::Other;
               tc::Class cls=tc::Class::Native;Decision decision=Decision::Native;};
Recent recent[40];unsigned recentTotal=0;
// A volume event passed to native, waiting for its output to fire. The host relays a story
// event only once its box really fired (enabled, subject accepted), so a disabled one-shot the
// copy walks into again is never replayed on the client.
struct Pending {uint32_t leaf=0,parent=0,tick=0,recent=0;bool enter=true,replay=false,relay=false,standIn=false,before=false;trigger_wire::Event event;};   // before: posted without a session, not by an NPC
Pending pending[256];unsigned pendingCount=0;
uint32_t eventsTotal=0,eventsUnknown=0,byRole[RoleCount]{},byDecision[unsigned(Decision::Count)]{},
         firesTotal=0,firesByRole[RoleCount]{},firesReplay=0,firesUnmatched=0,firesUnresolved=0,notFired=0,pendingOverflow=0,
         relaySkipped=0;   // host: a passed story event whose box never fired (disabled, subject refused)
unsigned logged=0;

// Relay (net/trigger_wire.h).
struct In {trigger_wire::Event e;uint32_t at=0;bool waited=false,held=false;};
struct Relay {
    const char* role="off";uint64_t authority=0,stream=0;uint32_t sequence=0;
    uint32_t queued=0,sent=0,sendFailed=0,overflow=0;
    trigger_wire::Receiver receiver;In in[64];unsigned inCount=0;
    uint32_t received=0,rejected=0,duplicate=0,gap=0,newStream=0,queueFull=0,accepted=0,applied=0,applyRefused=0,
             waitingCopy=0,ownFallback=0,standIns=0,lastApplyMs=0,maxApplyMs=0,hostGeneration=0;
    const char* lastRefusal="none";
} relay;
Fired<trigger_wire::Event,256> fired;uint64_t friendHere=0;uint32_t caughtUp=0,owedTo=0,consumed=0;   // host (trigger_policy.h)
constexpr uint32_t kBeforeMs=500;constexpr unsigned kSendAtOnce=16;constexpr uint32_t kSendWindowMs=250;uint32_t windowAt=0;unsigned windowSent=0;   // the friend applies 8 a frame and keeps 64
// Client: the way out of a volume whose zone holds the own player's scene (exit_waits.h). forced: twin only, that exit as if the host's had come early.
struct ExitHold {exit_waits::Own own;uint32_t held=0,heldMs=0,longestMs=0,limits=0;const char* lastEnd="none";} exitHold;
struct ForcedExit {uint32_t leaf=0,parent=0,afterMs=0,since=0,sent=0,dropped=0;bool armed=false,owed=false;} forcedExit;
thread_local bool replaying=false,releasing=false;      // releasing: a way's own event, given late: this machine's player is its subject, and the relay treats it as any other
// lock held. Where the two stand in the place of a way.
bool InWay(const way_catalog::Row& r,uintptr_t body){float at[3]{};return body&&Copy(body+0x70,at,12)&&way_waits::Inside(r,at);}
int WayOf(uint32_t leaf,uint32_t parent){
    if(!Config::Get().wayWaits)return -1;const auto& t=level_scripts::Ways();const auto* r=way_waits::Find(t,leaf,parent);return r?int(r-t.rows):-1;}

void ForgetFired(){fired.Forget();}
void PushRecent(const Recent& r){recent[recentTotal%std::size(recent)]=r;++recentTotal;}
Recent* RecentAt(uint32_t index){
    if(index>=recentTotal||recentTotal-index>std::size(recent))return nullptr;
    return &recent[index%std::size(recent)];
}

// Subject of a firing output: the root subject handle of the TriggerInfo chain (5263A0: +8,
// then each parent +0C), its entity (handle +0C) and the CHARACTER adapter's body (4B4760:
// entity +E4, valid while body+50 == entity +E8). Read-only; no reference counts.
uintptr_t FireBody(uintptr_t handle){
    const auto info=Word(handle);if(!info)return 0;
    uint32_t subject=Word(info+8);uintptr_t parent=Word(info+0xC);
    for(unsigned guard=0;parent&&guard<16;++guard){subject=Word(parent+8);parent=Word(parent+0xC);}
    const auto entity=subject?Word(subject+0xC):0u;if(!entity)return 0;
    const auto body=Word(entity+0xE4);
    return body&&Word(body+0x50)==Word(entity+0xE8)?body:0;
}
Role FireRole(uintptr_t handle){return BodyRole(FireBody(handle));}
struct EntityPair {uintptr_t entity=0;uint32_t id=0,pair[2]{};};
EntityPair entityCache[64];unsigned entityNext=0;
bool PairOf(uintptr_t entity,uint32_t pair[2]){
    const auto id=Word(entity+0xC);if(!id)return false;
    for(const auto& c:entityCache)if(c.entity==entity&&c.id==id){pair[0]=c.pair[0];pair[1]=c.pair[1];return true;}
    entity_path::Path path;if(!entity_path::Capture(entity,Read,path)||!PathPair(path.ids.data(),path.count,pair))return false;
    auto& c=entityCache[entityNext++%std::size(entityCache)];c.entity=entity;c.id=id;c.pair[0]=pair[0];c.pair[1]=pair[1];
    return true;
}

// Fire helpers: thiscall(interface, a1, TriggerInfo handle*, double delay), ret 10.
enum Helper : unsigned {PtbEnter,PtbExit,PutbEnter,PutbExit,PutbUse,BoxEvent,TvfEnter,TvfExit,HelperCount};
constexpr uint32_t HelperRva[HelperCount]={0x4C5D50,0x4C5D80,0x4C5DB0,0x4C5DE0,0x4C5E10,0x4C5AB0,0x4CDB00,0x4CDB30};
// The GUID each pushes (RVAs of the static ShortGuids on_entered, on_exited, on_use, event, on_event_entered/exited).
constexpr uint32_t HelperGuid[HelperCount]={0x134FA20,0x134FA24,0x134FA34,0x134FA38,0x134FA3C,0x134F95C,0x135247C,0x1352480};
// Entity vtable and interface offset of the class whose vt+280/+284 calls each helper.
constexpr uint32_t HelperEntityVt[HelperCount]={0xE3A2B8,0xE3A2B8,0xE3A7C0,0xE3A7C0,0xE3A7C0,0xE39150,0xE16B00,0xE16B00};
constexpr uint32_t HelperInterface[HelperCount]={0x14,0x14,0x14,0x14,0x14,0x18,0x14,0x14};
using FireFn=void(__thiscall*)(void*,void*,void*,double);
FireFn fireOriginal[HelperCount]{};

void Observe(unsigned helper,uintptr_t iface,uintptr_t handle){
    const auto entity=iface-HelperInterface[helper];
    uint32_t pair[2]{};
    Lock l;
    const bool resolved=Word(entity)==base+HelperEntityVt[helper]&&PairOf(entity,pair);
    Role role=FireRole(handle);
    ++firesTotal;++firesByRole[unsigned(role)];
    if(!resolved){++firesUnresolved;return;}
    if(helper==TvfEnter||helper==TvfExit){
        Filter* f=nullptr;
        for(unsigned i=0;i<filterCount;++i)if(filters[i].leaf==pair[0]&&filters[i].parent==pair[1])f=&filters[i];
        if(!f&&filterCount<std::size(filters)){f=&filters[filterCount++];*f={};f->leaf=pair[0];f->parent=pair[1];}
        if(f)++f->fired[helper==TvfExit][unsigned(role)];else ++filterOverflow;
        return;
    }
    auto* v=VolumeOf(pair[0],pair[1],FindActive(pair[0],pair[1]));
    if(helper==PutbUse){if(v)++v->use[unsigned(role)];return;}
    const bool enter=helper==PtbEnter||helper==PutbEnter;
    if(v)++v->fired[enter?0:1][unsigned(role)];
    // Which volume event this output answers: the oldest pending one of this volume.
    for(unsigned i=0;i<pendingCount;++i){
        const auto& p=pending[i];
        if(p.leaf!=pair[0]||p.parent!=pair[1]||(helper!=BoxEvent&&p.enter!=enter))continue;
        if(p.standIn){   // the own player only lent its name (trigger_policy.h StandsIn): the copy fired it
            if(v){--v->fired[enter?0:1][unsigned(role)];++v->fired[enter?0:1][unsigned(Role::Copy)];}
            --firesByRole[unsigned(role)];++firesByRole[unsigned(Role::Copy)];role=Role::Copy;
        }
        if(p.enter&&!p.replay&&(role==Role::Local||role==Role::Copy))BeatRelayVolume(pair[0],pair[1],role==Role::Copy);   // a replay: at its apply
        if(p.replay){++firesReplay;if(v){++v->firedReplay;if(p.enter)++v->firedReplayEnter;}}
        if(auto* r=RecentAt(p.recent)){r->fired=true;r->fireRole=role;}
        if(p.before&&v&&v->before[p.enter?0:1]<255)++v->before[p.enter?0:1];
        if(p.relay&&side!=Side::Client){fired.Add(p.event);if(side==Side::Host){++relay.queued;if(v){++v->relayed;if(p.enter)++v->relayedEnter;}}}
        std::memmove(&pending[i],&pending[i+1],sizeof(Pending)*(pendingCount-i-1));--pendingCount;
        return;
    }
    ++firesUnmatched;
}
// Who walks into the flames of a Fire_Volume, or out of them (burning.h). It burns THE player of the machine, whoever came: the partner's copy is dropped here.
// The archetype's own box is class P already; the boxes a level adds to it (Additional_outer_boxes, 81 in 6 levels) are in no class.
bool Flames(bool enter,uintptr_t entity,uintptr_t handle){
    if(Word(entity+0xC)!=burning::kPlayers)return true;
    uint32_t pair[2]{};uintptr_t body;Role role;{Lock l;if(Word(entity)!=base+HelperEntityVt[TvfEnter]||!PairOf(entity,pair))return true;body=FireBody(handle);role=BodyRole(body);}
    if(role==Role::Copy){BurningCopyDropped();return false;}
    BurningEvent(pair[1],body,enter);return true;
}
template<unsigned N> void __fastcall Fire(void* iface,void*,void* a1,void* handle,double delay){
    Observe(N,reinterpret_cast<uintptr_t>(iface),reinterpret_cast<uintptr_t>(handle));
    if((N==TvfEnter||N==TvfExit)&&!Flames(N==TvfEnter,reinterpret_cast<uintptr_t>(iface)-HelperInterface[TvfEnter],reinterpret_cast<uintptr_t>(handle)))return;
    fireOriginal[N](iface,a1,handle,delay);
}

void Refresh(){
    const auto now=GetTickCount();
    {Lock l;if(ids.at&&now-ids.at<50)return;}
    Ids n;n.at=now;n.generation=CharacterSpawnGeneration();
    n.local=npc_position_native::NativePlayer(base,Read);
    if(n.local&&Word(n.local)==base+0xEF5D80){n.localPair[0]=Word(n.local+0x54);n.localPair[1]=Word(n.local+0x58);}else n.local=0;
    FullPlayerNativeContext c;
    if(FullPlayerCopyContext(c,false)&&c.body&&c.generation==n.generation){n.copy=c.body;n.copyPair[0]=Word(c.body+0x54);n.copyPair[1]=Word(c.body+0x58);}
    const auto r=FullPlayerRemoteGetSnapshot();
    n.copyBound=n.copy&&r.active&&r.bound&&!r.restartRequired&&r.generation==n.generation;
    for(unsigned i=0;i<18;++i){
        const auto b=Word(base+0x1307A48+i*0xB0);
        if(!b||b==n.local||b==n.copy||Word(b)!=base+0xEF5D80)continue;
        const auto profile=Word(b+0x64);if(!profile||!Word(profile+4))continue;
        n.npc[n.npcCount]=b;n.npcPair[n.npcCount][0]=Word(b+0x54);n.npcPair[n.npcCount][1]=Word(b+0x58);++n.npcCount;
    }
    Lock l;NewCount();
    // A copy that is gone is in no volume, whatever its exits said.
    if(ids.copy&&!n.copy&&ids.generation==n.generation)copyGoneAt=n.at?n.at:1;
    if(copyGoneAt&&!n.copy&&n.at-copyGoneAt>2000){copyGoneAt=0;for(unsigned i=0;i<volumeCount;++i){auto& v=volumes[i];v.occupancy&=uint8_t(~2u);
        if(v.row&&BothAlone(v.row->paired&&v.row->cls==tc::Class::B,v.occupancy)&&aloneCount<std::size(alone)){alone[aloneCount][0]=v.leaf;alone[aloneCount++][1]=v.parent;}}}
    if(n.copy)copyGoneAt=0;
    ids=n;
}
void Expire(uint32_t now){
    Lock l;unsigned keep=0;
    for(unsigned i=0;i<pendingCount;++i){
        if(now-pending[i].tick<=5000){pending[keep++]=pending[i];continue;}
        ++notFired;if(pending[i].relay)++relaySkipped;
        for(unsigned k=0;k<volumeCount;++k)if(volumes[k].leaf==pending[i].leaf&&volumes[k].parent==pending[i].parent)++volumes[k].notFired;
    }
    pendingCount=keep;
}
void Name(char* out,size_t size,uint32_t leaf,uint32_t parent){
    const auto* row=FindActive(leaf,parent);
    _snprintf_s(out,size,_TRUNCATE,"%s",row?row->name:"");
}
}  // namespace

void StoryTriggersInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 55 8B EC DD 45 10 8B 45 0C 8B 55 08 83 EC 08 DD 1C 24 50 68 <guid>: push ebp; mov ebp,esp; fld [ebp+10]; ...
    static const uint8_t prologue[]={0x55,0x8B,0xEC,0xDD,0x45,0x10,0x8B,0x45,0x0C,0x8B,0x55,0x08,0x83,0xEC,0x08,0xDD,0x1C,0x24,0x50,0x68};
    bool ok=true;
    for(unsigned i=0;i<HelperCount&&ok;++i){
        uint8_t bytes[sizeof(prologue)]{};
        ok=Copy(base+HelperRva[i],bytes,sizeof(bytes))&&!std::memcmp(bytes,prologue,sizeof(prologue))&&
           Word(base+HelperRva[i]+sizeof(prologue))==base+HelperGuid[i];
    }
    for(unsigned i=0;i<HelperCount&&ok;++i)ok=Word(base+HelperEntityVt[i])!=0;
    if(!ok){AIMP_WARN("story triggers: fire helper prologues differ; census of fired outputs not installed");return;}
    void* detours[HelperCount]={reinterpret_cast<void*>(&Fire<0>),reinterpret_cast<void*>(&Fire<1>),reinterpret_cast<void*>(&Fire<2>),
        reinterpret_cast<void*>(&Fire<3>),reinterpret_cast<void*>(&Fire<4>),reinterpret_cast<void*>(&Fire<5>),
        reinterpret_cast<void*>(&Fire<6>),reinterpret_cast<void*>(&Fire<7>)};
    FunctionHook hooks[HelperCount];
    for(unsigned i=0;i<HelperCount;++i)hooks[i]={reinterpret_cast<void*>(base+HelperRva[i]),detours[i],reinterpret_cast<void**>(&fireOriginal[i])};
    fireHooks=HookFunctionBatch(hooks,HelperCount);
    AIMP_INFO("story triggers: fire census installed=%d (PTB 4C5D50/4C5D80, PUTB 4C5DB0/4C5DE0/4C5E10, Box 4C5AB0, TVF 4CDB00/4CDB30); catalog %u volumes (%u levels; the active level's: level_scripts.h); policy=%d",
        fireHooks,tc::Count,tc::TableCount,Config::Get().triggerPolicy);
}
void StoryTriggersSetEventHook(bool installed){Lock l;eventHook=installed;if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));}

bool StoryTriggersAllowEvent(uintptr_t,const uint32_t* target,const uint32_t* source,uint32_t flags,uint32_t a,uint32_t b,uintptr_t returnAddress,uint32_t* standIn){
    if(!base)return true;
    const bool token=replaying;
    const auto rva=returnAddress-base;
    if(!token&&!releasing&&rva!=0x3F1EEF&&rva!=0x3F1FFF)return true;
    if((flags!=0x1000000&&flags!=0x2000000)||a||b)return true;
    uint32_t volume[2]{},subject[2]{};
    if(!Copy(reinterpret_cast<uintptr_t>(target),volume,8)||!Copy(reinterpret_cast<uintptr_t>(source),subject,8))return true;
    const bool enter=flags==0x1000000;
    const auto* row=FindActive(volume[0],volume[1]);
    Decision decision;Role role;bool log=false,lend=false;int held=-1;
    const int place=second_turn::PlaceOf(volume[0],volume[1]);bool own=false,partner=false,open=false;
    if(place>=0){const auto& p=second_turn::Places[place];BeatRelayCame(p.upLeaf,p.upParent,p.upKey,own,partner);}
    {
        Lock l;
        NewCount();
        role=PairRole(subject);
        auto* v=VolumeOf(volume[0],volume[1],row);
        uint8_t scratch=0;
        Input in;in.side=side;in.row=row;in.role=role;in.enter=enter;in.replay=token;in.either=Config::Get().ownershipStoryGateCopy;
        in.lift=Config::Get().liftRelay;in.scenes=Config::Get().sceneRelay;in.talks=Config::Get().talkEither;
        decision=Decide(in,v?v->occupancy:scratch);
        if(place>=0&&!token&&side!=Side::Client&&(role==Role::Local||role==Role::Copy)&&ledges[place].Keeps(enter,!Drops(decision),side==Side::Host&&own!=partner))
            {decision=enter?Decision::DropOccupied:Decision::DropWaitsForBoth;open=!enter;}
        if(const int w=token||releasing||(role!=Role::Local&&role!=Role::Copy)?-1:WayOf(volume[0],volume[1]);w>=0&&!Drops(decision)){
            const auto& r=level_scripts::Ways().rows[w];const bool copy=role==Role::Copy;
            const auto say=ways[w].Event(r,copy,enter,InWay(r,copy?ids.local:ids.copy),side==Side::Host);
            if(say==way_waits::Say::Hold){decision=Decision::DropWaitsForBoth;if(ways[w].held<=8)held=w;}
            lend=say==way_waits::Say::Lend;}
        if(!token&&(role==Role::Local||role==Role::Copy))vents.Event(volume[0],volume[1],role==Role::Copy,enter,GetTickCount());
        ++eventsTotal;if(!row)++eventsUnknown;++byRole[unsigned(role)];++byDecision[unsigned(decision)];
        if(v){++v->events[enter?0:1][unsigned(role)];if(Drops(decision))++v->dropped;if(decision==Decision::Replay){++v->replayed;if(enter)++v->replayedEnter;}}
        Recent r;r.tick=GetTickCount();r.leaf=volume[0];r.parent=volume[1];r.enter=enter;r.known=row!=nullptr;r.role=role;
        r.cls=row?row->cls:tc::Class::Native;r.decision=decision;
        const auto index=recentTotal;PushRecent(r);
        if(!Drops(decision)){
            if(pendingCount>=std::size(pending)){   // full: the oldest never fired
                ++pendingOverflow;++notFired;if(pending[0].relay)++relaySkipped;
                std::memmove(pending,pending+1,sizeof(Pending)*(pendingCount-1));--pendingCount;
            }
            auto& p=pending[pendingCount++];p={};p.leaf=volume[0];p.parent=volume[1];p.tick=r.tick;p.recent=index;p.enter=enter;p.replay=token;p.before=side==Side::Off&&!token&&role!=Role::Npc;
            if(!token&&row&&ids.local&&(lend||StandsIn(row->cls,role,decision,subject[1]))){
                p.standIn=true;++relay.standIns;standIn[0]=ids.localPair[0];standIn[1]=ids.localPair[1];
            }
            if(decision==Decision::PassRelay||(side==Side::Off&&Config::Get().triggerPolicy&&OwedLater(row,role,decision,in.scenes))){
                p.relay=true;auto& e=p.event;e.kind=enter?trigger_wire::Kind::Enter:trigger_wire::Kind::Exit;
                e.role=role==Role::Local?trigger_wire::Role::HostPlayer:trigger_wire::Role::ClientPlayer;e.cls=uint8_t(row->cls);
                e.generation=ids.generation;e.leaf=volume[0];e.parent=volume[1];e.hostMs=r.tick;
            }
        }
        log=decision!=Decision::Native&&decision!=Decision::Pass&&logged<64;if(log)++logged;
    }
    if(log)AIMP_INFO("story triggers: %s %s %08X:%08X (%s class %s) subject=%s %08X:%08X",DecisionName(decision),enter?"enter":"exit",
        volume[0],volume[1],row?row->name:"?",row?ClassName(row->cls):"-",RoleName(role),subject[0],subject[1]);
    if(open)AIMP_INFO("story triggers: %s: only one player is up; the place above stays open for the other",second_turn::Turns[place].name);
    if(held>=0)AIMP_INFO("way: %s: the %s player is through, the other one is still inside; it stays open",level_scripts::Ways().rows[held].name,role==Role::Copy?"other":"own");
    // A lift car's riders (class L, whatever the decision): game/lift_rides.cpp.
    if(row&&row->cls==tc::Class::L&&!token)LiftRidesVolume(volume[0],volume[1],uint8_t(role),enter);
    if(enter&&(role==Role::Local||role==Role::Copy))LiftRidesPanel(volume[0],volume[1],role==Role::Local);
    return !Drops(decision);
}

bool StoryTriggersLeader(uint32_t parent,uint32_t withinMs,bool& copy,uint32_t& ageMs){
    Lock l;const auto now=GetTickCount();
    const unsigned count=recentTotal<std::size(recent)?recentTotal:unsigned(std::size(recent));
    for(unsigned i=0;i<count;++i){const auto& r=recent[(recentTotal-1-i)%std::size(recent)];
        if(now-r.tick>withinMs)break;
        if(r.parent!=parent||!r.enter||!r.fired||!r.known||r.cls==tc::Class::P||r.cls==tc::Class::L||r.cls==tc::Class::Native)continue;
        if(r.fireRole!=Role::Local&&r.fireRole!=Role::Copy)continue;
        copy=r.fireRole==Role::Copy;ageMs=now-r.tick;return true;}
    return false;
}

void StoryTriggersImageTaken(){Lock l;NewCount();fired.Image();}

void StoryTriggersReset(){
    Lock l;side=Side::Off;relay.role="off";relay.authority=0;relay.inCount=0;relay.receiver={};relay.stream=0;relay.sequence=0;friendHere=0;
    // Who stands where stays counted (trigger_policy.h): the host plays on, and the copy's body leaves with its own exits.
}

void StoryTriggersTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay){
    const auto self=SteamTransport::Get().SelfSteamId();
    const bool policy=Config::Get().triggerPolicy;
    trigger_wire::Event send[kSendAtOnce];unsigned sending=0;uint64_t peers[4]{};unsigned peerCount=0;
    for(unsigned i=0;i<count&&peerCount<std::size(peers);++i)if(admitted&&admitted[i]&&admitted[i]!=self)peers[peerCount++]=admitted[i];
    {
        Lock l;
        if(!authority||!self){side=Side::Off;relay.role="off";friendHere=0;return;}
        if(relay.authority!=authority){relay.authority=authority;relay.receiver={};relay.inCount=0;friendHere=0;}
        const bool host=authority==self;
        relay.role=host?"host":"client";
        side=!policy||!gameplay?Side::Off:host?(peerCount?Side::Host:Side::Off):Side::Client;
        if(!host)return;
        if(side!=Side::Host){if(!peerCount||!policy)friendHere=0;return;}
        NewCount();
        // The same friend is admitted anew after every load it shares with this host (a change of clothes or level, a game over).
        if(friendHere!=peers[0]||fired.Anew()){friendHere=peers[0];fired.Admit();const auto owed=fired.last-fired.next;caughtUp+=owed;owedTo=fired.last;
            if(owed)AIMP_INFO("story triggers: %u story volumes fired while the friend loaded; sent now",owed);}
        if(!relay.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);relay.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        if(const auto now=GetTickCount();now-windowAt>=kSendWindowMs){windowAt=now;windowSent=0;}
        while(windowSent<kSendAtOnce&&fired.Owed()){++windowSent;auto e=fired.Take();e.late=int32_t(fired.next-owedTo)<=0;e.stream=relay.stream;e.sequence=++relay.sequence;if(!e.sequence)e.sequence=++relay.sequence;send[sending++]=e;}
    }
    for(unsigned i=0;i<sending;++i){
        uint8_t bytes[trigger_wire::Bytes];const auto n=trigger_wire::Encode(send[i],bytes,sizeof(bytes));
        bool ok=n!=0;for(unsigned p=0;p<peerCount;++p)ok=SteamTransport::Get().Send(peers[p],bytes,n,P2PSend::Reliable)&&ok;
        Lock l;if(ok)++relay.sent;else ++relay.sendFailed;
    }
}

bool StoryTriggersReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||trigger_wire::Get(data,4)!=trigger_wire::Magic)return false;
    trigger_wire::Event e;const bool decoded=trigger_wire::Decode(data,size,e);
    const auto self=SteamTransport::Get().SelfSteamId();
    Lock l;++relay.received;
    if(!decoded){++relay.rejected;relay.lastRefusal="malformed";return true;}
    if(!relay.authority||relay.authority==self||sender!=relay.authority){++relay.rejected;relay.lastRefusal="sender_is_not_the_host";return true;}
    const auto* row=FindActive(e.leaf,e.parent);
    if(!row||uint8_t(row->cls)!=e.cls){++relay.rejected;relay.lastRefusal="volume_not_in_catalog_or_class_differs";return true;}
    uint32_t gap=0;const auto verdict=relay.receiver.Admit(e,gap);
    if(verdict==trigger_wire::Receiver::Verdict::Duplicate){++relay.duplicate;return true;}
    if(verdict==trigger_wire::Receiver::Verdict::NewStream){++relay.newStream;relay.inCount=0;}
    relay.gap+=gap;relay.hostGeneration=e.generation;
    if(forcedExit.owed&&e.kind==trigger_wire::Kind::Exit&&e.leaf==forcedExit.leaf&&e.parent==forcedExit.parent){forcedExit.owed=false;++forcedExit.dropped;return true;}   // it was played early
    if(relay.inCount>=std::size(relay.in)){++relay.queueFull;relay.lastRefusal="queue_full";return true;}
    relay.in[relay.inCount++]={e,GetTickCount(),false};++relay.accepted;
    return true;
}

namespace {
// The barrier in a wall vent's opening, for the partner's copy (vent_passage.h). The lock is not held across the script call.
void VentStep(void* manager,uint32_t now){
    if(!Config::Get().ownershipVentPassage)return;
    vent_passage::Act acts[4];unsigned count;
    {Lock l;
     if(const auto g=CharacterSpawnGeneration();g!=ventGeneration){ventGeneration=g;vents.Reset();}
     if(!ids.copy)vents.CopyGone();
     count=vents.Take(now,acts,unsigned(std::size(acts)));}
    if(!count)return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    if(Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager))for(unsigned i=0;i<count;++i){
        const char* why=BeatRelayCallPin(manager,vent_passage::kBarrier,acts[i].parent,acts[i].away?vent_passage::kAway:vent_passage::kUp);
        static unsigned said=0;if(why||++said<=24)AIMP_INFO("vent passage: the barrier of vent %08X %s: %s",acts[i].parent,acts[i].away?"makes way for the partner's copy":"stands again",why?why:"asked for");}
    LeaveCriticalSection(section);
}
// Client, lock held: which of the waiting events may run now (relay.inCount: none). exit_waits.h.
unsigned NextIn(uint32_t now){
    const auto action=ids.local?Word(ids.local+0x36C):0;const bool authored=action&&Word(action)==base+exit_waits::kAuthoredAction;
    exitHold.own.See(authored,now);
    if(forcedExit.armed){
        if(!authored)forcedExit.since=0;else if(!forcedExit.since)forcedExit.since=now?now:1;
        else if(const auto* row=now-forcedExit.since>=forcedExit.afterMs?FindActive(forcedExit.leaf,forcedExit.parent):nullptr;row&&relay.inCount<std::size(relay.in)){
            trigger_wire::Event e;e.kind=trigger_wire::Kind::Exit;e.role=trigger_wire::Role::ClientPlayer;e.cls=uint8_t(row->cls);e.leaf=row->leaf;e.parent=row->parent;e.generation=relay.hostGeneration;
            relay.in[relay.inCount++]={e,now};forcedExit.armed=false;forcedExit.owed=true;++forcedExit.sent;
            AIMP_WARN("story triggers: twin: the exit of %s comes %u ms into this player's scene",row->name,now-forcedExit.since);}}
    const bool on=Config::Get().exitWaitsForScene,own=on&&exitHold.own.In(now);
    return exit_waits::Next(relay.inCount,[&](unsigned i){auto& q=relay.in[i];const bool enter=q.e.kind==trigger_wire::Kind::Enter,away=on&&!enter&&exit_waits::TakesAway(q.e.leaf,q.e.parent);
            const uint32_t waited=now-q.at;const bool waits=exit_waits::Waits(away,enter,own,waited);const auto* row=FindActive(q.e.leaf,q.e.parent);
            if(waits&&!q.held){q.held=true;++exitHold.held;AIMP_INFO("story triggers: exit of %s waits: it takes the zone of this player's own scene away",row?row->name:"?");}
            else if(!waits&&q.held){q.held=false;exitHold.heldMs=waited;if(waited>exitHold.longestMs)exitHold.longestMs=waited;
                exitHold.lastEnd=own?"limit":"scene_over";if(own)++exitHold.limits;AIMP_INFO("story triggers: exit of %s runs now, %u ms later (%s)",row?row->name:"?",waited,exitHold.lastEnd);}
            return waits;},
        [&](unsigned i,unsigned j){return relay.in[i].e.leaf==relay.in[j].e.leaf&&relay.in[i].e.parent==relay.in[j].e.parent;});
}
}
const char* StoryTriggersTwinExit(const std::string& command){
    if(!twin::Active())return "twin_only";
    unsigned leaf=0,parent=0,ms=0;if(sscanf_s(command.c_str(),"twin-exit-early:%8X:%8X:%u",&leaf,&parent,&ms)!=3||!exit_waits::TakesAway(leaf,parent))return "exit_bad_argument";
    Lock l;if(side!=Side::Client)return "exit_only_on_the_friend";
    forcedExit={};forcedExit.leaf=leaf;forcedExit.parent=parent;forcedExit.afterMs=ms;forcedExit.armed=true;return "exit_armed";
}
bool StoryVentOutput(uintptr_t entity,uint32_t key){
    if(!base||!entity||key!=vent_passage::kEntered||Word(entity+0xC)!=vent_passage::kOuterFilter||!Config::Get().ownershipVentPassage)return false;
    uint32_t pair[2]{};using Pair=uint32_t*(__thiscall*)(void*,uint32_t*);
    __try{reinterpret_cast<Pair>(base+0x4C3360)(reinterpret_cast<void*>(entity),pair);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    AcquireSRWLockExclusive(&lock);const bool holds=vents.Holds(pair[0],pair[1],key);ReleaseSRWLockExclusive(&lock);return holds;
}
// Where an NPC's lift sets the players down (second_turn.h): the exit of its box that was kept for a partner who does not come any more, and this
// machine's own player, should it stand behind the ledge's wall.
static void LedgeStep(void* manager,uint32_t now){
    for(unsigned i=0;i<std::size(second_turn::Places);++i){
        const auto& p=second_turn::Places[i];const float level=second_turn::Turns[i].level;bool own=false,partner=false;
        if(!BeatRelayCame(p.upLeaf,p.upParent,p.upKey,own,partner)||(!own&&!partner))continue;
        uint32_t subject[2]{},id=0,load=0;uintptr_t body=0;bool give=false,there=false;float at[3]{},copy[3]{};
        {Lock l;NewCount();
         there=ids.copy&&Copy(ids.copy+0x70,copy,12);
         if(side!=Side::Client&&ledges[i].held){const auto* v=VolumeOf(p.boxLeaf,p.boxParent,FindActive(p.boxLeaf,p.boxParent));
             give=v&&ids.local&&ledges[i].Release(!v->occupancy,own,partner,there,copy[1],level,now);subject[0]=ids.localPair[0];subject[1]=ids.localPair[1];}
         if(ids.local&&ids.generation==CharacterSpawnGeneration()&&Copy(ids.local+0x70,at,12)&&rescue.Step(own,second_turn::Outside(p,at,level),now)){
             body=ids.local;id=Word(body+0x50);load=ids.generation;}}
        if(give&&Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager)){
            using EventFn=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);const uint32_t volume[2]={p.boxLeaf,p.boxParent};
            AIMP_INFO("story triggers: %s: nobody is waited for up there any more; the others climb up now",second_turn::Turns[i].name);
            replaying=true;reinterpret_cast<EventFn>(base+0x530640)(manager,volume,subject,0x2000000,0,0,0.0);replaying=false;}
        if(!body)continue;
        const float* floor=second_turn::Floor(p,there,copy);const bool asked=PlayerTeleportQueuePoint(body,id,floor,load,500);
        if(asked){Lock l;rescue.Taken();}
        static unsigned said=0;if(asked||++said<=12)
        AIMP_WARN("%s: this player stands behind the ledge's wall, at %.3f,%.3f,%.3f; set back onto the ledge at %.3f,%.3f,%.3f: %s",second_turn::Turns[i].name,
            at[0],at[1],at[2],floor[0],floor[1],floor[2],asked?"asked":PlayerTeleportRead().reason);
    }
}
// What a way held back is given when nobody is left on its wrong side (way_waits.h).
static void WayStep(void* manager,uint32_t now){
    if(!Config::Get().wayWaits)return;const auto& t=level_scripts::Ways();
    for(unsigned i=0;i<t.count&&i<std::size(ways);++i){
        const auto& r=t.rows[i];uint32_t subject[2];
        {Lock l;NewCount();if(!ways[i].owed||(side==Side::Client&&!r.car))continue;
         if(!ways[i].Step(ids.local&&ids.generation==CharacterSpawnGeneration(),InWay(r,ids.local)||InWay(r,ids.copy),now))continue;
         subject[0]=ids.localPair[0];subject[1]=ids.localPair[1];}
        if(Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager)){Lock l;ways[i].owed=true;continue;}
        using EventFn=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);const uint32_t volume[2]={r.leaf,r.parent};
        AIMP_INFO("way: %s: nobody is left inside, it shuts now",r.name);
        releasing=true;reinterpret_cast<EventFn>(base+0x530640)(manager,volume,subject,r.car?0x2000000:0x1000000,0,0,0.0);releasing=false;}
}
void StoryTriggersPhase(uintptr_t module,void* manager,unsigned mode){
    if(!base||module!=base)return;
    Refresh();
    const auto now=GetTickCount();Expire(now);
    if(mode==1||mode==2||!eventHook)return;
    VentStep(manager,now);
    LedgeStep(manager,now);
    WayStep(manager,now);
    for(;;){
        uint32_t volume[2],subject[2];{Lock l;if(!aloneCount||side==Side::Client||!ids.local){aloneCount=side==Side::Client?0:aloneCount;break;}
            --aloneCount;volume[0]=alone[aloneCount][0];volume[1]=alone[aloneCount][1];subject[0]=ids.localPair[0];subject[1]=ids.localPair[1];}
        if(Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))break;
        using EventFn=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);
        AIMP_INFO("story triggers: nobody comes to %08X:%08X any more; it goes on for this player alone",volume[0],volume[1]);
        replaying=true;reinterpret_cast<EventFn>(base+0x530640)(manager,volume,subject,0x1000000,0,0,0.0);replaying=false;}
    for(unsigned budget=0;budget<8;++budget){
        In q;uint32_t subject[2]{};const char* refusal=nullptr;bool fallback=false,standIn=false;
        {
            Lock l;
            if(side!=Side::Client)return;
            const unsigned next=NextIn(now);if(next>=relay.inCount)return;
            q=relay.in[next];
            const auto* row=FindActive(q.e.leaf,q.e.parent);
            // The host relayed an SS as S (it passed only with scene_relay on there).
            const auto want=ReplaySubject(row?Effective(row->cls,false,true):tc::Class::S,uint8_t(q.e.role));
            if(Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))refusal="no_entity_manager";
            else if(!row)refusal="volume_not_in_catalog";
            else if(want==Subject::HostCopy&&ids.copyBound&&ids.local&&SyntheticPair(ids.copyPair[1])){
                subject[0]=ids.localPair[0];subject[1]=ids.localPair[1];standIn=true;}
            else if(want==Subject::HostCopy&&ids.copyBound){subject[0]=ids.copyPair[0];subject[1]=ids.copyPair[1];}
            else if(want==Subject::HostCopy&&now-q.at<session_timeouts::kNativeApplicationMs){
                if(!relay.in[next].waited){relay.in[next].waited=true;++relay.waitingCopy;}
                return;                                   // keep order: wait for the host's copy
            }
            else if(ids.local){subject[0]=ids.localPair[0];subject[1]=ids.localPair[1];fallback=want==Subject::HostCopy;}
            else if(now-q.at<session_timeouts::kNativeApplicationMs)return;   // own player not readable yet
            else refusal="no_subject";
            // Posted before the admission: a box answers in the next frame or never (the host's copy had no identity yet when it landed in
            // it). One that stays silent must not be taken for the answer to this replay.
            if(q.e.late&&!refusal)for(unsigned i=0;i<pendingCount;++i){const auto& p=pending[i];
                if(!p.before||p.leaf!=q.e.leaf||p.parent!=q.e.parent||p.enter!=(q.e.kind==trigger_wire::Kind::Enter))continue;
                if(now-p.tick<kBeforeMs)return;
                ++notFired;if(auto* v=VolumeOf(q.e.leaf,q.e.parent,row))++v->notFired;
                std::memmove(&pending[i],&pending[i+1],sizeof(Pending)*(pendingCount-i-1));--pendingCount;--i;}
            std::memmove(relay.in+next,relay.in+next+1,sizeof(In)*(relay.inCount-next-1));--relay.inCount;
            // The friend arrives beside the host: its own player, or the host's copy, may already have set the same box off here.
            if(q.e.late&&!refusal)if(auto* v=VolumeOf(q.e.leaf,q.e.parent,row))if(auto& own=v->before[q.e.kind==trigger_wire::Kind::Enter?0:1]){
                --own;++consumed;AIMP_INFO("story triggers: %s had fired here before the admission; the host's is not repeated",row->name);continue;}
            if(refusal){++relay.applyRefused;relay.lastRefusal=refusal;continue;}
            if(fallback)++relay.ownFallback;if(standIn)++relay.standIns;
        }
        const uint32_t volume[2]={q.e.leaf,q.e.parent};
        const uint32_t flags=q.e.kind==trigger_wire::Kind::Enter?0x1000000u:0x2000000u;
        using EventFn=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t,double);
        // Before it fires: whose steps they are. By the relay's word: the host's copy may only have lent this player's name.
        if(q.e.kind==trigger_wire::Kind::Enter)BeatRelayVolume(q.e.leaf,q.e.parent,q.e.role==trigger_wire::Role::HostPlayer);
        // The engine's own networked-trigger apply (B12, 3DE2A0) makes this call; it posts the
        // volume's callback into the frame queue, processed by the next frame's pass.
        replaying=true;
        reinterpret_cast<EventFn>(base+0x530640)(manager,volume,subject,flags,0,0,0.0);
        replaying=false;
        Lock l;++relay.applied;relay.lastApplyMs=now-q.at;if(relay.lastApplyMs>relay.maxApplyMs)relay.maxApplyMs=relay.lastApplyMs;
    }
}

std::string StoryTriggersJson(){
    std::string out;char row[768];char name[80];
    const auto passages=[]{char b[96];_snprintf_s(b,sizeof(b),_TRUNCATE,"\"ventPassage\":{\"opened\":%u,\"closed\":%u,\"held\":%u},",vents.opened,vents.closed,vents.held);return std::string(b);};
    auto roles=[](const uint32_t* c){static char b[64];_snprintf_s(b,sizeof(b),_TRUNCATE,"[%u,%u,%u,%u]",c[0],c[1],c[2],c[3]);return std::string(b);};
    const auto lifted=[]{char b[128];_snprintf_s(b,sizeof(b),_TRUNCATE,"\"ledge\":{\"held\":%s,\"kept\":%u,\"released\":%u,\"rescued\":%u},",ledges[0].held?"true":"false",ledges[0].kept,ledges[0].released,rescue.done);return std::string(b);};
    Lock l;const auto now=GetTickCount();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"eventHook\":%s,\"policy\":%s,\"side\":\"%s\",\"catalog\":%u,\"catalogLevel\":\"%s\","
        "\"ids\":{\"local\":\"%08X:%08X\",\"copy\":\"%08X:%08X\",\"copyBound\":%s,\"npcs\":%u},"
        "\"events\":{\"total\":%u,\"unknown\":%u,\"byRole\":%s,\"byDecision\":{",
        fireHooks?"true":"false",eventHook?"true":"false",Config::Get().triggerPolicy?"true":"false",
        side==Side::Host?"host":side==Side::Client?"client":"off",level_scripts::Triggers().count,level_scripts::Triggers().level,
        ids.localPair[0],ids.localPair[1],ids.copyPair[0],ids.copyPair[1],ids.copyBound?"true":"false",ids.npcCount,
        eventsTotal,eventsUnknown,roles(byRole).c_str());
    out+=row;out.insert(1,passages()+lifted());
    {std::string w="\"ways\":{\"on\":";w+=Config::Get().wayWaits?"true":"false";w+=",\"rows\":[";const auto& t=level_scripts::Ways();
     for(unsigned i=0;i<t.count&&i<std::size(ways);++i){const auto& r=t.rows[i];char b[256];
        _snprintf_s(b,sizeof(b),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"name\":\"%s\",\"car\":%s,\"owed\":%s,\"held\":%u,\"released\":%u,\"own\":%s,\"copy\":%s}",i?",":"",r.leaf,r.parent,r.name,
            r.car?"true":"false",ways[i].owed?"true":"false",ways[i].held,ways[i].released,InWay(r,ids.local)?"true":"false",InWay(r,ids.copy)?"true":"false");w+=b;}
     out.insert(1,w+"]},");}
    for(unsigned d=0;d<unsigned(Decision::Count);++d){
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":%u",d?",":"",DecisionName(Decision(d)),byDecision[d]);out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"}},\"fires\":{\"total\":%u,\"byRole\":%s,\"replay\":%u,\"unmatched\":%u,\"unresolved\":%u,\"notFired\":%u,"
        "\"pending\":%u,\"pendingOverflow\":%u,\"relaySkippedNotFired\":%u},\"volumes\":[",
        firesTotal,roles(firesByRole).c_str(),firesReplay,firesUnmatched,firesUnresolved,notFired,pendingCount,pendingOverflow,relaySkipped);
    out+=row;
    for(unsigned i=0;i<volumeCount;++i){const auto& v=volumes[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"name\":\"%s\",\"class\":\"%s\",\"kind\":\"%s\",\"paired\":%s,"
            "\"enter\":%s,\"exit\":%s,\"firedEnter\":%s,\"firedExit\":%s,\"use\":%s,\"firedReplay\":%u,\"notFired\":%u,"
            "\"dropped\":%u,\"relayed\":%u,\"replayed\":%u,\"occupancy\":%u,\"relayedEnter\":%u,\"replayedEnter\":%u,\"firedReplayEnter\":%u}",
            i?",":"",v.leaf,v.parent,v.row?v.row->name:"",v.row?ClassName(v.row->cls):"unknown",v.row?KindName(v.row->kind):"?",
            v.row&&v.row->paired?"true":"false",roles(v.events[0]).c_str(),roles(v.events[1]).c_str(),roles(v.fired[0]).c_str(),
            roles(v.fired[1]).c_str(),roles(v.use).c_str(),v.firedReplay,v.notFired,v.dropped,v.relayed,v.replayed,v.occupancy,v.relayedEnter,v.replayedEnter,v.firedReplayEnter);
        out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"volumeOverflow\":%u,\"filters\":[",volumeOverflow);out+=row;
    for(unsigned i=0;i<filterCount;++i){const auto& f=filters[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"firedEnter\":%s,\"firedExit\":%s}",
            i?",":"",f.leaf,f.parent,roles(f.fired[0]).c_str(),roles(f.fired[1]).c_str());out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"recentTotal\":%u,\"recent\":[",recentTotal);out+=row;
    const unsigned count=recentTotal<std::size(recent)?recentTotal:unsigned(std::size(recent));
    for(unsigned i=0;i<count;++i){const auto& r=recent[(recentTotal-count+i)%std::size(recent)];
        Name(name,sizeof(name),r.leaf,r.parent);
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"ageMs\":%u,\"pair\":\"%08X:%08X\",\"name\":\"%s\",\"class\":\"%s\",\"kind\":\"%s\",\"role\":\"%s\","
            "\"decision\":\"%s\",\"fired\":%s,\"fireRole\":\"%s\"}",
            i?",":"",now-r.tick,r.leaf,r.parent,name,r.known?ClassName(r.cls):"unknown",r.enter?"enter":"exit",RoleName(r.role),
            DecisionName(r.decision),r.fired?"true":"false",r.fired?RoleName(r.fireRole):"");
        out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"relay\":{\"role\":\"%s\",\"stream\":\"%016llX\",\"queued\":%u,\"caughtUp\":%u,\"consumed\":%u,\"lost\":%u,\"sent\":%u,\"sendFailed\":%u,\"overflow\":%u,"
        "\"received\":%u,\"rejected\":%u,\"duplicate\":%u,\"gap\":%u,\"newStream\":%u,\"queueFull\":%u,\"accepted\":%u,\"inQueue\":%u,\"applied\":%u,"
        "\"applyRefused\":%u,\"waitingCopy\":%u,\"ownFallback\":%u,\"standIns\":%u,\"lastApplyMs\":%u,\"maxApplyMs\":%u,\"hostGeneration\":%u,\"lastRefusal\":\"%s\"},",
        relay.role,static_cast<unsigned long long>(relay.stream),relay.queued,caughtUp,consumed,fired.lost,relay.sent,relay.sendFailed,relay.overflow,relay.received,relay.rejected,
        relay.duplicate,relay.gap,relay.newStream,relay.queueFull,relay.accepted,relay.inCount,relay.applied,relay.applyRefused,relay.waitingCopy,
        relay.ownFallback,relay.standIns,relay.lastApplyMs,relay.maxApplyMs,relay.hostGeneration,relay.lastRefusal);
    out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,"\"exitWaits\":{\"on\":%s,\"held\":%u,\"lastMs\":%u,\"longestMs\":%u,\"limits\":%u,\"lastEnd\":\"%s\",\"forced\":%u,\"forcedDropped\":%u}}",
        Config::Get().exitWaitsForScene?"true":"false",exitHold.held,exitHold.heldMs,exitHold.longestMs,exitHold.limits,exitHold.lastEnd,forcedExit.sent,forcedExit.dropped);
    out+=row;
    return out;
}
}  // namespace aimp
