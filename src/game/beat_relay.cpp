#include "game/beat_relay.h"
#include "game/device_log.h"
#include "game/device_stages.h"
#include "game/full_player_traversal.h"
#include "game/lift_rides.h"
#include "game/scene_relay.h"
#include "game/together.h"
#include "game/own_interaction.h"
#include "game/npc_position_native.h"
#include "game/beat_policy.h"
#include "game/second_turn.h"
#include "game/death_clock.h"
#include "game/spectate.h"
#include "game/full_player_equipment.h"
#include "game/restored_scripts.h"
#include "game/level_scripts.h"
#include "game/friend_acts.h"
#include "game/trigger_policy.h"
#include "game/entity_path.h"
#include "game/character_spawn.h"
#include "net/transport.h"
#include "net/session_timeouts.h"
#include "net/arrival_cover.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

namespace aimp { namespace {
namespace bp=beat_policy;
namespace bc=beat_catalog;
namespace bw=beat_wire;
using bp::Side;using bp::Decision;
uintptr_t base=0;bool attempted=false,cameraHook=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
uintptr_t Base(){if(!base)base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));return base;}

// CATHODE (RVAs, AI.exe dde66521...): resolve a script pair (5236A0), owned callback factory (526FF0), handle/trigger
// release, manager and its recursive lock; an entity's interface is its vtable +70, its output slot the interface's +394.
constexpr uint32_t kResolve=0x5236A0,kCallback=0x526FF0,kAssignHandle=0x673C0,kAssignTrigger=0xAA130,kManager=0x134EF40,kCritical=0x134EF48;
constexpr uint32_t kOutput=0x4BE0D0,kCompositeOutput=0x565920,kInterfaceSlot=0x70,kOutputSlot=0x394;
constexpr unsigned kMethodKind=0x4000000;          // a script method call, as scene_relay.cpp and tool_native.cpp make
// StealCamera: interface vtable DC2090 at entity+14 (entity DC2428), start +28C.
constexpr uint32_t kStealVt=0xDC2428,kStealIface=0xDC2090,kStealOffset=0x14,kStealStartSlot=0x28C,kStealStart=0x1C620;

constexpr uint32_t kResendMs=2000;        // an unacknowledged beat, request or Hello is sent again after this
constexpr uint32_t kCutMs=15000;          // a relayed beat's StealCamera starts within this (its links have no delay)
constexpr unsigned kWindow=16;            // beats per peer and tick
using JournalT=bp::Journal<256>;

std::atomic<uint8_t> sideNow{0};
std::atomic<uint32_t> hostActs{0};                  // client: what the host's Hello said of friend_acts.h
std::atomic<bool> diceHeld{false};std::atomic<uint32_t> diceDropped{0};
// This thread fires a decided beat (or a device's close pin): that output of that entity, not one it reaches.
struct Token {uintptr_t entity=0;uint32_t key=0;};
thread_local Token token;

// Everything below under the lock, for the current load of this process.
uint32_t generation=0;const bc::Table* table=nullptr;
struct RowState {uint32_t native=0,before=0,relayed=0,applied=0,consumed=0,dropped=0,requests=0,spentDrops=0,closes=0,repeats=0,lastMs=0;bool spent=false,here=false;bp::Repeats run;uint32_t exitAt=0;uint32_t shownAt=0;};      // shownAt: a moment of the partner's, played here
RowState rows[bc::Capacity];uint32_t probes[bc::ProbeCapacity]{};
uint32_t exitAt=0;bool exitSigns[bc::ExitCapacity]{};struct {uint32_t told=0,begun=0,rest=0,freed=0;} exitStats;bool ownUseEnds=false;     // the last press of any exit; exits.py
unsigned turnsGiven[std::size(second_turn::Turns)]{};second_turn::Owed turnsOwed[std::size(second_turn::Turns)];   // host: second_turn.h, this load
JournalT journal;uint32_t imageMark=0;bool imageTaken=false;
struct Recent {uint32_t tick=0;uint16_t row=0;uint8_t decision=0,actor=2;uint32_t subject=0;};
Recent recent[32];unsigned recentTotal=0;
// A scene the partner set off that waits for this machine's player (game/together.h).
struct Scene {bool live=false;unsigned row=0;bw::Actor actor=bw::Actor::None;uint32_t subject[2]{};} scene;
// What a level shows once (beat_catalog.h Moment), and the rooms one of them shuts: whether both players are in it now (frame pass).
struct {uint32_t own=0,partner=0,had=0,tooFar=0,late=0,leftOpen=0,spared=0,seen=0,seenAt=0;} moments;bool roomShut[4]{};
unsigned clockGiven[death_clock::kClocks]{},clockOvers=0;std::atomic<uint32_t> clockSaid{0};      // death_clock.h: how often it began again in this load, game overs it made, when this player was told
struct Cut {uint32_t leaf=0,parent=0,until=0;};
bp::Stuck walks[bc::WalkCapacity];uint32_t walksEnded=0;
struct Arrival {bool due=false;unsigned walk=0;uint32_t subject[2]{};} arrival;          // host: fired in the frame pass
Cut cuts[4];uint32_t cutsTaken=0;
// Steps of the partner's beats that would take this machine's own player (beat_policy.h Holds, [net] beat_own_player).
bp::Holds<32> holds;std::atomic<bool> holding{false};
struct DropOnce {uint32_t leaf=0,parent=0,key=0,until=0;} dropOnce;std::atomic<bool> dropping{false};   // under the lock; BeatRelayDropOnce
struct {uint32_t armed=0,dropped=0,kept=0,steps=0,failed=0,leaf=0,parent=0,key=0;} held;

Side side=Side::Off;uint64_t authority=0;bool wasClient=false;
uint64_t stream=0;                        // host: beats; client: requests
bp::Cursor peers[4];unsigned peerCount=0;uint32_t helloAt=0;
bp::Receiver receiver;uint64_t helloStream=0;bool hostDecides=false,ackDue=false;
struct In {bw::Message m;uint32_t at=0;};
In inbox[64];unsigned inCount=0;
struct Request {bw::Message m;uint32_t at=0,sentAt=0;};
Request requests[8];unsigned requestCount=0;uint32_t requestId=0;     // client
struct Asked {bw::Message m;uint64_t peer=0;uint32_t at=0;};
Asked asked[8];unsigned askedCount=0;bp::Answers answers;              // host
struct Out {bw::Message m;uint64_t peer=0;};
Out outbox[16];unsigned outCount=0;
// raw: an output of any entity, not only a beat; pin: `key` is an input pin of leaf:parent (twin-pin).
struct Lever {uint32_t leaf=0,key=0;bool armed=false;uint32_t parent=0;bool raw=false,pin=false;} lever;const char* leverReason="idle";uint32_t leverSerial=0;
// twin-flags: the state digit of every prompt of the level (device_catalog.h's order; x: not there), and the state word of one entity.
struct Flags {bool all=false,one=false;uint32_t leaf=0,parent=0,word=0,serial=0;bool found=false;std::string prompts;} flags;
struct Stats {
    uint32_t outputs=0,sent=0,sendFailed=0,resends=0,overflow=0,received=0,rejected=0,duplicate=0,early=0,accepted=0,applied=0,applyFailed=0,
             requestsSent=0,requestsRefused=0,requestsExpired=0,requestsReceived=0,requestsApplied=0,verdicts=0,lastApplyMs=0,maxApplyMs=0,hellos=0,spentTold=0,spentHeard=0,restoredDrops=0;
    const char* lastRefusal="none";
} stats;

struct EntityPair {uintptr_t entity=0;uint32_t id=0,generation=0,pair[2]{};bool ok=false;};
EntityPair entityCache[64];unsigned entityNext=0;
bool PairOf(uintptr_t entity,uint32_t pair[2]){
    const auto id=Word(entity+0xC);if(!id)return false;
    const auto load=CharacterSpawnGeneration();
    for(const auto& c:entityCache)if(c.entity==entity&&c.id==id&&c.generation==load){pair[0]=c.pair[0];pair[1]=c.pair[1];return c.ok;}
    entity_path::Path path;const bool ok=entity_path::Capture(entity,Read,path)&&trigger_policy::PathPair(path.ids.data(),path.count,pair);
    auto& c=entityCache[entityNext++%std::size(entityCache)];c.entity=entity;c.id=id;c.generation=load;c.ok=ok;c.pair[0]=ok?pair[0]:0;c.pair[1]=ok?pair[1]:0;
    return ok;
}
// The NPC a callback is about: the root subject of the TriggerInfo chain (5263A0: +8, then each parent +0C), when it is a
// character (4B4760: entity +E4 body, +E8 its id) with a script pair of its own (body +54/+58, the same on both machines).
void SubjectOf(uintptr_t message,uint32_t pair[2]){
    pair[0]=pair[1]=0;
    const auto info=message?Word(message):0;if(!info)return;
    uint32_t subject=Word(info+8);uintptr_t parent=Word(info+0xC);
    for(unsigned guard=0;parent&&guard<16;++guard){subject=Word(parent+8);parent=Word(parent+0xC);}
    const auto entity=subject?Word(subject+0xC):0u;if(!entity)return;
    const auto body=Word(entity+0xE4);
    if(!body||Word(body)!=base+0xEF5D80||Word(body+0x50)!=Word(entity+0xE8))return;
    const auto leaf=Word(body+0x54),own=Word(body+0x58);
    if(leaf&&own){pair[0]=leaf;pair[1]=own;}
}

// Lock held. A new load of this process starts every count again; the journal's sequence goes on.
void NewLoad(){
    const auto load=CharacterSpawnGeneration();const auto* t=&level_scripts::Beats();
    if(load==generation&&t==table)return;
    generation=load;table=t;
    for(auto& r:rows)r={};for(auto& p:probes)p=0;for(auto& c:cuts)c={};for(auto& w:walks)w={};arrival={};holds={};holding=false;dropOnce={};dropping=false;exitAt=0;ownUseEnds=false;for(auto& s:exitSigns)s=false;for(auto& t:turnsGiven)t=0;for(auto& t:turnsOwed)t={};
    journal.Forget();imageMark=0;imageTaken=false;recentTotal=0;
    scene={};for(auto& g:clockGiven)g=0;clockSaid=0;TogetherNewLoad();for(auto& s:roomShut)s=false;
    inCount=askedCount=requestCount=0;receiver={};answers={};peerCount=0;   // every friend is admitted to this load anew
}
void Note(unsigned row,Decision d,bw::Actor actor,uint32_t subject){
    auto& r=recent[recentTotal++%std::size(recent)];r.tick=GetTickCount();r.row=uint16_t(row);r.decision=uint8_t(d);r.actor=uint8_t(actor);r.subject=subject;
    rows[row].lastMs=r.tick;
}
// The device of `row` was used (or opened again): every output of it.
void Spend(const bc::Row& row,bool spent){
    if(!row.once)return;
    for(unsigned i=0;i<table->count;++i){const auto& r=table->rows[i];
        if(spent?bp::SpendsWith(row,r):r.leaf==row.leaf&&r.parent==row.parent){rows[i].spent=spent;if(!spent)rows[i].here=false;}}
}
// The host did not take this machine's use of a device: it may be used again (it was marked used when the request left).
void Refused(const bw::Message& m){if(table)if(const auto* row=bp::Find(*table,m.leaf,m.key,m.parent)){Spend(*row,false);rows[row-table->rows].exitAt=0;
}}
void Record(const bc::Row& row,bw::Actor actor,const uint32_t subject[2]){
    bp::Entry e;e.leaf=row.leaf;e.parent=row.parent;e.key=row.key;e.subjectLeaf=subject[0];e.subjectParent=subject[1];e.actor=actor;e.ms=GetTickCount();
    journal.Add(e);
}
void ArmCuts(const bc::Row& row){
    const auto until=GetTickCount()+kCutMs;
    for(unsigned i=0;i<row.cutCount;++i){const auto& c=table->cuts[row.cutFirst+i];
        Cut* slot=&cuts[0];for(auto& s:cuts)if((s.leaf==c.leaf&&s.parent==c.parent)||!s.until){slot=&s;break;}
        *slot={c.leaf,c.parent,until?until:1};}
}

// Lock held: who caused a beat, for what it would do to this machine's player.
void SetHolds(uint16_t first,uint16_t count,bp::Doer doer){
    if(!table||!count||!Config::Get().beatOwnPlayer)return;
    holds.Set(table->holds,first,count,doer,GetTickCount());holding.store(holds.live!=0,std::memory_order_release);
    if(doer==bp::Doer::Partner)++held.armed;
}

// Fires `key` on the entity of a script pair through its own interface's output slot (frame pass, CATHODE lock held).
using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
using Callback=uintptr_t*(__thiscall*)(void*,uintptr_t*,uintptr_t*,uint32_t,uint32_t,const void*);
using Assign=void*(__thiscall*)(void*,const void*);
using Interface=uintptr_t(__thiscall*)(uintptr_t);
using Output=void(__thiscall*)(uintptr_t,uintptr_t*,const uint32_t*,uintptr_t*,double,uint32_t);
const char* Fire(void* manager,uint32_t leaf,uint32_t parent,uint32_t key,uint32_t subjectLeaf,uint32_t subjectParent,bool decided){
    const uint32_t pair[2]={leaf,parent},who[2]={subjectLeaf,subjectParent};const uintptr_t empty=0;
    uintptr_t handle=0,subject=0,message=0;
    auto release=[&]{if(message)reinterpret_cast<Assign>(base+kAssignTrigger)(&message,&empty);
        if(subject)reinterpret_cast<Assign>(base+kAssignHandle)(&subject,&empty);if(handle)reinterpret_cast<Assign>(base+kAssignHandle)(&handle,&empty);};
    reinterpret_cast<Resolve>(base+kResolve)(manager,&handle,pair);
    const auto entity=handle?Word(handle+0xC):0;
    if(!entity||Word(entity+0xC)!=leaf){release();return "beat_unresolved";}
    const auto getter=Word(Word(entity)+kInterfaceSlot);
    const auto iface=getter>base?reinterpret_cast<Interface>(getter)(entity):0;
    const auto output=iface?Word(Word(iface)+kOutputSlot):0;
    if(output!=base+kOutput&&output!=base+kCompositeOutput){release();return "beat_output_slot_differs";}
    if(subjectLeaf)reinterpret_cast<Resolve>(base+kResolve)(manager,&subject,who);
    const bool character=subject&&Word(subject+0xC);
    reinterpret_cast<Callback>(base+kCallback)(manager,&message,character?&subject:&handle,kMethodKind,0,nullptr);
    if(!message){release();return "beat_callback_refused";}
    const auto outer=token;token=decided?Token{entity,key}:Token{};
    reinterpret_cast<Output>(output)(iface,&handle,&key,&message,0.0,0);
    token=outer;
    release();return nullptr;
}
} // namespace
// A story pickup the other player made: its script's steps here, queued as the links of the level queue theirs: 4BE0D0 hands
// 5271C0 (manager, source handle, source key, link, message, delay, flags) each link of an output, {+0 target pin, +4 delay,
// +8 target handle}; 5265C0 copies it into the trigger and takes its own reference on the target; the message's goes with it.
// (530640 posts events: it sends the pin "event" with the kind as flags, and no LogicDelay ever starts from that.)
using LinkFn=void(__thiscall*)(void*,const uintptr_t*,const uint32_t*,const void*,uintptr_t,double,uint32_t);
constexpr uint32_t kLinkCall=0x5271C0;
bool linkReady=false;
namespace {
struct Link {uint32_t pin;float delay;uintptr_t target;uint32_t next;};
static_assert(sizeof(Link)==16);
const char* RunStep(void* manager,const bc::Step& step){
    if(step.fires)return Fire(manager,step.leaf,step.parent,step.method,0,0,true);      // an output of the entity: decided, never asked for again
    const uint32_t pair[2]={step.leaf,step.parent};const uintptr_t empty=0;uintptr_t handle=0,message=0;const char* refusal=nullptr;
    reinterpret_cast<Resolve>(base+kResolve)(manager,&handle,pair);
    const auto entity=handle?Word(handle+0xC):0;
    if(!entity||Word(entity+0xC)!=step.leaf)refusal="step_unresolved";
    else{
        reinterpret_cast<Callback>(base+kCallback)(manager,&message,&handle,kMethodKind,0,nullptr);
        if(!message)refusal="step_callback_refused";
        else{const Link link{step.method,0.f,handle,0};
            reinterpret_cast<LinkFn>(base+kLinkCall)(manager,&handle,&step.method,&link,message,0.0,0);}}
    if(handle)reinterpret_cast<Assign>(base+kAssignHandle)(&handle,&empty);
    return refusal;
}
unsigned RunSteps(void* manager,const bc::Row& row){
    unsigned run=0;const char* refusal=linkReady?nullptr:"link_call_unknown";
    for(unsigned i=0;linkReady&&i<row.stepCount;++i){const auto& step=table->steps[row.stepFirst+i];
        if((step.method==device_stages::kPinStart||step.method==device_stages::kPinPlay)&&FullPlayerTraversalOpenedHere(step.leaf,step.parent)){++run;continue;}   // it moved with the partner's animation
        if(FullPlayerTraversalStepLater(step.leaf,step.parent,step.method)){++run;continue;}
        if(const char* why=RunStep(manager,step))refusal=why;else ++run;}
    AIMP_INFO("beat relay: the friend's %s: %u of %u story steps run here%s%s",row.name,run,unsigned(row.stepCount),refusal?", last refusal ":"",refusal?refusal:"");
    return run;
}}
const char* BeatRelayCallPin(void* manager,uint32_t leaf,uint32_t parent,uint32_t pin){
    if(!base||!manager||!linkReady)return "link_call_unknown";
    return RunStep(manager,bc::Step{leaf,parent,pin});
}
const char* BeatRelayFireOutput(void* manager,uint32_t leaf,uint32_t parent,uint32_t key){
    if(!base||!manager)return "beat_relay_not_installed";
    return Fire(manager,leaf,parent,key,0,0,true);
}
namespace {
// A decided beat on this machine (client: relayed by the host; host: asked by the friend). Lock not held.
// taken: this machine's player is brought into the partner's scene, so nothing of it is left out.
const char* Apply(void* manager,unsigned index,bw::Actor actor,uint32_t subjectLeaf,uint32_t subjectParent,bool taken=false){
    const auto row=table->rows[index];bool own;
    {Lock l;own=taken||bp::OwnDoing(side,actor);if(!own)ArmCuts(row);
     // A step can only run instead of a dropped output with the script link call; without it the beat does what it did.
     if(actor!=bw::Actor::None&&linkReady)SetHolds(row.holdFirst,row.holdCount,own?bp::Doer::Own:bp::Doer::Partner);}
    bool here;{Lock l;here=bp::AlreadyHere(row,own,rows[index].here);}
    if(row.cls==bc::Class::Exit){                                    // the hand on the panel is the copy's, and what it says is muted
        if(!RunSteps(manager,row))return "exit_steps_refused";
        Lock l;++rows[index].applied;rows[index].exitAt=exitAt=GetTickCount()|1;return nullptr;}
    if(row.cls!=bc::Class::Taken)if(const char* refusal=Fire(manager,row.leaf,row.parent,row.key,subjectLeaf,subjectParent,true))return refusal;
    {Lock l;Spend(row,true);}                                         // before the steps: a control gives its output again (dropped)
    if(const auto* scene=bp::TogetherOf(*table,index))TogetherRideBegins(*scene);
    if(!own&&!here&&row.stepCount)RunSteps(manager,row);              // its own player's ran natively
    if(!own&&row.close&&!Fire(manager,row.leaf,row.parent,row.close,0,0,true)){Lock l;++rows[index].closes;}
    Lock l;++rows[index].applied;
    return nullptr;
}

// Lock not held. The scene that waited runs here now.
void RunScene(void* manager,bool taken){
    Scene s;{Lock l;s=scene;scene={};}
    if(!s.live||!table||s.row>=table->count)return;
    const char* refusal=Apply(manager,s.row,s.actor,s.subject[0],s.subject[1],taken);
    AIMP_INFO("beat relay: %s runs here %s: %s",table->rows[s.row].name,taken?"for both players":"without this player",refusal?refusal:"fired");
}
// Where this machine's player stands.
bool OwnPlace(float (&at)[3]){const uintptr_t body=npc_position_native::NativePlayer(base,Read);return body&&Copy(body+0x70,at,12);}
bool GroupOn(const bc::Table& t,unsigned index){
    const auto* m=bp::MomentOf(t,index);
    return friend_acts::On(BeatRelayFriendActs(),m&&!m->story?friend_acts::Moments:friend_acts::OfBeat(t.rows[index].leaf,t.rows[index].key));}
// The partner walked into what the level shows once: it is played here now, unless this player had it already or is too far off to see it (then its own
// box still stands for it).
const char* PlayMoment(void* manager,unsigned index,const bc::Moment& m,bw::Actor actor,uint32_t subjectLeaf,uint32_t subjectParent,bool old){
    float at[3]{};const bool known=OwnPlace(at);bp::Play play;const auto& row=table->rows[index];
    {Lock l;auto& r=rows[index];play=bp::PlayMoment(m,bp::OwnDoing(side,actor)||r.native||r.shownAt,old,known?at:nullptr);
     if(play!=bp::Play::Run){++r.applied;++(play==bp::Play::Far?moments.tooFar:moments.had);}}
    if(play!=bp::Play::Run){AIMP_INFO("moment: %s: the partner's is not played here (%s)",row.name,play==bp::Play::Far?"too far off; this player's own box stays":"it has been here");return nullptr;}
    if(const char* refusal=Apply(manager,index,actor,subjectLeaf,subjectParent))return refusal;
    {Lock l;rows[index].shownAt=GetTickCount()|1;++moments.partner;}
    AIMP_INFO("moment: %s begins here, the partner walked in",row.name);return nullptr;
}
// Host, frame pass. The walker's own scene tells what comes later (the burning android, the objective, its end). A walker whose game is gone in the middle of
// it tells nothing: then the host runs those steps itself. And whether both players are in a room that a moment shuts.
void MomentsStep(void* manager){
    if(!table||!table->momentCount)return;
    const auto now=GetTickCount();
    for(unsigned i=0;i<table->momentCount;++i){const auto& m=table->moments[i];if(!m.story)continue;
        bool recent;{Lock l;const auto& r=rows[m.row];recent=(r.native||r.shownAt);}
        if(!recent)continue;
        for(unsigned k=0;k<std::size(m.told);++k){if(m.told[k]==0xFFFF)continue;
            {Lock l;if(side==Side::Client||(side==Side::Off&&wasClient)||rows[m.row].native||rows[m.told[k]].spent||!bp::ToldLate(rows[m.row].shownAt,now,m.toldMs[k]))continue;}
            const char* refusal=Apply(manager,m.told[k],bw::Actor::Client,0,0);const uint32_t none[2]{};
            {Lock l;Spend(table->rows[m.told[k]],true);++moments.late;if(!refusal)Record(table->rows[m.told[k]],bw::Actor::Client,none);}
            AIMP_WARN("moment: the partner's game never said %s; its steps run here: %s",table->rows[m.told[k]].name,refusal?refusal:"done");}}
    for(unsigned i=0;i<table->shutCount&&i<std::size(roomShut);++i){
        {Lock l;if(side==Side::Off){roomShut[i]=true;continue;}}
        float own[3]{},mate[3]{};FullPlayerNativeContext c;const bool here=OwnPlace(own),there=FullPlayerCopyContext(c,false)&&c.body&&Copy(c.body+0x70,mate,12);
        const bool shut=bp::ShutsNow(table->shuts[i],here?own:nullptr,there?mate:nullptr);Lock l;roomShut[i]=shut;}
}
// The output that shuts such a room: dropped while one of the two is not in it. And the log line of the blast itself, for the two PCs' logs side by side.
bool MomentOutput(const bc::Table& t,uintptr_t entity,uint32_t leaf,uint32_t key){
    uint32_t pair[2]{};
    for(unsigned i=0;i<t.momentCount;++i){const auto& m=t.moments[i];if(m.seenLeaf!=leaf||m.seenKey!=key||!leaf)continue;
        bool own;{Lock l;NewLoad();if(!PairOf(entity,pair)||pair[1]!=m.seenParent)continue;own=rows[m.row].native!=0;++moments.seen;moments.seenAt=GetTickCount();}
        AIMP_INFO("moment: %s: the blast is seen here now (%s player walked in)",t.rows[m.row].name,own?"this":"the other");}
    for(unsigned i=0;i<t.loudCount;++i){const auto& s=t.louds[i];if(s.leaf!=leaf||s.key!=key)continue;
        {Lock l;NewLoad();if(!PairOf(entity,pair)||pair[1]!=s.parent||rows[s.row].native||!rows[s.row].shownAt)continue;}
        float at[3]{};if(!linkReady||!bp::Spared(s,true,OwnPlace(at)?at:nullptr))continue;
        auto* manager=reinterpret_cast<void*>(Word(base+kManager));unsigned run=0;for(unsigned k=0;k<s.stepCount;++k)run+=!RunStep(manager,t.steps[s.stepFirst+k]);
        {Lock l;++moments.spared;}
        AIMP_INFO("moment: %s: this player is not in that room and is spared what fills the picture and the ears; %u of %u other steps run",t.rows[s.row].name,run,unsigned(s.stepCount));return false;}       // each output once
    for(unsigned i=0;i<t.shutCount&&i<std::size(roomShut);++i){const auto& s=t.shuts[i];if(s.leaf!=leaf||s.key!=key)continue;
        {Lock l;NewLoad();if(!PairOf(entity,pair)||pair[1]!=s.parent||side==Side::Off||roomShut[i])continue;++moments.leftOpen;}
        if(!GroupOn(t,s.row))continue;
        AIMP_INFO("moment: %s would shut its room now; it stays open, one of the two players is not in it",t.rows[s.row].name);return false;}
    return true;
}
// A decided beat: at once, or when this machine's player has been brought to it.
// old: it was set off before this player came: a friend who joined hears of it now (twin tow_lift_late_friend: carried back).
const char* Decided(void* manager,unsigned index,bw::Actor actor,uint32_t subjectLeaf,uint32_t subjectParent,bool old=false){
    if(const auto* m=bp::MomentOf(*table,index))return PlayMoment(manager,index,*m,actor,subjectLeaf,subjectParent,old);
    // Both walked in within the link's delay: each plays its own scene, and what the partner's says later would take this player out of its own.
    if(const auto* m=bp::ToldOf(*table,index)){bool own;{Lock l;own=rows[m->row].native!=0;if(own)++rows[index].applied;}if(own)return nullptr;}
    const auto* together=bp::TogetherOf(*table,index);if(!together)return Apply(manager,index,actor,subjectLeaf,subjectParent);
    {Lock l;if(bp::OwnDoing(side,actor)||rows[index].here){++rows[index].applied;return nullptr;}      // it began here with the player's own step
     Spend(table->rows[index],true);}                                 // being set down there is no second start of it
    if(!bp::BringsAlong(*together,bp::TogetherIn(Config::Get().sceneTogether.c_str(),table->level),Config::Get().debugSceneBodyRule))return Apply(manager,index,actor,subjectLeaf,subjectParent);
    RunScene(manager,false);                                          // an earlier one that still waits: its player goes to this one
    {Lock l;scene={true,index,actor,{subjectLeaf,subjectParent}};}
    if(old){
        AIMP_INFO("beat relay: %s is from before this player came; it is not played for it again",table->rows[index].name);
        if(TogetherMissed(*together))RunScene(manager,false);                // else as soon as it is out of its way (TogetherStep)
        return nullptr;}
    AIMP_INFO("beat relay: %s is the partner's; this player is brought along",table->rows[index].name);
    TogetherBegin(*together);return nullptr;
}

// This machine's player is in a device, a terminal or a minigame itself: a scripted action, or an interaction that holds its controls.
bool InUse(uint32_t parent){
    const uintptr_t body=npc_position_native::NativePlayer(base,Read);if(!body)return false;
    const auto mode=Word(body+0x2CF0);if(mode==5||mode==9||Word(Word(body+0x36C))==base+0xEADB58)return true;
    for(unsigned i=0;i<2;++i)if(const auto request=Word(body+0x3570+4*i))if(Word(request+0x38)==parent||Word(request+0x40)==parent)return true;   // world_animation.h Requests
    return false;
}
// An output the partner's beat may not run here (holds.py). True: dropped, its steps run instead. In the thread that fires it, where its
// own links would be queued.
bool Hold(uintptr_t entity,uint32_t leaf,uint32_t key){
    uint32_t pair[2]{};const bc::Hold* row=nullptr;bool use=false;
    {
        Lock l;NewLoad();if(!table||!holds.Candidate(leaf,key)||!PairOf(entity,pair))return false;
        // The own player's own firing of an output that is a beat itself is never the partner's.
        if(!(token.entity==entity&&token.key==key)&&bp::Find(*table,leaf,key,pair[1]))return false;
        use=InUse(pair[1]);row=holds.Take(leaf,pair[1],key,use,GetTickCount());
        holding.store(holds.live!=0,std::memory_order_release);
        if(!row){held.kept+=use;return false;}
        ++held.dropped;held.leaf=leaf;held.parent=pair[1];held.key=key;
    }
    SceneRelayOutput(entity,key);                                      // a scene that ends has ended, whoever is told
    auto* manager=reinterpret_cast<void*>(Word(base+kManager));unsigned run=0;const char* refusal=nullptr;
    for(unsigned i=0;i<row->stepCount;++i){if(const char* why=RunStep(manager,table->steps[row->stepFirst+i]))refusal=why;else ++run;}
    {Lock l;held.steps+=run;held.failed+=row->stepCount-run;}
    AIMP_INFO("beat relay: %08X:%08X.%08X is the partner's: this player is left alone, %u of %u steps behind it run%s%s",leaf,pair[1],key,run,unsigned(row->stepCount),refusal?", last refusal ":"",refusal?refusal:"");
    return true;
}

using StartFn=bool(__thiscall*)(void*,void*,void*);
StartFn stealOriginal=nullptr;
// StealCamera start: success without the view for a beat the other player caused; its `started` output follows as ever.
bool __fastcall StealStart(void* self,void*,void* handle,void* message){
    const auto entity=reinterpret_cast<uintptr_t>(self)-kStealOffset;uint32_t pair[2]{};bool armed=false;
    {Lock l;for(const auto& c:cuts)armed|=c.until&&c.leaf==Word(entity+0xC);
     if(armed&&Word(entity)==base+kStealVt&&PairOf(entity,pair)){const auto now=GetTickCount();
        for(auto& c:cuts)if(c.until&&c.leaf==pair[0]&&c.parent==pair[1]){
            const bool live=int32_t(c.until-now)>0;c={};
            if(live){++cutsTaken;return true;}}}}
    return stealOriginal(self,handle,message);
}

int IndexOf(const bc::Row* row){return row&&table&&row>=table->rows&&row<table->rows+table->count?int(row-table->rows):-1;}
bw::Message Make(bw::Kind kind,uint64_t from){bw::Message m;m.kind=kind;m.stream=from;m.generation=CharacterSpawnGeneration();m.ms=GetTickCount();return m;}
void Queue(const bw::Message& m,uint64_t peer){if(outCount>=std::size(outbox)){++stats.overflow;return;}outbox[outCount++]={m,peer};}
void NewStream(){LARGE_INTEGER c{};QueryPerformanceCounter(&c);stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
}  // namespace

void BeatRelayInstall(){
    if(attempted)return;attempted=true;Base();
    // 83 EC 40 56 57 8B 7C 24 4C 8B 07 8B F1: sub esp,40; push esi; push edi; mov edi,[esp+4C]; mov eax,[edi]; mov esi,ecx.
    static const uint8_t prologue[]={0x83,0xEC,0x40,0x56,0x57,0x8B,0x7C,0x24,0x4C,0x8B,0x07,0x8B,0xF1};
    uint8_t bytes[sizeof(prologue)]{};
    const bool ok=Copy(base+kStealStart,bytes,sizeof(bytes))&&!std::memcmp(bytes,prologue,sizeof(prologue))&&Word(base+kStealIface+kStealStartSlot)==base+kStealStart;
    if(ok)cameraHook=HookFunction(reinterpret_cast<void*>(base+kStealStart),reinterpret_cast<void*>(&StealStart),reinterpret_cast<void**>(&stealOriginal));
    // push ebp; mov ebp,esp; push -1; push <seh>; ... fld qword [edi+90] at +27: the link call above.
    uint8_t link[8]{},body[6]{};static const uint8_t head[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68},clock[]={0xDD,0x87,0x90,0x00,0x00,0x00};
    linkReady=Copy(base+kLinkCall,link,sizeof(link))&&!std::memcmp(link,head,sizeof(head))&&Copy(base+kLinkCall+0x27,body,sizeof(body))&&!std::memcmp(body,clock,sizeof(clock));
    if(!linkReady)AIMP_WARN("beat relay: the script link call is not the retail code; story pickups stay with the player who takes them");
    AIMP_INFO("beat relay: StealCamera start hook installed=%d; catalog %u beat tables; relay=%d",cameraHook,bc::TableCount,Config::Get().beatRelay);
}

void BeatRelayHoldDice(bool hold){
    if(diceHeld.exchange(hold)==hold)return;
    if(hold)AIMP_INFO("beat relay: this game's own dice are held until the host's results come");
    else AIMP_INFO("beat relay: the dice are not held any more (%u rolls of this game's own dropped)",diceDropped.exchange(0));
}
bool BeatRelayHostDecides(){return Side(sideNow.load(std::memory_order_acquire))==Side::Client;}
uint32_t BeatRelayFriendActs(){return friend_acts::Counts(Config::Get().friendActs,BeatRelayHostDecides(),hostActs.load(std::memory_order_relaxed));}

void DeviceLogUse(uintptr_t entity){
    static device_log::Gate gate;
    if(!entity||!Base()||Side(sideNow.load(std::memory_order_acquire))==Side::Off)return;
    const auto* table=device_log::Select(level_scripts::Beats().level);if(!table)return;
    uint32_t pair[2]{};const char* reason;
    {Lock l;NewLoad();if(!PairOf(entity,pair))return;
     reason=device_log::Reason(*table,pair[0],pair[1]);
     if(!reason||!gate.Pass(pair[0],pair[1],GetTickCount()))return;}
    AIMP_INFO("device: used %08X:%08X in %s, which stays on this machine: %s",pair[0],pair[1],table->level,reason);
}

// Host: a walk of beat_catalog Walk failed or arrived (beat_policy.h Stuck). False: its own retry is not wanted any more.
static bool WalkOutput(const bc::Table& t,uintptr_t entity,uint32_t leaf,uint32_t key,uintptr_t message){
    for(unsigned i=0;i<t.walkCount;++i){const auto& w=t.walks[i];
        if(w.leaf!=leaf||(key!=w.failed&&key!=w.succeeded))continue;
        uint32_t pair[2]{},subject[2]{};Lock l;NewLoad();
        if(side!=Side::Host||!PairOf(entity,pair)||pair[1]!=w.parent)continue;
        if(key==w.succeeded){walks[i].Succeeded();return true;}
        if(walks[i].arrived)return false;
        SubjectOf(message,subject);
        if(arrival.due||!walks[i].Failed(GetTickCount()))return true;
        arrival={true,i,{subject[0],subject[1]}};
        AIMP_WARN("beat relay: %s failed %u times in %u s: it counts as arrived",w.name,walks[i].count,(walks[i].last-walks[i].first)/1000);
        return false;}
    return true;
}
// A clock of the level that kills "the player" has run out (death_clock.h). False: its kill does not run.
static bool ClockOutput(const death_clock::Clock& clock,uintptr_t entity){
    namespace dc=death_clock;uint32_t pair[2]{};Side who;unsigned given;const auto index=unsigned(&clock-dc::Clocks);
    {Lock l;NewLoad();if(!PairOf(entity,pair)||pair[1]!=clock.parent)return true;who=side;given=clockGiven[index];}
    if(clock.ends!=dc::Ends::Nobody&&!Config::Get().clockGameOver)return true;
    float own[3]{},mate[3]{};FullPlayerNativeContext c;
    const bool known=OwnPlace(own)&&FullPlayerCopyContext(c,false)&&c.body&&Copy(c.body+0x70,mate,12);const float apart=known?dc::Apart(own,mate):0;
    switch(dc::Runs(clock,who!=Side::Off,who==Side::Client,known,apart,given)){
    case dc::Run::Kill:return true;
    case dc::Run::Nobody:AIMP_INFO("beat relay: %s have run out; with two players it kills nobody",clock.name);return false;
    case dc::Run::HostSays:clockSaid=GetTickCount()|1;AIMP_INFO("beat relay: %s have run out here; the host's clock counts",clock.name);return false;
    case dc::Run::Again:{const char* why=linkReady?BeatRelayCallPin(reinterpret_cast<void*>(Word(base+kManager)),clock.again[0],clock.again[1],clock.again[2]):"no_link";
        if(!why){{Lock l;++clockGiven[index];}const bool waited=clock.ends==dc::Ends::Both;if(waited)clockSaid=GetTickCount()|1;
            AIMP_WARN("beat relay: %s have run out, the two are %.0f m apart%s; they begin again (%u of %u)",clock.name,apart,waited?": one of them has waited":"",given+1,waited?dc::kAgain:dc::kScriptAgain);return false;}
        AIMP_WARN("beat relay: %s: the clock cannot begin again: %s",clock.name,why);if(clock.ends==dc::Ends::Script)return true;[[fallthrough]];}
    case dc::Run::Over:
        if(SpectateLevelOver(clock.name)){{Lock l;++clockOvers;}return false;}
        AIMP_WARN("beat relay: %s have run out and no game over of both is possible now; the level's own way",clock.name);return true;}
    return true;
}
uint32_t BeatRelayClockSaid(){return clockSaid.load();}
void BeatRelayDropOnce(uint32_t leaf,uint32_t parent,uint32_t key,uint32_t ms){Lock l;NewLoad();dropOnce={leaf,parent,key,GetTickCount()+ms};dropping=true;}
// Host: an NPC who has lifted one player stands ready for the other instead of going on (second_turn.h). False: his going on is dropped.
static bool TurnOutput(const bc::Table& t,uintptr_t entity,uint32_t leaf,uint32_t key){
    const auto* turn=second_turn::Candidate(leaf,key);if(!turn||!linkReady)return true;
    {
        uint32_t pair[2]{};Lock l;NewLoad();if(!PairOf(entity,pair)||pair[1]!=turn->doneParent)return true;
        const auto* went=bp::Find(t,turn->wentLeaf,turn->wentKey,turn->wentParent);if(!went)return true;
        const auto& r=rows[went-t.rows];auto& given=turnsGiven[turn-second_turn::Turns];
        auto& owed=turnsOwed[turn-second_turn::Turns];
        if(!second_turn::Again(side==Side::Host,r.native!=0,r.applied!=0,given)){owed.on=false;return true;}
        ++given;owed.Hold();
    }
    const char* refusal=BeatRelayCallPin(reinterpret_cast<void*>(Word(base+kManager)),turn->againLeaf,turn->againParent,turn->againPin);
    AIMP_INFO("beat relay: %s: only one player is up, he stands ready for the other: %s",turn->name,refusal?refusal:"asked");
    return refusal!=nullptr;
}
// Every frame: what an NPC was held back from is given back when nobody is left to wait for (second_turn.h Owed).
static void GiveTurnsBack(void* manager){
    const auto& t=level_scripts::Beats();
    for(unsigned i=0;i<std::size(second_turn::Turns);++i){
        const auto& turn=second_turn::Turns[i];
        {Lock l;NewLoad();if(!turnsOwed[i].on)continue;}
        FullPlayerNativeContext c;float root[3]{};const bool there=FullPlayerCopyContext(c,true)&&Copy(c.body+0x70,root,12);
        {Lock l;const auto* went=bp::Find(t,turn.wentLeaf,turn.wentKey,turn.wentParent);if(!went){turnsOwed[i].on=false;continue;}const auto& r=rows[went-t.rows];
         if(!turnsOwed[i].Step(r.native!=0,r.applied!=0,there,root[1],turn.level,GetTickCount()))continue;
         turnsGiven[i]=second_turn::kMost;}                       // his going on passes now
        const char* refusal=Fire(manager,turn.doneLeaf,turn.doneParent,turn.doneKey,0,0,true);
        AIMP_INFO("beat relay: %s: nobody is left to wait for, he goes on: %s",turn.name,refusal?refusal:"asked");
    }
}
bool BeatRelayCame(uint32_t leaf,uint32_t parent,uint32_t key,bool& own,bool& partner){
    own=partner=false;if(!Config::Get().beatRelay)return false;Lock l;NewLoad();
    const auto& t=level_scripts::Beats();const auto* row=bp::Find(t,leaf,key,parent);if(!row||!table||table->rows!=t.rows)return false;
    const auto& r=rows[row-t.rows];own=r.native!=0;partner=r.applied!=0;return true;
}
bool BeatRelayOutput(uintptr_t entity,uint32_t key,uintptr_t message){
    LiftRidesOutput(entity,key);
    if(dropping.load(std::memory_order_acquire)&&entity){Lock l;uint32_t pair[2]{};
        if(int32_t(GetTickCount()-dropOnce.until)>=0)dropping=false;
        else if(key==dropOnce.key&&Word(entity+0xC)==dropOnce.leaf&&PairOf(entity,pair)&&pair[1]==dropOnce.parent){dropping=false;
            AIMP_INFO("beat relay: %08X:%08X.%08X is dropped once: what it begins has been done here already",pair[0],pair[1],key);return false;}}
    if(!key||!entity||!Config::Get().beatRelay||!Base())return true;
    const auto& t=level_scripts::Beats();if(!t.count)return true;
    const auto leaf=Word(entity+0xC);
    if(holding.load(std::memory_order_acquire)&&Hold(entity,leaf,key))return false;
    if(restored_scripts::joining.load(std::memory_order_relaxed))for(unsigned i=0;i<t.restoredCount;++i)if(t.restored[i].leaf==leaf&&t.restored[i].key==key){
        uint32_t pair[2]{};Lock l;NewLoad();if(!PairOf(entity,pair)||!restored_scripts::Drops(t.restored,t.restoredCount,true,leaf,pair[1],key))continue;
        ++stats.restoredDrops;AIMP_INFO("beat relay: %08X:%08X tells the level a save was restored; dropped, the host's world goes on",leaf,pair[1]);return false;}
    if(t.exitCount&&leaf==bp::kSwitchBeginsLeaf&&key==bp::kSwitchBeginsKey){
        uint32_t pair[2]{};Lock l;NewLoad();if(PairOf(entity,pair)&&bp::SwitchBegins(t,leaf,key,pair[1]))exitAt=GetTickCount()|1;}
    for(unsigned i=0;i<t.exitCount;++i)if(t.exits[i].leaf==leaf&&t.exits[i].sign==key){       // an exit's script has ended the mission
        uint32_t pair[2]{};Lock l;NewLoad();if(PairOf(entity,pair)&&pair[1]==t.exits[i].parent)exitSigns[i]=true;}
    if(!WalkOutput(t,entity,leaf,key,message))return false;
    if(!TurnOutput(t,entity,leaf,key))return false;
    if(t.momentCount&&!MomentOutput(t,entity,leaf,key))return false;
    if(const auto* clock=death_clock::Candidate(leaf,key);clock&&!ClockOutput(*clock,entity))return false;
    const bool candidate=bp::Candidate(t,leaf,key);const auto* probe=candidate?nullptr:bp::FindProbe(t,leaf,key);
    if(!candidate&&!probe)return true;
    uint32_t pair[2]{},subject[2]{};
    Decision decision=Decision::Native;const bc::Row* row=nullptr;bool log=false;
    {
        Lock l;NewLoad();
        if(!PairOf(entity,pair))return true;
        if(probe){for(unsigned i=unsigned(probe-t.probes);i<t.probeCount&&t.probes[i].leaf==leaf;++i)
                if(t.probes[i].parent==pair[1]&&t.probes[i].key==key)++probes[i];
            return true;}
        row=bp::Find(t,leaf,key,pair[1]);
        if(row&&!GroupOn(t,unsigned(row-t.rows)))return true;       // its group is off: the game's own business
        if(!row){                                              // the open pin of a device: usable again
            for(unsigned i=0;i<t.count;++i)if(t.rows[i].leaf==leaf&&t.rows[i].parent==pair[1]&&t.rows[i].open==key){Spend(t.rows[i],false);break;}
            if(const auto* part=bp::Opened(t,leaf,key,pair[1]))Spend(*part,false);
            return true;}
        const auto index=unsigned(row-t.rows);auto& r=rows[index];++stats.outputs;
        decision=bp::Decide(side,*row,Config::Get().liftRelay,row->cls==bc::Class::Exit?(Config::Get().exitPress?bp::ExitPressed(r.exitAt,GetTickCount()):side==Side::Client):r.spent,token.entity==entity&&token.key==key,diceHeld.load(std::memory_order_acquire),bp::TogetherOf(t,index)||bp::MomentOf(t,index));
        if(side==Side::Off&&decision==Decision::DropHostDecides)++diceDropped;
        if(decision==Decision::Replay)return true;             // Apply counts it
        SubjectOf(message,subject);
        const auto shared=row->cls!=bc::Class::Host;
        const auto actor=!shared?bw::Actor::None:side==Side::Client||(side==Side::Off&&wasClient)?bw::Actor::Client:bw::Actor::Host;
        Note(index,decision,actor,subject[0]);if(bp::MomentOf(t,index)&&!bp::Drops(decision))++moments.own;
        switch(decision){
        case Decision::Native:++r.native;++r.before;Record(*row,actor,subject);Spend(*row,true);break;
        case Decision::Relay:
            if(const auto* scene=bp::TogetherOf(t,index)){TogetherOwn();TogetherRideBegins(*scene);}
            if(row->cls==bc::Class::Host&&!r.run.News(GetTickCount())){
                ++r.native;if(++r.repeats%256!=1)return true;
                AIMP_INFO("beat relay: %s answers the same again and again (%u): not relayed until it is quiet",row->name,r.repeats);return true;}
            ++r.native;++r.relayed;Record(*row,actor,subject);Spend(*row,true);if(shared)SetHolds(row->holdFirst,row->holdCount,bp::Doer::Own);break;
        case Decision::DropSpent:++r.spentDrops;if(bp::EndsOwnUse(side,row->cls,decision))ownUseEnds=true;break;
        case Decision::Keep:++r.native;if(side!=Side::Client)r.exitAt=exitAt=GetTickCount()|1;SetHolds(row->holdFirst,row->holdCount,bp::Doer::Own);break;
        case Decision::DropHostDecides:++r.dropped;break;
        case Decision::Tell:case Decision::DropRequest:
            if(const auto* scene=bp::TogetherOf(t,index)){TogetherOwn();TogetherRideBegins(*scene);}
            ++(decision==Decision::Tell?r.native:r.dropped);
            if(requestCount<std::size(requests)){
                if(!stream)NewStream();
                auto m=Make(bw::Kind::Request,stream);m.id=++requestId?requestId:++requestId;m.actor=bw::Actor::Client;
                m.leaf=row->leaf;m.parent=row->parent;m.key=row->key;m.sequence=receiver.started?receiver.high-inCount:0;
                requests[requestCount++]={m,GetTickCount(),0};++r.requests;Spend(*row,true);r.here=decision==Decision::Tell;if(row->cls==bc::Class::Exit)r.exitAt=exitAt=GetTickCount()|1;if(r.here)SetHolds(row->holdFirst,row->holdCount,bp::Doer::Own);
            }else{++stats.overflow;stats.lastRefusal="request_queue_full";}
            break;
        default:break;
        }
        log=decision!=Decision::DropSpent||r.spentDrops<=8;            // a prompt that is looked at says so with every frame
    }
    if(log)AIMP_INFO("beat relay: %s %s (side %d)",bp::DecisionName(decision),row->name,int(side));
    return !bp::Drops(decision);
}

void BeatRelayVolume(uint32_t leaf,uint32_t parent,bool partner){
    const auto& t=level_scripts::Beats();if(!t.aloneCount||!linkReady||!Config::Get().beatRelay)return;
    for(unsigned i=0;i<t.aloneCount;++i){const auto& a=t.alones[i];if(a.leaf!=leaf||a.parent!=parent)continue;
        {Lock l;NewLoad();SetHolds(a.holdFirst,a.holdCount,partner?bp::Doer::Partner:bp::Doer::Own);}
        AIMP_INFO("beat relay: %s was the %s player's",a.name,partner?"other":"own");return;}
}
int BeatRelaySceneActor(uint32_t leaf,uint32_t parent){
    if(!holding.load(std::memory_order_acquire))return 0;
    Lock l;return int(holds.SceneOf(leaf,parent,GetTickCount()));
}
bool BeatRelayTakesAll(uint32_t leaf,uint32_t parent){
    Lock l;if(!table)return false;
    const bool any=holds.TakesAll(*table,leaf,parent,GetTickCount());holding.store(holds.live!=0,std::memory_order_release);return any;
}
void BeatRelayScenePartner(uint32_t leaf,uint32_t parent){
    if(!linkReady||!Config::Get().beatRelay)return;
    Lock l;NewLoad();if(!table)return;
    for(unsigned i=0;i<table->count;++i){const auto& r=table->rows[i];
        for(unsigned k=0;k<r.holdCount;++k){const auto& h=table->holds[r.holdFirst+k];
            if(h.key==bp::kSceneKey&&h.leaf==leaf&&h.parent==parent){SetHolds(r.holdFirst,r.holdCount,bp::Doer::Partner);break;}}}
}
unsigned BeatRelaySceneProps(uint32_t leaf,uint32_t parent,uint32_t (*out)[2],unsigned capacity){return bp::PropsOf(level_scripts::Beats(),leaf,parent,out,capacity);}

// Whether the exit begins with a press this game knows of.
static bool Pressed(const bc::Exit& x){return x.press!=0xFFFF&&table&&friend_acts::On(BeatRelayFriendActs(),friend_acts::OfBeat(table->rows[x.press].leaf,table->rows[x.press].key));}
ExitState BeatRelayExit(void* manager,uint32_t exit){
    if(!base||!manager||!linkReady||!Config::Get().beatRelay||!Config::Get().exitPress)return ExitState::Unknown;
    const bc::Exit* x;bool sign;{Lock l;NewLoad();x=table?bp::FindExit(*table,exit):nullptr;if(!x)return ExitState::Unknown;
        sign=exitSigns[x-table->exits];if(Pressed(*x)?bp::ExitPressed(exitAt,GetTickCount()):sign)return ExitState::UnderWay;}
    const char* refusal=Pressed(*x)?Apply(manager,x->press,bw::Actor::Client,0,0):RunStep(manager,bc::Step{x->leaf,x->parent,x->rest,x->fires});
    AIMP_INFO("beat relay: the friend's exit %s begins here from its press on: %s",x->name,refusal?refusal:"begun");
    if(refusal)return ExitState::Unknown;
    Lock l;++exitStats.begun;return ExitState::Begun;
}
uint32_t BeatRelayExitAge(){Lock l;return exitAt?GetTickCount()-exitAt:UINT32_MAX;}
void BeatRelayExitRest(void* manager,uint32_t exit){
    if(!base||!manager||!linkReady||!Config::Get().beatRelay||!Config::Get().exitPress)return;
    const bc::Exit* x;{Lock l;NewLoad();x=table?bp::FindExit(*table,exit):nullptr;if(!x||exitSigns[x-table->exits])return;}
    const char* refusal=RunStep(manager,bc::Step{x->leaf,x->parent,x->rest,x->fires});
    {Lock l;++exitStats.rest;}
    AIMP_WARN("beat relay: the exit %s did not come to its end here; its last step is given to it: %s",x->name,refusal?refusal:"given");
}

void BeatRelayImageTaken(){Lock l;NewLoad();imageMark=journal.last;imageTaken=true;}

void BeatRelayReset(){
    Lock l;side=Side::Off;sideNow.store(0,std::memory_order_release);authority=0;peerCount=0;for(auto& p:peers)p={};
    outCount=0;askedCount=0;requestCount=0;hostDecides=false;helloStream=0;ackDue=false;
    // The client's receiver and its queue stay: an admission of the same load goes on where it was (NewLoad clears them).
}

void BeatRelayTick(uint64_t auth,const uint64_t* admitted,unsigned count,bool gameplay){
    if(!Base())return;
    const auto self=SteamTransport::Get().SelfSteamId();const bool enabled=Config::Get().beatRelay;const auto now=GetTickCount();
    struct Send {bw::Message m;uint64_t peer;};static Send send[std::size(peers)*(2*kWindow+1)+std::size(outbox)+std::size(requests)+1];unsigned sending=0;   // session thread only
    {
        Lock l;NewLoad();
        if(!auth||!self||!enabled){side=Side::Off;sideNow.store(0,std::memory_order_release);peerCount=0;outCount=0;return;}
        if(auth!=authority){authority=auth;peerCount=0;hostDecides=false;helloStream=0;}
        const bool host=auth==self;wasClient=!host;
        if(!gameplay){side=Side::Off;sideNow.store(0,std::memory_order_release);peerCount=0;return;}
        if(!stream)NewStream();
        if(host){
            bp::Cursor next[std::size(peers)];unsigned n=0;
            for(unsigned i=0;i<count&&n<std::size(next);++i){
                const auto id=admitted?admitted[i]:0;if(!id||id==self)continue;
                auto& c=next[n++];bool known=false;
                for(unsigned k=0;k<peerCount;++k)if(peers[k].peer==id){c=peers[k];known=true;}
                // A friend admitted now holds the image's beats, or (no image: one common load) none of them. Either way its own
                // script runs from its load on, as the host's did from the image: what it fired before this counts as taken
                // (mission 4's opening: each runner's beat came twice and the counter behind them went too far).
                if(!known){const auto from=imageTaken?imageMark+1:journal.First();c.Admit(id,from>journal.First()?from:journal.First(),journal.last,true);}
            }
            std::memcpy(peers,next,sizeof(next));peerCount=n;
            side=n?Side::Host:Side::Off;
            for(unsigned p=0;p<peerCount;++p){auto& c=peers[p];
                if(!c.heard){if(c.sentAt&&now-c.sentAt<kResendMs)continue;
                    auto m=Make(bw::Kind::Hello,stream);m.sequence=journal.last;m.first=c.first;m.id=Config::Get().friendActs|friend_acts::kTold;send[sending++]={m,c.peer};c.sentAt=now?now:1;++stats.hellos;continue;}
                // What was used up before this friend came: its own game does not know (a pickup it took itself lies there again).
                for(unsigned k=0;k<kWindow&&table;++k){
                    const auto i=bp::NextSpent(c,*table,[](uint32_t row){return rows[row].spent;});if(i>=table->count)break;
                    auto m=Make(bw::Kind::Spent,stream);const auto& r=table->rows[i];m.leaf=r.leaf;m.parent=r.parent;m.key=r.key;
                    send[sending++]={m,c.peer};++stats.spentTold;}
                if(c.Resend(now,kResendMs))++stats.resends;
                for(unsigned k=0;k<kWindow&&int32_t(journal.last-c.next)>=0;++k){
                    const auto* e=journal.At(c.next);
                    if(!e){c.first=c.next=journal.First();c.acked=c.next-1;continue;}   // fell out of the journal
                    auto m=Make(bw::Kind::Beat,stream);m.actor=e->actor;m.flags=c.Flags(e->sequence);m.sequence=e->sequence;m.first=c.first;
                    m.leaf=e->leaf;m.parent=e->parent;m.key=e->key;m.subjectLeaf=e->subjectLeaf;m.subjectParent=e->subjectParent;
                    send[sending++]={m,c.peer};++c.next;c.sentAt=now;}
            }
        }else{
            peerCount=0;side=hostDecides?Side::Client:Side::Off;
            if(ackDue&&helloStream){auto m=Make(bw::Kind::Ack,helloStream);m.sequence=receiver.started?receiver.high:0;send[sending++]={m,auth};ackDue=false;}
            unsigned keep=0;
            for(unsigned i=0;i<requestCount;++i){auto r=requests[i];
                if(now-r.at>session_timeouts::kPeerReceiptMs){++stats.requestsExpired;stats.lastRefusal="request_expired";Refused(r.m);continue;}
                if(hostDecides&&(!r.sentAt||now-r.sentAt>=kResendMs)){send[sending++]={r.m,auth};r.sentAt=now?now:1;++stats.requestsSent;}
                requests[keep++]=r;}
            requestCount=keep;
        }
        for(unsigned i=0;i<outCount;++i)send[sending++]={outbox[i].m,outbox[i].peer};outCount=0;
        sideNow.store(uint8_t(side),std::memory_order_release);
    }
    for(unsigned i=0;i<sending;++i){
        uint8_t bytes[bw::Bytes];const auto n=bw::Encode(send[i].m,bytes,sizeof(bytes));
        const bool ok=n&&SteamTransport::Get().Send(send[i].peer,bytes,n,P2PSend::Reliable);
        Lock l;if(ok)++stats.sent;else ++stats.sendFailed;
    }
}

bool BeatRelayReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||bw::Get(data,4)!=bw::Magic)return false;
    bw::Message m;const bool decoded=bw::Decode(data,size,m);
    const auto self=SteamTransport::Get().SelfSteamId();const auto now=GetTickCount();
    Lock l;++stats.received;
    if(!decoded){++stats.rejected;stats.lastRefusal="malformed";return true;}
    if(!Config::Get().beatRelay||!authority){++stats.rejected;stats.lastRefusal="relay_off";return true;}
    const bool host=authority==self;
    if(m.kind==bw::Kind::Ack||m.kind==bw::Kind::Request){
        if(!host){++stats.rejected;stats.lastRefusal="not_the_host";return true;}
        if(m.kind==bw::Kind::Ack){
            if(m.stream==stream)for(unsigned p=0;p<peerCount;++p)if(peers[p].peer==sender){
                // sequence 0: a client that has taken nothing of this stream yet.
                peers[p].Hear(journal.last);if(m.sequence)peers[p].Ack(m.sequence);}
            return true;}
        ++stats.requestsReceived;bool known=false;const auto verdict=answers.Find(m.stream,m.id,known);
        if(known){if(verdict!=bw::Verdict::None){auto a=Make(bw::Kind::Verdict,m.stream);a.id=m.id;a.verdict=verdict;Queue(a,sender);}return true;}
        if(askedCount>=std::size(asked)){++stats.overflow;return true;}    // asked again in kResendMs
        answers.Queue(m.id);asked[askedCount++]={m,sender,now};return true;
    }
    if(host||sender!=authority){++stats.rejected;stats.lastRefusal="sender_is_not_the_host";return true;}
    if(m.kind==bw::Kind::Hello){
        if(helloStream!=m.stream){helloStream=m.stream;if(receiver.started&&receiver.stream!=m.stream)receiver={};}
        hostActs.store(m.id,std::memory_order_relaxed);hostDecides=true;ackDue=true;return true;}
    if(m.kind==bw::Kind::Spent){
        const auto* row=table?bp::Find(*table,m.leaf,m.key,m.parent):nullptr;
        if(m.stream==helloStream&&row&&row->once){Spend(*row,true);++stats.spentHeard;AIMP_INFO("beat relay: %s was used before this player came",row->name);}
        return true;}
    if(m.kind==bw::Kind::Verdict){
        if(m.stream!=stream)return true;
        for(unsigned i=0;i<requestCount;++i)if(requests[i].m.id==m.id){
            ++stats.verdicts;if(m.verdict!=bw::Verdict::Applied){++stats.requestsRefused;stats.lastRefusal=m.verdict==bw::Verdict::Spent?"request_spent":"request_failed";
                if(m.verdict!=bw::Verdict::Spent)Refused(requests[i].m);}
            std::memmove(requests+i,requests+i+1,sizeof(Request)*(requestCount-i-1));--requestCount;break;}
        return true;}
    ackDue=true;
    switch(receiver.Admit(m.stream,m.sequence,m.first,inCount<std::size(inbox))){
    case bp::Receiver::Result::Duplicate:++stats.duplicate;return true;
    case bp::Receiver::Result::Early:++stats.early;return true;
    default:break;}
    inbox[inCount++]={m,now};++stats.accepted;
    return true;
}

void BeatRelayPhase(uintptr_t module,void* manager,unsigned mode){
    if(!Base()||module!=base||mode==1||mode==2||!Config::Get().beatRelay)return;
    if(Word(base+kManager)!=reinterpret_cast<uintptr_t>(manager))return;
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+kCritical);
    struct Section {CRITICAL_SECTION* c;explicit Section(CRITICAL_SECTION* s):c(s){EnterCriticalSection(c);}~Section(){LeaveCriticalSection(c);}} section(critical);
    {Lock l;NewLoad();if(!table||!table->count)return;}
    GiveTurnsBack(manager);
    MomentsStep(manager);
    Flags look;{Lock l;look.all=flags.all;look.one=flags.one;look.leaf=flags.leaf;look.parent=flags.parent;flags.all=flags.one=false;}
    if(look.all||look.one){
        auto word=[&](uint32_t leaf,uint32_t parent,uint32_t& out){
            const uint32_t pair[2]={leaf,parent};const uintptr_t empty=0;uintptr_t handle=0;
            reinterpret_cast<Resolve>(base+kResolve)(manager,&handle,pair);
            const auto entity=handle?Word(handle+0xC):0;const bool ok=entity&&Word(entity+0xC)==leaf;if(ok)out=Word(entity+4);
            if(handle)reinterpret_cast<Assign>(base+kAssignHandle)(&handle,&empty);return ok;};
        if(look.all)if(const auto* t=device_log::Select(table->level))for(unsigned i=0;i<t->count;++i){uint32_t w=0;look.prompts+=word(t->points[i].leaf,t->points[i].parent,w)?bp::FlagDigit(w):'x';}
        if(look.one)look.found=word(look.leaf,look.parent,look.word);
        Lock l;if(look.all)flags.prompts=look.prompts;if(look.one){flags.found=look.found;flags.word=look.word;}++flags.serial;}
    // Host: the friend's press took the exit while this player's own hand was at the panel (beat_policy.h PanelInteraction).
    bool ends;{Lock l;ends=ownUseEnds;ownUseEnds=false;}
    if(ends){const uintptr_t body=npc_position_native::NativePlayer(base,Read);
        const uint32_t leaf=body?Word(body+own_interaction::kLeaf):0,parent=body?Word(body+own_interaction::kParent):0;
        if(bp::PanelInteraction(leaf)){const char* refusal=BeatRelayCallPin(manager,leaf,parent,own_interaction::kStop);
            {Lock l;if(!refusal)++exitStats.freed;}
            AIMP_INFO("beat relay: the friend's press took this exit first; the own player's hand leaves the panel %08X:%08X: %s",leaf,parent,refusal?refusal:"free");}}
    if(const auto say=TogetherStep();say!=TogetherSay::Nothing)RunScene(manager,say==TogetherSay::Run);
    if(table->togetherCount){const bc::Together* been[16];unsigned n=0;const bool wanted=bp::TogetherIn(Config::Get().sceneTogether.c_str(),table->level);
        {Lock l;for(unsigned i=0;i<table->togetherCount&&n<std::size(been);++i)if(const auto& t=table->togethers[i];bp::BringsAlong(t,wanted,Config::Get().debugSceneBodyRule)&&rows[t.row].spent&&(t.until==0xFFFF||!rows[t.until].spent))been[n++]=&t;}
        TogetherShutOut(been,n);}

    // Twin lever: the output fires as the device or NPC would fire it (no token: the hook above decides).
    Lever pull;{Lock l;pull=lever;lever.armed=false;}
    if(pull.armed&&pull.pin){const char* refusal=BeatRelayCallPin(manager,pull.leaf,pull.parent,pull.key);Lock l;leverReason=refusal?refusal:"fired";++leverSerial;
        AIMP_INFO("beat relay: twin pin %08X:%08X.%08X %s",pull.leaf,pull.parent,pull.key,leverReason);pull.armed=false;}
    if(pull.armed){const bc::Row* row=nullptr;for(unsigned i=0;i<table->count&&!row;++i)if(table->rows[i].leaf==pull.leaf&&table->rows[i].key==pull.key&&(!pull.parent||table->rows[i].parent==pull.parent))row=&table->rows[i];
        const char* refusal=row?Fire(manager,row->leaf,row->parent,row->key,0,0,false):pull.raw?Fire(manager,pull.leaf,pull.parent,pull.key,0,0,false):"not_in_the_level_catalog";
        Lock l;leverReason=refusal?refusal:"fired";++leverSerial;
        AIMP_INFO("beat relay: twin lever %08X:%08X %s",pull.leaf,pull.key,leverReason);}
    // Host: a walk that never arrives. Fired as the NPC's own arrival, so the hook above relays it like any other.
    Arrival walked;{Lock l;if(side==Side::Host){walked=arrival;arrival={};}}
    if(walked.due&&walked.walk<table->walkCount){const auto& w=table->walks[walked.walk];
        const char* refusal=Fire(manager,w.leaf,w.parent,w.succeeded,walked.subject[0],walked.subject[1],false);
        Lock l;if(refusal)walks[walked.walk]={};else ++walksEnded;
        AIMP_INFO("beat relay: arrival of %s: %s",w.name,refusal?refusal:"fired");}
    for(unsigned budget=0;budget<8;++budget){
        // Host: what the friend's player did.
        Asked q;bool have=false;
        {Lock l;if(side==Side::Host&&askedCount){q=asked[0];have=true;std::memmove(asked,asked+1,sizeof(Asked)*(askedCount-1));--askedCount;}}
        if(!have)break;
        const auto* row=bp::Find(*table,q.m.leaf,q.m.key,q.m.parent);const int index=IndexOf(row);
        bw::Verdict verdict=bw::Verdict::Applied;
        const bool exit=index>=0&&row->cls==bc::Class::Exit;
        if(index<0||(exit&&!Config::Get().exitPress)||(!exit&&row->cls!=bc::Class::Taken&&bp::Effective(row->cls,Config::Get().liftRelay)!=bc::Class::Shared))verdict=bw::Verdict::NotInCatalog;
        else{bool spent;{Lock l;spent=(row->once&&rows[index].spent)||(exit&&bp::ExitPressed(exitAt,GetTickCount()))||(q.m.sequence&&row->cls!=bc::Class::Taken&&journal.FiredSince(q.m.sequence,*row));}
            if(spent)verdict=bw::Verdict::Spent;
            else if(const char* refusal=Decided(manager,unsigned(index),bw::Actor::Client,0,0)){verdict=bw::Verdict::Unresolved;Lock l;stats.lastRefusal=refusal;}}
        Lock l;
        if(verdict==bw::Verdict::Applied){const uint32_t none[2]{};++stats.requestsApplied;++rows[index].relayed;if(exit)++exitStats.told;else Record(*row,bw::Actor::Client,none);Note(unsigned(index),Decision::Replay,bw::Actor::Client,0);}
        answers.Set(q.m.id,verdict);
        auto a=Make(bw::Kind::Verdict,q.m.stream);a.id=q.m.id;a.verdict=verdict;Queue(a,q.peer);
        AIMP_INFO("beat relay: the friend's %s: verdict %u",row?row->name:"(not in the catalog)",unsigned(verdict));
    }
    for(unsigned budget=0;budget<8;++budget){
        In q;{Lock l;if(side!=Side::Client||!inCount)return;q=inbox[0];}
        const auto* row=bp::Find(*table,q.m.leaf,q.m.key,q.m.parent);const int index=IndexOf(row);
        const auto now=GetTickCount();const char* refusal=index<0?"beat_not_in_catalog":nullptr;bool consumed=false;
        if(!refusal){
            // Fired by this script itself before admission, since the load both games share.
            {Lock l;auto& r=rows[index];if((q.m.flags&bw::Consume)&&r.before){--r.before;++r.consumed;consumed=true;}}
            if(!consumed)refusal=Decided(manager,unsigned(index),q.m.actor,q.m.subjectLeaf,q.m.subjectParent,(q.m.flags&bw::CatchUp)!=0||ArrivalCoverShown());   // or its own picture is still dark
            if(refusal&&now-q.at<session_timeouts::kNativeApplicationMs){Lock l;stats.lastRefusal=refusal;return;}   // keep order: next pass
        }
        Lock l;if(inCount){std::memmove(inbox,inbox+1,sizeof(In)*(inCount-1));--inCount;}
        if(refusal){++stats.applyFailed;stats.lastRefusal=refusal;AIMP_WARN("beat relay: %08X:%08X.%08X not applied: %s",q.m.leaf,q.m.parent,q.m.key,refusal);continue;}
        if(consumed)continue;
        Note(unsigned(index),Decision::Replay,q.m.actor,q.m.subjectLeaf);
        ++stats.applied;stats.lastApplyMs=now-q.at;if(stats.lastApplyMs>stats.maxApplyMs)stats.maxApplyMs=stats.lastApplyMs;
        AIMP_INFO("beat relay: %s fired from the host's relay (sequence %u, actor %u, flags %u)",row->name,q.m.sequence,unsigned(q.m.actor),unsigned(q.m.flags));
    }
}

const char* BeatRelayTwinCommand(const std::string& command){
    if(command.rfind("twin-flags",0)==0){                 // twin-flags | twin-flags:<leaf>:<parent>
        unsigned leaf=0,parent=0;const bool one=std::sscanf(command.c_str(),"twin-flags:%x:%x",&leaf,&parent)==2&&leaf&&parent;
        if(!one&&command!="twin-flags")return "beat_bad_argument";
        Lock l;if(flags.all||flags.one)return "beat_busy";
        flags.all=!one;flags.one=one;flags.leaf=leaf;flags.parent=parent;return "beat_queued";}
    const std::string rest=command.substr(command.find(':')+1);
    char* end=nullptr;const auto leaf=std::strtoul(rest.c_str(),&end,16);
    if(end==rest.c_str()||*end!=':')return "beat_bad_argument";
    const char* second=end+1;auto key=std::strtoul(second,&end,16);
    uint32_t parent=0;if(*end==':'){const char* third=end+1;parent=uint32_t(std::strtoul(third,&end,16));if(end==third||!parent)return "beat_bad_argument";}   // one of several alike
    const bool raw=parent&&!std::strcmp(end,":raw");   // any entity's output: what the test's level cannot play itself
    if(end==second||(*end&&!raw)||!leaf||!key)return "beat_bad_argument";
    const bool pin=command.rfind("twin-pin:",0)==0;   // <leaf>:<parent>:<pin>
    if(pin){if(!parent||raw)return "beat_bad_argument";const auto middle=uint32_t(key);key=parent;parent=middle;}
    if(!Config::Get().beatRelay)return "beat_relay_off";
    Lock l;if(lever.armed)return "beat_busy";
    lever={uint32_t(leaf),uint32_t(key),true,parent,raw,pin};leverReason="queued";return "beat_queued";
}

std::string BeatRelayJson(){
    std::string out;char row[1536];
    Lock l;const auto now=GetTickCount();const auto& t=table?*table:level_scripts::Beats();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"enabled\":%s,\"cameraHook\":%s,\"side\":\"%s\",\"level\":\"%s\",\"catalog\":%u,\"hostDecides\":%s,"
        "\"journal\":{\"stream\":\"%016llX\",\"first\":%u,\"last\":%u,\"imageTaken\":%s,\"imageMark\":%u},\"cutsTaken\":%u,\"exits\":{\"on\":%s,\"told\":%u,\"begun\":%u,\"rest\":%u,\"freed\":%u},\"holds\":{\"on\":%s,\"live\":%u,\"armed\":%u,\"dropped\":%u,\"kept\":%u,\"steps\":%u,\"failed\":%u,\"last\":\"%08X:%08X.%08X\"},\"walksEnded\":%u,\"lever\":{\"serial\":%u,\"reason\":\"%s\"},\"flags\":{\"serial\":%u,\"pair\":\"%08X:%08X\",\"found\":%s,\"word\":%u,\"prompts\":\"",
        Config::Get().beatRelay?"true":"false",cameraHook?"true":"false",side==Side::Host?"host":side==Side::Client?"client":"off",t.level,t.count,
        hostDecides?"true":"false",static_cast<unsigned long long>(stream),journal.First(),journal.last,imageTaken?"true":"false",imageMark,cutsTaken,Config::Get().exitPress?"true":"false",exitStats.told,exitStats.begun,exitStats.rest,exitStats.freed,
        Config::Get().beatOwnPlayer?"true":"false",holds.live,held.armed,held.dropped,held.kept,held.steps,held.failed,held.leaf,held.parent,held.key,walksEnded,leverSerial,leverReason,flags.serial,flags.leaf,flags.parent,flags.found?"true":"false",flags.word);
    out+=row;out+=flags.prompts;out+="\"},\"peers\":[";
    for(unsigned i=0;i<peerCount;++i){const auto& c=peers[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"first\":%u,\"next\":%u,\"acked\":%u,\"admitted\":%u,\"sameLoad\":%s,\"heard\":%s}",i?",":"",c.first,c.next,c.acked,
            c.admitted,c.consume?"true":"false",c.heard?"true":"false");out+=row;}
    out+="],\"rows\":[";bool first=true;
    for(unsigned i=0;i<t.count;++i){const auto& r=rows[i];if(!r.lastMs&&!r.applied&&!r.spent&&!r.consumed)continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"key\":\"%08X\",\"name\":\"%s\",\"class\":\"%s\",\"native\":%u,\"relayed\":%u,\"applied\":%u,"
            "\"consumed\":%u,\"dropped\":%u,\"requests\":%u,\"spentDrops\":%u,\"closes\":%u,\"repeats\":%u,\"spent\":%s,\"ageMs\":%d}",first?"":",",t.rows[i].leaf,t.rows[i].parent,
            t.rows[i].key,t.rows[i].name,bp::ClassName(t.rows[i].cls),r.native,r.relayed,r.applied,r.consumed,r.dropped,r.requests,r.spentDrops,r.closes,r.repeats,
            r.spent?"true":"false",r.lastMs?int(now-r.lastMs):-1);
        out+=row;first=false;}
    out+="],\"probes\":[";first=true;
    for(unsigned i=0;i<t.probeCount;++i){if(!probes[i])continue;
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"name\":\"%s\",\"fired\":%u}",first?"":",",t.probes[i].name,probes[i]);out+=row;first=false;}
    out+="],\"clock\":{\"again\":"+std::to_string(clockGiven[1])+",\"over\":"+std::to_string(clockOvers)+"},\"together\":"+TogetherJson();
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"moments\":{\"on\":%s,\"count\":%u,\"own\":%u,\"partner\":%u,\"had\":%u,\"far\":%u,\"late\":%u,\"leftOpen\":%u,\"spared\":%u,\"seen\":%u,\"seenAgeMs\":%d}",friend_acts::On(BeatRelayFriendActs(),friend_acts::Moments)?"true":"false",
        t.momentCount,moments.own,moments.partner,moments.had,moments.tooFar,moments.late,moments.leftOpen,moments.spared,moments.seen,moments.seenAt?int(now-moments.seenAt):-1);out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"recentTotal\":%u,\"recent\":[",recentTotal);out+=row;
    const unsigned count=recentTotal<std::size(recent)?recentTotal:unsigned(std::size(recent));
    for(unsigned i=0;i<count;++i){const auto& r=recent[(recentTotal-count+i)%std::size(recent)];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"ageMs\":%u,\"name\":\"%s\",\"decision\":\"%s\",\"actor\":%u,\"subject\":\"%08X\"}",i?",":"",now-r.tick,
            r.row<t.count?t.rows[r.row].name:"",bp::DecisionName(Decision(r.decision)),unsigned(r.actor),r.subject);out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"relay\":{\"outputs\":%u,\"sent\":%u,\"sendFailed\":%u,\"resends\":%u,\"hellos\":%u,\"overflow\":%u,\"received\":%u,\"rejected\":%u,"
        "\"duplicate\":%u,\"early\":%u,\"lost\":%u,\"accepted\":%u,\"inQueue\":%u,\"applied\":%u,\"applyFailed\":%u,\"requestsSent\":%u,\"requestsPending\":%u,"
        "\"requestsRefused\":%u,\"requestsExpired\":%u,\"requestsReceived\":%u,\"requestsApplied\":%u,\"verdicts\":%u,\"spentTold\":%u,\"spentHeard\":%u,\"restoredDrops\":%u,\"lastApplyMs\":%u,\"maxApplyMs\":%u,\"lastRefusal\":\"%s\"}}",
        stats.outputs,stats.sent,stats.sendFailed,stats.resends,stats.hellos,stats.overflow,stats.received,stats.rejected,stats.duplicate,stats.early,receiver.lost,
        stats.accepted,inCount,stats.applied,stats.applyFailed,stats.requestsSent,requestCount,stats.requestsRefused,stats.requestsExpired,stats.requestsReceived,
        stats.requestsApplied,stats.verdicts,stats.spentTold,stats.spentHeard,stats.restoredDrops,stats.lastApplyMs,stats.maxApplyMs,stats.lastRefusal);
    out+=row;
    return out;
}
}  // namespace aimp