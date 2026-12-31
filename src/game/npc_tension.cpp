#include "game/npc_tension.h"
#include "game/copy_steps.h"
#include "game/npc_position_native.h"
#include "game/npc_kind.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "net/npc_tension_wire.h"
#include "net/transport.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include "core/code_signature.h"
#include <windows.h>
#include <intrin.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

namespace aimp { namespace {
using namespace npc_tension_wire;
uintptr_t base=0;bool attempted=false,tensionHook=false,rtpcHook=false,eventHook=false,awarenessHook=false;
bool refHook=false,recordHook=false,targetHook=false,stateHook=false,peakHook=false,directorHook=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
float Float(uintptr_t at){float v=0;Copy(at,&v,4);return std::isfinite(v)?v:0.0f;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool Match(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t actual[32]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&!std::memcmp(actual,bytes,n);}
// A site another module of ours may already have detoured (0A3D0: npc_target DuelGet): retail bytes or our own JMP.
bool MatchOwn(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t actual[32]{};return n<=sizeof(actual)&&Copy(base+rva,actual,n)&&code_signature::MatchesHere(actual,bytes,n,base+rva);}

// 2BCEA0: thiscall(music manager), no stack arguments.
using TensionFn=void(__thiscall*)(void*);TensionFn tensionOriginal=nullptr;
// 455810: thiscall(audio context, RTPC slot, value, game object or 0) RET C.
using RtpcFn=void(__thiscall*)(void*,uintptr_t,float,void*);RtpcFn rtpcOriginal=nullptr;
// 456920: thiscall(audio context, event id, data, game object, flag) RET 10.
using EventFn=uint32_t(__thiscall*)(void*,uint32_t,void*,void*,uint32_t);EventFn eventOriginal=nullptr;
// 2E0460: thiscall(director world+5C, player) RET 4 -> float (ST0).
using AwarenessFn=float(__thiscall*)(void*,uintptr_t);AwarenessFn awarenessOriginal=nullptr;
// 0A3D0: thiscall(target selection body+34A8) -> selected body or 0.
using SelectedFn=uintptr_t(__thiscall*)(void*);SelectedFn selectedTarget=nullptr;
// 0128E0: thiscall(target selection body+34A8, record** out) RET 4 -> out: the selected record
// ([system+10], +42C body / +430 id checked) with its +14 count raised, or 0. Released by the caller:
// --[record+14], at 0 [[record+10]+4](record+10).
using RefFn=uintptr_t*(__thiscall*)(void*,uintptr_t*);RefFn refOriginal=nullptr;
// 2D5270: thiscall(record, attribute 2, sense 7) RET 8 -> float (ST0): the record's awareness.
using RecordAwareFn=float(__thiscall*)(void*,uint32_t,uint32_t);RecordAwareFn recordOriginal=nullptr;
// 2D46B0 / 2D4730: thiscall(director world+5C, body) RET 4 -> entry +30 target / +5C peak (default 0 / 2).
// 2D47B0: thiscall(director, entry index) RET 4 -> entry +58 state.
using DirectorReadFn=uint32_t(__thiscall*)(void*,uintptr_t);DirectorReadFn targetOriginal=nullptr,stateOriginal=nullptr,peakOriginal=nullptr;
// 31AFE0: thiscall(director) director tick (only caller 335E50): posts message 6 to its listeners when +78.
using DirectorTickFn=void(__thiscall*)(void*);DirectorTickFn directorTickOriginal=nullptr;
constexpr uintptr_t SelectReturn=0x2BCF87;    // after call 0A3D0 at 2BCF82
constexpr uintptr_t AlienRefReturn=0x2BD3E2;  // after call 0128E0 at 2BD3DD (ecx = [alien+34A8])
constexpr uintptr_t AlienAwareReturn=0x2BD3FF;// after call 2D5270 at 2BD3FA
// Monitor read sites (return addresses): NPC_Highest_Awareness_Monitor 09BC60 (target 09BED1, state
// 09BEF1), NPC_Squad_GetAwarenessState 09CCE0 (state 09CEC6), NPC_Squad_GetAwarenessWatermark 09D250 (peak 09D429).
constexpr uintptr_t HighestTargetReturn=0x09BED6,HighestStateReturn=0x09BEF6,SquadStateReturn=0x09CECB,SquadPeakReturn=0x09D42E;
constexpr uint32_t RtpcSlots[4]={0x1AC,0x1B4,0x1BC,0x1C4};
constexpr unsigned MaxRows=64,Kinds=10,Events=32;
constexpr float Positive=1e-4f;

struct Who {bool character=false,player=false,owned=false,npc=false;uint32_t kind=99,leaf=0,parent=0;};
Who Identify(uintptr_t body){
    Who w;if(!body||Word(body)!=base+0xEF5D80)return w;
    const auto profile=Word(body+0x64);if(!profile)return w;
    uint8_t flags[4]{};if(!Copy(profile+0x1C,flags,4))return w;
    w.character=true;w.player=flags[0]!=0;w.owned=flags[3]!=0;w.kind=Word(profile+4);
    w.leaf=Word(body+0x54);w.parent=Word(body+0x58);w.npc=!w.player&&w.leaf&&w.parent&&npc_kind::Generic(w.kind);return w;
}
uintptr_t LocalPlayer(){return npc_position_native::NativePlayer(base,Read);}
uintptr_t CopyBody(){FullPlayerNativeContext c;return FullPlayerCopyContext(c,false)&&c.generation==CharacterSpawnGeneration()?c.body:0;}
uintptr_t SelectedCall(uintptr_t system){__try{return selectedTarget(reinterpret_cast<void*>(system));}__except(EXCEPTION_EXECUTE_HANDLER){return 0;}}
float AwarenessCall(uintptr_t director,uintptr_t player){
    float v=0;__try{v=awarenessOriginal(reinterpret_cast<void*>(director),player);}__except(EXCEPTION_EXECUTE_HANDLER){v=0;}
    return std::isfinite(v)?v:0.0f;
}
// The host's Alien awareness reads (same thread as 2BCEA0's own: the music update).
float RecordAwareCall(uintptr_t record){
    const auto fn=recordOriginal?recordOriginal:reinterpret_cast<RecordAwareFn>(base+0x2D5270);
    float v=0;__try{v=fn(reinterpret_cast<void*>(record),2,7);}__except(EXCEPTION_EXECUTE_HANDLER){v=0;}
    return std::isfinite(v)&&v>0?(v<MaxAwareness?v:MaxAwareness):0.0f;
}
void Release(uintptr_t record){
    __try{auto& count=*reinterpret_cast<int32_t*>(record+0x14);
        if(--count==0){const auto shared=record+0x10;const auto vt=*reinterpret_cast<uintptr_t*>(shared);
            reinterpret_cast<void(__thiscall*)(void*)>(*reinterpret_cast<uintptr_t*>(vt+4))(reinterpret_cast<void*>(shared));}
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
// What 2BD3DD..2BD3FA reads for this Alien: its selected record's awareness.
float SelectedAwareness(uintptr_t system){
    if(!system)return 0;
    const auto fn=refOriginal?refOriginal:reinterpret_cast<RefFn>(base+0x0128E0);
    uintptr_t record=0;__try{fn(reinterpret_cast<void*>(system),&record);}__except(EXCEPTION_EXECUTE_HANDLER){record=0;}
    float v=0;if(record&&Word(record+8))v=RecordAwareCall(record);
    if(record)Release(record);
    return v;
}
// Its awareness of the copy: the copy's record in its sense list (2D57F0: [body+34D4]+C nodes, record +0, next +8).
float CopyRecordAwareness(uintptr_t body,uintptr_t copy){
    const auto senses=Word(body+0x34D4);if(!senses||!copy)return 0;
    uintptr_t node=Word(senses+0xC);
    for(unsigned k=0;node&&k<64;++k,node=Word(node+8)){const auto record=Word(node);
        if(record&&Word(record+0x42C)==copy)return Word(record+8)?RecordAwareCall(record):0.0f;}
    return 0;
}
// The client's answer at 2BD3DD when the host's Alien has a record of the friend: a stand-in that
// 2BCEA0 only tests (+8), hands to 2D5270 (answered below, never read) and releases (+14; the count
// never reaches 0, so +10's vtable is never called). Music thread only.
struct alignas(16) FakeRecord {uint32_t words[16];};
FakeRecord fakeRecord{};uintptr_t fakeVtable[2]{};
void __fastcall FakeRelease(void*,void*){}
uintptr_t FakeArm(){
    fakeVtable[0]=fakeVtable[1]=reinterpret_cast<uintptr_t>(&FakeRelease);
    fakeRecord.words[2]=1;fakeRecord.words[4]=uint32_t(reinterpret_cast<uintptr_t>(fakeVtable));fakeRecord.words[5]=0x40000000;
    return reinterpret_cast<uintptr_t>(&fakeRecord);
}
bool IsFake(const void* record){return record==&fakeRecord;}
Role RoleOf(uintptr_t target,uintptr_t local,uintptr_t copy){
    if(!target)return Role::None;if(target==local)return Role::HostPlayer;if(copy&&target==copy)return Role::ClientPlayer;return Role::Npc;
}
const char* RoleName(Role r){switch(r){case Role::HostPlayer:return "host";case Role::ClientPlayer:return "copy";case Role::Npc:return "npc";default:return "none";}}
const char* AnswerName(Answer a){switch(a){case Answer::Nobody:return "nobody";case Answer::LocalPlayer:return "local";case Answer::HostCopy:return "hostCopy";
    case Answer::NativeNpc:return "nativeNpc";default:return "native";}}

// One 2BCEA0 run, on its own thread (the music update).
struct Row {uintptr_t body=0,system=0;uint32_t kind=99,leaf=0,parent=0;bool owned=false,npc=false;Answer answer=Answer::Native;uintptr_t answerBody=0;
    AlienAnswer alien;};
struct Run {
    bool inside=false,mirror=false,alienMirror=false,hunted=false,huntedNative=false,awarenessSeen=false,awarenessMirrored=false;uintptr_t self=0,local=0;
    uint32_t huntKinds=0,selectCalls=0,selectNativeLocal=0,selectLocal=0,answered=0;float nearest=-1,awareness=0,awarenessNative=0,mirrorAwareness=0;
    uint32_t rtpcCalls[5]{},rtpcNonzero[5]{};float rtpcLast[5]{};uint32_t events[Events]{};
    // The Alien branch (2BD3DD / 2BD3FA): its record read, the answer given, the awareness it played.
    uint32_t alienRefCalls=0,alienAnswered=0;bool alienSeen=false,alienMirrored=false;float alienAware=0,alienFake=0;
    Row rows[MaxRows];unsigned rowCount=0;
};
thread_local Run run;

struct Census {
    uint32_t runs=0,huntRuns=0,huntRunsNative=0,huntByKind[Kinds]{},selectCalls=0,selectNativeLocal=0,selectLocal=0,answered=0,mirrorRuns=0;
    float nearestM=-1;
    uint32_t awarenessCalls=0,awarenessPositive=0,awarenessNativePositive=0,awarenessMirrored=0;float awarenessLast=0,awarenessMax=0,awarenessNativeLast=0;
    uint32_t rtpcCalls[5]{},rtpcNonzero[5]{};float rtpcLast[5]{},rtpcMax[5]{};uint32_t events[Events]{};
    uint32_t state=0,stateChanges=0,alien=0,f1d8Positive=0,f1d4Below=0;float f1d4=1,f1d4Min=1,f1d8=0,f1d8Max=0;uint8_t flagBC=0,flagC4=0;
    // Host: the same two reads for the client's copy.
    uint32_t copyRuns=0,copyHuntRuns=0,copyHuntByKind[Kinds]{},copyAwarePositive=0;float copyAwareLast=0,copyAwareMax=0;
    // The Alien branch: runs in state 1 (nearest Alien, not hidden) / 2 (hidden), the 0128E0 reads at 2BD3DD and
    // the answers given, the awareness 2D5270 returned at 2BD3FA (positive, mirrored, native positive).
    uint32_t alienRuns=0,alienHiddenRuns=0,alienRefCalls=0,alienAnswered=0,alienAwareCalls=0,alienAwarePositive=0,alienAwareMirrored=0;
    float alienAwareLast=0,alienAwareMax=0;
    // Host: its Aliens as the client's music should hear them (AlienAwarenessAnswer of the captured entry).
    uint32_t copyAlienRuns=0,copyAlienSelectedCopy=0,copyAlienSelectedHost=0,copyAlienAwarePositive=0;float copyAlienAwareLast=0,copyAlienAwareMax=0;
} census;
// The awareness monitors' director-entry reads (client): 0 target 2D46B0, 1 state 2D47B0, 2 peak 2D4730.
struct MonitorCensus {
    uint32_t calls[3]{},replica[3]{},answered[3]{},changed[3]{};
    uint32_t stateNative[8]{},stateRead[8]{};     // replica state reads by value (7 = other), before / after the answer
    uint32_t targetLocal=0,targetCopy=0,targetNobody=0,targetNpc=0;
    uint32_t highestTarget=0,highestState=0,squadState=0,squadPeak=0,otherSite=0;
    uint32_t ticks=0,latches=0,latchNoBody=0;uint32_t signature=0;
} monitors;
struct Relay {
    const char* role="off";bool hostArmed=false,clientArmed=false;uint64_t stream=0,authority=0;uint32_t sequence=0;
    State pending;bool pendingReady=false;uint32_t lastCapture=0;
    State last;bool have=false;uint32_t arrivedMs=0;Receiver receiver;
    uint32_t sent=0,sendFailed=0,received=0,accepted=0,rejected=0,older=0,staleRuns=0;const char* lastRefusal="none";
} relay;
// Client evidence: its own replicas' native selection and director entry (what the awareness monitors
// 09BC60/09CCE0/09D250 read: entry +30 target, +58 state), seen in the host's vocabulary.
struct ReplicaRow {uint32_t leaf=0,parent=0,kind=0;Role selected=Role::None,directorTarget=Role::None;uint8_t directorState=NoValue,directorPeak=NoValue;Answer answer=Answer::Native;};
ReplicaRow replicaView[MaxEntries];unsigned replicaCount=0;uint32_t replicaAt=0;
bool MirrorKnob(){return Config::Get().ownershipTensionMirror;}
bool AlienKnob(){return Config::Get().ownershipTensionAlienMirror;}
bool MonitorKnob(){return Config::Get().ownershipAwarenessMonitorMirror;}

// Rows for this run; on the client with a fresh snapshot, the answers.
void Prepare(uintptr_t self){
    run=Run{};run.inside=true;run.self=self;run.local=LocalPlayer();
    const auto world=Word(base+0x12F0C88),chars=world?Word(world+8):0,list=chars?Word(chars+0xD0):0;
    uint32_t count=chars?Word(chars+0xD4):0;if(count>256)count=0;
    State snapshot;bool fresh=false,armed=false;
    const bool joes=MirrorKnob(),aliens=AlienKnob();
    {AcquireSRWLockShared(&lock);armed=relay.clientArmed&&(joes||aliens);
        fresh=armed&&Fresh(relay.have,relay.arrivedMs,GetTickCount());if(fresh)snapshot=relay.last;
        ReleaseSRWLockShared(&lock);}
    if(armed&&!fresh){Lock l;++relay.staleRuns;}
    const auto copy=fresh?CopyBody():0;
    for(uint32_t i=0;i<count&&run.rowCount<MaxRows;++i){
        const auto body=Word(list+i*4);const auto w=Identify(body);if(!w.character||w.player)continue;
        Row r;r.body=body;r.system=Word(body+0x34A8);r.kind=w.kind;r.leaf=w.leaf;r.parent=w.parent;r.owned=w.owned;r.npc=w.npc;
        if(fresh&&joes&&w.npc&&!w.owned&&w.kind!=npc_kind::Alien){
            r.answer=SelectAnswer(true,Find(snapshot,w.leaf,w.parent));
            r.answerBody=r.answer==Answer::LocalPlayer?run.local:r.answer==Answer::HostCopy?copy:0;
        }
        if(fresh&&aliens&&w.npc&&!w.owned&&w.kind==npc_kind::Alien)r.alien=AlienAwarenessAnswer(true,Find(snapshot,w.leaf,w.parent));
        run.rows[run.rowCount++]=r;
    }
    run.mirror=fresh&&joes;run.alienMirror=fresh&&aliens;run.mirrorAwareness=snapshot.awarenessCopy;
}

// Host: who each NPC this process simulates hunts, and the director's
// awareness of the copy (what 2BCEA0 would read for the friend's player).
void CaptureCopyView(){
    bool armed=false;{AcquireSRWLockShared(&lock);armed=relay.hostArmed;ReleaseSRWLockShared(&lock);}
    if(!armed)return;
    const auto now=GetTickCount();{AcquireSRWLockShared(&lock);const bool due=uint32_t(now-relay.lastCapture)>=SendMs/2;ReleaseSRWLockShared(&lock);if(!due)return;}
    const auto copy=CopyBody();if(!copy)return;
    const auto world=Word(base+0x12F0C88),director=world?Word(world+0x5C):0;
    const auto entries=director?Word(director+0x18):0;uint32_t entryCount=director?Word(director+0x1C):0;if(entryCount>256)entryCount=0;
    State s;s.sourceMs=now;uint32_t kinds=0;bool hunted=false;
    unsigned alienRows=0;bool alienCopy=false,alienHost=false;float alienAnswer=0;
    for(unsigned i=0;i<run.rowCount&&s.count<MaxEntries;++i){const auto& r=run.rows[i];
        if(!r.npc||!r.owned)continue;
        Entry e;e.leaf=r.leaf;e.parent=r.parent;
        e.selected=r.system?RoleOf(SelectedCall(r.system),run.local,copy):Role::None;
        const auto alert=Word(r.body+0x34CC);if(alert){const auto level=Word(alert+8);e.alert=level<=MaxAlert?uint8_t(level):NoValue;}
        for(uint32_t k=0;k<entryCount;++k){const auto entry=entries+k*0x6C;if(Word(entry+4)!=r.body)continue;
            const auto state=Word(entry+0x58);e.directorState=state<=MaxDirectorState?uint8_t(state):NoValue;
            const auto peak=Word(entry+0x5C);e.directorPeak=peak<=MaxDirectorState?uint8_t(peak):NoValue;
            e.directorTarget=RoleOf(Word(entry+0x30),run.local,copy);break;}
        if(e.selected==Role::ClientPlayer&&r.kind!=npc_kind::Alien){hunted=true;if(r.kind<Kinds)kinds|=1u<<r.kind;}
        if(r.kind==npc_kind::Alien){
            // The two values 2BCEA0's Alien branch could play for the friend (npc_tension_wire.h AlienAwarenessAnswer).
            e.awareSelected=SelectedAwareness(r.system);e.awareCopy=CopyRecordAwareness(r.body,copy);
            const auto a=AlienAwarenessAnswer(true,&e);++alienRows;
            alienCopy|=e.selected==Role::ClientPlayer;alienHost|=e.selected==Role::HostPlayer;if(a.value>alienAnswer)alienAnswer=a.value;
        }
        if(!Valid(e))continue;
        bool duplicate=false;for(unsigned j=0;j<s.count;++j)duplicate|=s.entries[j].leaf==e.leaf&&s.entries[j].parent==e.parent;
        if(!duplicate)s.entries[s.count++]=e;
    }
    s.awarenessCopy=director?AwarenessCall(director,copy):0.0f;
    if(s.awarenessCopy<0||s.awarenessCopy>MaxAwareness)s.awarenessCopy=0;
    Lock l;relay.pending=s;relay.pendingReady=true;relay.lastCapture=now;
    ++census.copyRuns;if(hunted){++census.copyHuntRuns;for(unsigned k=0;k<Kinds;++k)if(kinds&(1u<<k))++census.copyHuntByKind[k];}
    census.copyAwareLast=s.awarenessCopy;if(s.awarenessCopy>census.copyAwareMax)census.copyAwareMax=s.awarenessCopy;if(s.awarenessCopy>Positive)++census.copyAwarePositive;
    if(alienRows){auto& c=census;++c.copyAlienRuns;if(alienCopy)++c.copyAlienSelectedCopy;if(alienHost)++c.copyAlienSelectedHost;
        c.copyAlienAwareLast=alienAnswer;if(alienAnswer>c.copyAlienAwareMax)c.copyAlienAwareMax=alienAnswer;if(alienAnswer>Positive)++c.copyAlienAwarePositive;}
}

void Flush(uintptr_t self){
    const auto state=Word(self+0x190),alien=Word(self+0x188)?1u:0u;const auto f1d4=Float(self+0x1D4),f1d8=Float(self+0x1D8);
    Lock l;auto& c=census;++c.runs;if(run.mirror)++c.mirrorRuns;
    if(run.hunted){++c.huntRuns;for(unsigned k=0;k<Kinds;++k)if(run.huntKinds&(1u<<k))++c.huntByKind[k];c.nearestM=run.nearest;}
    if(run.huntedNative)++c.huntRunsNative;
    c.selectCalls+=run.selectCalls;c.selectNativeLocal+=run.selectNativeLocal;c.selectLocal+=run.selectLocal;c.answered+=run.answered;
    if(run.awarenessSeen){++c.awarenessCalls;c.awarenessLast=run.awareness;c.awarenessNativeLast=run.awarenessNative;
        if(run.awareness>c.awarenessMax)c.awarenessMax=run.awareness;if(run.awareness>Positive)++c.awarenessPositive;
        if(run.awarenessNative>Positive)++c.awarenessNativePositive;if(run.awarenessMirrored)++c.awarenessMirrored;}
    for(unsigned i=0;i<5;++i){c.rtpcCalls[i]+=run.rtpcCalls[i];c.rtpcNonzero[i]+=run.rtpcNonzero[i];
        if(run.rtpcCalls[i]){c.rtpcLast[i]=run.rtpcLast[i];if(run.rtpcLast[i]>c.rtpcMax[i])c.rtpcMax[i]=run.rtpcLast[i];}}
    for(unsigned i=0;i<Events;++i)c.events[i]+=run.events[i];
    if(state==1)++c.alienRuns;else if(state==2)++c.alienHiddenRuns;
    c.alienRefCalls+=run.alienRefCalls;c.alienAnswered+=run.alienAnswered;
    if(run.alienSeen){++c.alienAwareCalls;c.alienAwareLast=run.alienAware;if(run.alienAware>c.alienAwareMax)c.alienAwareMax=run.alienAware;
        if(run.alienAware>Positive)++c.alienAwarePositive;if(run.alienMirrored)++c.alienAwareMirrored;}
    if(c.runs>1&&state!=c.state)++c.stateChanges;c.state=state;c.alien=alien;
    c.f1d4=f1d4;if(f1d4<c.f1d4Min)c.f1d4Min=f1d4;if(f1d4<1.0f-Positive)++c.f1d4Below;
    c.f1d8=f1d8;if(f1d8>c.f1d8Max)c.f1d8Max=f1d8;if(f1d8>Positive)++c.f1d8Positive;
    c.flagBC=Byte(self+0x1FC);c.flagC4=Byte(self+0x1FD);
}

// Client: its replicas as its own natives see them (at most twice a second).
void CaptureReplicaView(){
    bool armed=false;uint32_t at=0;{AcquireSRWLockShared(&lock);armed=relay.clientArmed;at=replicaAt;ReleaseSRWLockShared(&lock);}
    const auto now=GetTickCount();if(!armed||uint32_t(now-at)<500)return;
    const auto copy=CopyBody();const auto world=Word(base+0x12F0C88),director=world?Word(world+0x5C):0;
    const auto entries=director?Word(director+0x18):0;uint32_t entryCount=director?Word(director+0x1C):0;if(entryCount>256)entryCount=0;
    // The client's own player is the host's "copy"; its copy of the host is the host's player.
    const auto role=[&](uintptr_t target){return !target?Role::None:target==run.local?Role::ClientPlayer:copy&&target==copy?Role::HostPlayer:Role::Npc;};
    ReplicaRow rows[MaxEntries];unsigned n=0;
    for(unsigned i=0;i<run.rowCount&&n<MaxEntries;++i){const auto& r=run.rows[i];if(!r.npc||r.owned)continue;
        ReplicaRow v;v.leaf=r.leaf;v.parent=r.parent;v.kind=r.kind;v.answer=r.answer;v.selected=r.system?role(SelectedCall(r.system)):Role::None;
        for(uint32_t k=0;k<entryCount;++k){const auto entry=entries+k*0x6C;if(Word(entry+4)!=r.body)continue;
            const auto state=Word(entry+0x58);v.directorState=state<=MaxDirectorState?uint8_t(state):NoValue;v.directorTarget=role(Word(entry+0x30));
            const auto peak=Word(entry+0x5C);v.directorPeak=peak<=MaxDirectorState?uint8_t(peak):NoValue;break;}
        rows[n++]=v;}
    Lock l;std::memcpy(replicaView,rows,sizeof(rows));replicaCount=n;replicaAt=now;
}

void __fastcall Tension(void* self,void*){
    const auto at=reinterpret_cast<uintptr_t>(self);
    Prepare(at);
    __try{tensionOriginal(self);}__finally{run.inside=false;}
    Flush(at);
    CaptureCopyView();
    CaptureReplicaView();
}
void __fastcall SetRtpc(void* context,void*,uintptr_t slot,float value,void* object){
    if(run.inside&&run.self){
        unsigned i=4;for(unsigned k=0;k<4;++k)if(slot==run.self+RtpcSlots[k])i=k;
        ++run.rtpcCalls[i];run.rtpcLast[i]=std::isfinite(value)?value:0.0f;if(std::fabs(run.rtpcLast[i])>Positive)++run.rtpcNonzero[i];
    }
    CopyStepsValue(slot,value,reinterpret_cast<uintptr_t>(object));
    rtpcOriginal(context,slot,value,object);
}
uint32_t __fastcall PostEvent(void* context,void*,uint32_t id,void* data,void* object,uint32_t flag){
    if(run.inside)++run.events[id<Events?id:Events-1];
    return eventOriginal(context,id,data,object,flag);
}
float __fastcall Awareness(void* director,void*,uintptr_t player){
    float v=awarenessOriginal(director,player);
    if(run.inside){run.awarenessSeen=true;run.awarenessNative=std::isfinite(v)?v:0.0f;
        if(run.mirror&&player==run.local){v=run.mirrorAwareness;run.awarenessMirrored=true;}
        run.awareness=std::isfinite(v)?v:0.0f;}
    return v;
}
// 0128E0 at 2BD3DD: the Alien branch's selected-record read. Client, fresh snapshot: the host's view of
// the friend (a stand-in record carrying the value, or none). Every other caller: native.
uintptr_t* __fastcall SelectedRef(void* system,void*,uintptr_t* out){
    if(run.inside&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+AlienRefReturn){
        ++run.alienRefCalls;const auto at=reinterpret_cast<uintptr_t>(system);const Row* row=nullptr;
        for(unsigned i=0;i<run.rowCount;++i)if(run.rows[i].system==at){row=&run.rows[i];break;}
        if(run.alienMirror&&row&&row->alien.answer&&out){
            ++run.alienAnswered;
            if(row->alien.record){*out=FakeArm();run.alienFake=row->alien.value;}else *out=0;
            return out;
        }
    }
    return refOriginal(system,out);
}
// 2D5270: the stand-in record answers its value; at 2BD3FA the census records what the music played.
float __fastcall RecordAware(void* record,void*,uint32_t attribute,uint32_t sense){
    float v=0;const bool fake=IsFake(record);
    if(fake)v=run.inside?run.alienFake:0.0f;else v=recordOriginal(record,attribute,sense);
    if(run.inside&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+AlienAwareReturn){
        run.alienSeen=true;run.alienMirrored=fake;run.alienAware=std::isfinite(v)?v:0.0f;}
    return v;
}

// The awareness monitors (client). The host's entry for a held replica, while a snapshot is fresh.
bool MonitorEntry(uintptr_t body,Entry& out){
    if(!body||!MonitorKnob())return false;
    const auto w=Identify(body);if(!w.npc||w.owned||w.kind==npc_kind::Alien)return false;
    bool ok=false;AcquireSRWLockShared(&lock);
    if(relay.clientArmed&&Fresh(relay.have,relay.arrivedMs,GetTickCount()))if(const auto* e=Find(relay.last,w.leaf,w.parent)){out=*e;ok=true;}
    ReleaseSRWLockShared(&lock);return ok;
}
void MonitorSite(uintptr_t ret){
    const auto r=ret-base;auto& m=monitors;
    if(r==HighestTargetReturn)++m.highestTarget;else if(r==HighestStateReturn)++m.highestState;
    else if(r==SquadStateReturn)++m.squadState;else if(r==SquadPeakReturn)++m.squadPeak;else ++m.otherSite;
}
uint32_t MonitorTargetRead(uintptr_t body,uint32_t native,uintptr_t ret){
    Entry e;const bool replica=MonitorEntry(body,e);uint32_t v=native;Answer a=Answer::Native;
    if(replica){
        a=MonitorTarget(true,&e);
        const auto local=LocalPlayer(),copy=CopyBody();
        switch(a){
        case Answer::LocalPlayer:v=local;break;
        case Answer::HostCopy:v=copy;break;
        case Answer::Nobody:v=0;break;
        case Answer::NativeNpc:v=(native&&(native==local||native==copy))?0:native;break;
        default:break;
        }
    }
    Lock l;auto& m=monitors;++m.calls[0];MonitorSite(ret);
    if(replica){++m.replica[0];++m.answered[0];if(v!=native)++m.changed[0];
        if(a==Answer::LocalPlayer)++m.targetLocal;else if(a==Answer::HostCopy)++m.targetCopy;else if(a==Answer::NativeNpc)++m.targetNpc;else ++m.targetNobody;}
    return v;
}
uint32_t MonitorLevelRead(unsigned which,uintptr_t body,uint32_t native,uintptr_t ret){
    Entry e;const bool replica=MonitorEntry(body,e);uint32_t v=native;bool answered=false;
    if(replica)answered=which==1?MonitorState(true,&e,v):MonitorPeak(true,&e,v);
    Lock l;auto& m=monitors;++m.calls[which];MonitorSite(ret);
    if(replica){++m.replica[which];if(answered){++m.answered[which];if(v!=native)++m.changed[which];}
        if(which==1){++m.stateNative[native<7?native:7];++m.stateRead[v<7?v:7];}}
    return v;
}
uint32_t __fastcall DirectorTarget(void* director,void*,uintptr_t body){
    const auto v=targetOriginal(director,body);
    return MonitorTargetRead(body,v,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
uint32_t __fastcall DirectorState(void* director,void*,uintptr_t index){
    const auto v=stateOriginal(director,index);
    const auto at=reinterpret_cast<uintptr_t>(director);const auto count=Word(at+0x1C);
    const auto body=index<count&&count<=256?Word(Word(at+0x18)+index*0x6C+4):0;
    return MonitorLevelRead(1,body,v,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
uint32_t __fastcall DirectorPeak(void* director,void*,uintptr_t body){
    const auto v=peakOriginal(director,body);
    return MonitorLevelRead(2,body,v,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
// 31AFE0 (director thread): the monitors listen for the director's message 6, posted when +78 is set
// (30DE60 sets it with +7C = the changed entry's body). When the host's view of the replicas changes
// (or the snapshot goes stale), name a held replica with an entry and set the latch, as 30DE60 would.
// 31B06F.. then reads that body's kind, its own (native) entry and [body+34A8]+10: a Joe replica with
// a selection system is required.
bool LatchWrite(uintptr_t director,uintptr_t body){
    __try{*reinterpret_cast<volatile uint32_t*>(director+0x7C)=body;*reinterpret_cast<volatile uint8_t*>(director+0x78)=1;return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t latchedSignature=0;   // director thread only
void MonitorLatch(uintptr_t director){
    {Lock l;++monitors.ticks;}
    if(!MonitorKnob()){latchedSignature=0;return;}
    uint32_t signature=0;
    {AcquireSRWLockShared(&lock);signature=MonitorSignature(relay.clientArmed&&Fresh(relay.have,relay.arrivedMs,GetTickCount()),relay.last);
        ReleaseSRWLockShared(&lock);}
    if(signature==latchedSignature)return;
    const auto entries=Word(director+0x18);uint32_t count=Word(director+0x1C);if(count>256)count=0;
    uintptr_t pick=0;
    for(uint32_t k=0;k<count&&!pick;++k){const auto body=Word(entries+k*0x6C+4);const auto w=Identify(body);
        if(w.npc&&!w.owned&&w.kind!=npc_kind::Alien&&(Word(body+0x33C)&0xFFFF)&&Word(body+0x34A8))pick=body;}
    if(!pick){Lock l;++monitors.latchNoBody;return;}   // retried next tick
    if(!LatchWrite(director,pick))return;
    latchedSignature=signature;Lock l;++monitors.latches;monitors.signature=signature;
}
void __fastcall DirectorTick(void* director,void*){
    MonitorLatch(reinterpret_cast<uintptr_t>(director));
    directorTickOriginal(director);
}
}

bool NpcTensionSelectSite(uintptr_t returnAddress){return tensionHook&&returnAddress==base+SelectReturn;}
void* NpcTensionSelected(void* system,void* result){
    if(!run.inside)return result;
    const auto at=reinterpret_cast<uintptr_t>(system);const Row* row=nullptr;
    for(unsigned i=0;i<run.rowCount;++i)if(run.rows[i].system==at){row=&run.rows[i];break;}
    auto out=reinterpret_cast<uintptr_t>(result);
    ++run.selectCalls;if(out&&out==run.local){++run.selectNativeLocal;run.huntedNative=true;}
    if(row&&row->answer!=Answer::Native){out=row->answerBody;++run.answered;}
    if(out&&out==run.local){
        ++run.selectLocal;run.hunted=true;if(row&&row->kind<Kinds)run.huntKinds|=1u<<row->kind;
        if(row){const auto emitter=Word(row->body+0x1320);if(emitter){const float d=Float(emitter+0x38);if(run.nearest<0||d<run.nearest)run.nearest=d;}}
    }
    return reinterpret_cast<void*>(out);
}

void NpcTensionInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto rel=[&](uint32_t call,uint32_t target){return Byte(base+call)==0xE8&&Word(base+call+1)==target-(call+5);};
    // 2BCEA0: push ebp; mov ebp,esp; and esp,-10; push -1; push handler(D2812B); its local player 38BAF0 at
    // 2BCEDF, the selection read 0A3D0 at 2BCF82 (ecx = [edi+34A8]), the awareness 2E0460 at 2BD436, the
    // RTPC sets 455810 at 2BD4A7 (+1BC) / 2BD52F (+1C4), the state post 456920 at 2BD198.
    static const uint8_t tension[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x6A,0xFF,0x68};
    static const uint8_t selectSite[]={0x8B,0x8F,0xA8,0x34,0x00,0x00,0x85,0xC9,0x74,0x2F};
    // 455810: push ebp; mov ebp,esp; mov eax,[ecx]; cmp byte [eax+E5],0 ... ret C at 45584C.
    static const uint8_t rtpc[]={0x55,0x8B,0xEC,0x8B,0x01,0x80,0xB8,0xE5,0x00,0x00,0x00,0x00};
    // 456920: push ebp; mov ebp,esp; push ecx; push esi; mov esi,ecx; mov eax,[esi]; cmp byte [eax+E5],0.
    static const uint8_t post[]={0x55,0x8B,0xEC,0x51,0x56,0x8B,0xF1,0x8B,0x06,0x80,0xB8,0xE5,0x00,0x00,0x00,0x00};
    // 2E0460: push -1; push handler(D289A8); mov eax,fs:[0] ... (only caller 2BD436).
    static const uint8_t aware[]={0x6A,0xFF,0x68};
    static const uint8_t selected[]={0x56,0x57,0x8B,0xF9,0x8B,0x77,0x10};
    const bool shape=Match(0x2BCEA0,tension,sizeof(tension))&&Word(base+0x2BCEA9)==base+0xD2812B&&rel(0x2BCEDF,0x38BAF0)&&
        Match(0x2BCF78,selectSite,sizeof(selectSite))&&rel(0x2BCF82,0x0A3D0)&&rel(0x2BD436,0x2E0460)&&rel(0x2BD4A7,0x455810)&&
        rel(0x2BD52F,0x455810)&&rel(0x2BD198,0x456920)&&Match(0x455810,rtpc,sizeof(rtpc))&&(Word(base+0x45584C)&0xFFFFFF)==0x000CC2u&&
        Match(0x456920,post,sizeof(post))&&Match(0x2E0460,aware,sizeof(aware))&&Word(base+0x2E0463)==base+0xD289A8&&
        MatchOwn(0x0A3D0,selected,sizeof(selected));
    if(shape){
        selectedTarget=reinterpret_cast<SelectedFn>(base+0x0A3D0);
        rtpcHook=HookFunction(reinterpret_cast<void*>(base+0x455810),reinterpret_cast<void*>(&SetRtpc),reinterpret_cast<void**>(&rtpcOriginal));
        eventHook=HookFunction(reinterpret_cast<void*>(base+0x456920),reinterpret_cast<void*>(&PostEvent),reinterpret_cast<void**>(&eventOriginal));
        awarenessHook=HookFunction(reinterpret_cast<void*>(base+0x2E0460),reinterpret_cast<void*>(&Awareness),reinterpret_cast<void**>(&awarenessOriginal));
        if(rtpcHook&&eventHook&&awarenessHook)
            tensionHook=HookFunction(reinterpret_cast<void*>(base+0x2BCEA0),reinterpret_cast<void*>(&Tension),reinterpret_cast<void**>(&tensionOriginal));
    }
    // The Alien branch: 2BD3D0 mov eax,[eax+34A8]; lea ecx,[esp+20]; push ecx; mov ecx,eax; call 0128E0 (2BD3DD);
    // 2BD3F1 cmp [ecx+8],ebx; je; push 7; push 2; call 2D5270 (2BD3FA). 0128E0: push -1; push handler(D1F0B2) (SEH
    // prologue, ~40 callers: answered only at 2BD3DD inside a 2BCEA0 run). 2D5270: mov eax,[esp+8]; mov edx,[esp+4];
    // imul eax,eax,74 (callers 2BD3FA and 2E053C).
    static const uint8_t alienSite[]={0x8B,0x80,0xA8,0x34,0x00,0x00,0x8D,0x4C,0x24,0x20,0x51,0x8B,0xC8};
    static const uint8_t alienAware[]={0x39,0x59,0x08,0x74,0x11,0x6A,0x07,0x6A,0x02};
    static const uint8_t ref[]={0x6A,0xFF,0x68};
    static const uint8_t record[]={0x8B,0x44,0x24,0x08,0x8B,0x54,0x24,0x04,0x6B,0xC0,0x74};
    const bool alienShape=tensionHook&&Match(0x2BD3D0,alienSite,sizeof(alienSite))&&rel(0x2BD3DD,0x0128E0)&&
        Match(0x2BD3F1,alienAware,sizeof(alienAware))&&rel(0x2BD3FA,0x2D5270)&&Match(0x0128E0,ref,sizeof(ref))&&
        Word(base+0x0128E3)==base+0xD1F0B2&&Match(0x2D5270,record,sizeof(record))&&rel(0x2E053C,0x2D5270);
    // Hooked only where they can act or be measured: the knob on, or a twin testbed (its census is the baseline).
    const bool twin=!Config::Get().twinInstance.empty();
    if(alienShape&&(AlienKnob()||twin)){
        recordHook=HookFunction(reinterpret_cast<void*>(base+0x2D5270),reinterpret_cast<void*>(&RecordAware),reinterpret_cast<void**>(&recordOriginal));
        if(recordHook)refHook=HookFunction(reinterpret_cast<void*>(base+0x0128E0),reinterpret_cast<void*>(&SelectedRef),reinterpret_cast<void**>(&refOriginal));
    }
    // The awareness monitors' director-entry readers (only callers: the monitors 09BC60 / 09CCE0 / 09D250):
    // 2D46B0 / 2D4730 scan the 0x6C entries (+18 list, +1C count) for +4 == body and return +30 / +5C
    // (2D46DB mov eax,[eax+esi+30] / 2D475E [..+5C], not found 0 / 2); 2D47B0 returns [+18][index*6C+58].
    // The director tick 31AFE0 (only caller 335E50): push ebx; push esi; push edi; mov esi,ecx; xor edi,edi;
    // cmp [esi+1C],edi; 30DE60 at 31B015; 31B023 cmp byte [esi+78],0; 31B044 mov ecx,[esi+7C]; 31B0A3 [edx+34A8].
    static const uint8_t scan[]={0x8B,0x51,0x1C,0x56,0x33,0xC0,0x57,0x85,0xD2,0x74,0x16,0x8B,0x71,0x18,0x8B,0x7C,0x24,0x0C};
    static const uint8_t targetRead[]={0x6B,0xC0,0x6C,0x8B,0x44,0x30,0x30};
    static const uint8_t peakRead[]={0x6B,0xC0,0x6C,0x8B,0x44,0x30,0x5C};
    static const uint8_t peakDefault[]={0x5F,0xB8,0x02,0x00,0x00,0x00};
    static const uint8_t stateRead[]={0x8B,0x44,0x24,0x04,0x8B,0x49,0x18,0x6B,0xC0,0x6C,0x8B,0x44,0x08,0x58,0xC2,0x04,0x00};
    static const uint8_t tick[]={0x53,0x56,0x57,0x8B,0xF1,0x33,0xFF,0x39,0x7E,0x1C};
    static const uint8_t latch[]={0x80,0x7E,0x78,0x00};
    static const uint8_t latchBody[]={0x8B,0x4E,0x7C};
    static const uint8_t latchSystem[]={0x8B,0x9A,0xA8,0x34,0x00,0x00,0x8B,0x7B,0x10};
    const bool monitorShape=Match(0x2D46B0,scan,sizeof(scan))&&Match(0x2D46D8,targetRead,sizeof(targetRead))&&
        Match(0x2D4730,scan,sizeof(scan))&&Match(0x2D475B,peakRead,sizeof(peakRead))&&Match(0x2D4751,peakDefault,sizeof(peakDefault))&&
        Match(0x2D47B0,stateRead,sizeof(stateRead))&&rel(0x09BED1,0x2D46B0)&&rel(0x09BEF1,0x2D47B0)&&rel(0x09CEC6,0x2D47B0)&&
        rel(0x09D429,0x2D4730)&&Match(0x31AFE0,tick,sizeof(tick))&&rel(0x31B015,0x30DE60)&&Match(0x31B023,latch,sizeof(latch))&&
        Match(0x31B044,latchBody,sizeof(latchBody))&&Match(0x31B0A3,latchSystem,sizeof(latchSystem));
    if(monitorShape&&(MonitorKnob()||twin)){
        targetHook=HookFunction(reinterpret_cast<void*>(base+0x2D46B0),reinterpret_cast<void*>(&DirectorTarget),reinterpret_cast<void**>(&targetOriginal));
        stateHook=HookFunction(reinterpret_cast<void*>(base+0x2D47B0),reinterpret_cast<void*>(&DirectorState),reinterpret_cast<void**>(&stateOriginal));
        peakHook=HookFunction(reinterpret_cast<void*>(base+0x2D4730),reinterpret_cast<void*>(&DirectorPeak),reinterpret_cast<void**>(&peakOriginal));
        if(targetHook&&stateHook&&peakHook)
            directorHook=HookFunction(reinterpret_cast<void*>(base+0x31AFE0),reinterpret_cast<void*>(&DirectorTick),reinterpret_cast<void**>(&directorTickOriginal));
    }
    AIMP_INFO("npc tension: shape=%d music 2BCEA0=%d RTPC 455810=%d event 456920=%d awareness 2E0460=%d",shape,tensionHook,rtpcHook,eventHook,awarenessHook);
    AIMP_INFO("npc tension: alien shape=%d record 2D5270=%d ref 0128E0=%d (tension_alien_mirror=%d); monitor shape=%d target 2D46B0=%d "
              "state 2D47B0=%d peak 2D4730=%d director 31AFE0=%d (awareness_monitor_mirror=%d)",alienShape,recordHook,refHook,AlienKnob(),
              monitorShape,targetHook,stateHook,peakHook,directorHook,MonitorKnob());
}
void NpcTensionReset(){
    Lock l;relay.hostArmed=relay.clientArmed=false;relay.role="off";relay.pendingReady=false;relay.have=false;relay.receiver={};relay.authority=0;
}
void NpcTensionTick(uint64_t authority,const uint64_t* admitted,unsigned count){
    if(!tensionHook)return;
    const auto self=SteamTransport::Get().SelfSteamId();const auto r=FullPlayerRemoteGetSnapshot();
    bool peerAdmitted=false;for(unsigned i=0;i<count;++i)peerAdmitted|=admitted&&admitted[i]&&admitted[i]==r.peerId;
    const bool bound=r.active&&r.bound&&!r.restartRequired&&!r.inputRevoked&&peerAdmitted&&r.generation==CharacterSpawnGeneration();
    State send;bool sending=false;uint64_t peer=0;
    {Lock l;
        if(!authority||!self){relay.hostArmed=relay.clientArmed=false;relay.role="off";relay.pendingReady=false;relay.have=false;return;}
        if(relay.authority!=authority){relay.authority=authority;relay.receiver={};relay.have=false;relay.pendingReady=false;}
        if(authority!=self){relay.role="client";relay.hostArmed=false;relay.pendingReady=false;relay.clientArmed=bound&&r.peerId==authority;
            if(!relay.clientArmed)relay.have=false;return;}
        relay.role="host";relay.clientArmed=false;relay.have=false;relay.hostArmed=bound;
        if(!bound){relay.pendingReady=false;return;}
        if(!relay.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);relay.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        const auto now=GetTickCount();
        if(relay.pendingReady&&uint32_t(now-relay.pending.sourceMs)<StaleMs){
            send=relay.pending;send.stream=relay.stream;send.sequence=++relay.sequence;if(!send.sequence)send.sequence=++relay.sequence;
            sending=true;peer=r.peerId;relay.pendingReady=false;
        }
    }
    if(!sending)return;
    uint8_t bytes[MaxBytes];const auto n=Encode(send,bytes,sizeof(bytes));
    const bool ok=n&&SteamTransport::Get().Send(peer,bytes,n,P2PSend::Unreliable);
    Lock l;if(ok){++relay.sent;relay.last=send;}else ++relay.sendFailed;
}
bool NpcTensionReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||Get(data,4)!=Magic)return false;
    State s;const bool decoded=Decode(data,size,s);const auto now=GetTickCount();
    Lock l;
    if(!decoded){++relay.rejected;relay.lastRefusal="malformed";return true;}
    ++relay.received;
    if(!relay.clientArmed||sender!=relay.authority){++relay.rejected;relay.lastRefusal="not_client_of_sender";return true;}
    if(!relay.receiver.Admit(s)){++relay.older;return true;}
    relay.last=s;relay.have=true;relay.arrivedMs=now;++relay.accepted;
    return true;
}
uint8_t NpcTensionHostAlert(uint32_t leaf,uint32_t parent){
    Lock l;if(!relay.clientArmed||!Fresh(relay.have,relay.arrivedMs,GetTickCount()))return NoValue;
    const auto* e=Find(relay.last,leaf,parent);return e?e->alert:NoValue;
}
std::string NpcTensionJson(){
    std::string out;char row[768];
    Lock l;const auto& c=census;
    const bool fresh=relay.clientArmed&&Fresh(relay.have,relay.arrivedMs,GetTickCount());
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"hooks\":{\"tension\":%s,\"rtpc\":%s,\"event\":%s,\"awareness\":%s},\"role\":\"%s\",\"hostArmed\":%s,\"clientArmed\":%s,"
        "\"mirror\":%s,\"fresh\":%s,\"runs\":%u,\"mirrorRuns\":%u,\"huntRuns\":%u,\"huntRunsNative\":%u,\"nearestM\":%.2f,\"selectCalls\":%u,"
        "\"selectNativeLocal\":%u,\"selectLocal\":%u,\"answered\":%u",
        tensionHook?"true":"false",rtpcHook?"true":"false",eventHook?"true":"false",awarenessHook?"true":"false",relay.role,
        relay.hostArmed?"true":"false",relay.clientArmed?"true":"false",MirrorKnob()?"true":"false",fresh?"true":"false",
        c.runs,c.mirrorRuns,c.huntRuns,c.huntRunsNative,c.nearestM,c.selectCalls,c.selectNativeLocal,c.selectLocal,c.answered);
    out+=row;
    const auto kinds=[&](const char* name,const uint32_t* by){out+=",\"";out+=name;out+="\":{";bool first=true;
        for(unsigned k=0;k<Kinds;++k)if(by[k]){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%u\":%u",first?"":",",k,by[k]);out+=row;first=false;}out+="}";};
    kinds("huntByKind",c.huntByKind);
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"awareness\":{\"calls\":%u,\"positive\":%u,\"nativePositive\":%u,\"mirrored\":%u,\"last\":%.4f,\"max\":%.4f,\"nativeLast\":%.4f}",
        c.awarenessCalls,c.awarenessPositive,c.awarenessNativePositive,c.awarenessMirrored,c.awarenessLast,c.awarenessMax,c.awarenessNativeLast);out+=row;
    out+=",\"rtpc\":{";
    for(unsigned i=0;i<5;++i){
        char name[8];if(i<4)_snprintf_s(name,sizeof(name),_TRUNCATE,"%X",RtpcSlots[i]);else strcpy_s(name,"other");
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":{\"calls\":%u,\"nonzero\":%u,\"last\":%.4f,\"max\":%.4f}",i?",":"",name,c.rtpcCalls[i],c.rtpcNonzero[i],c.rtpcLast[i],c.rtpcMax[i]);out+=row;}
    out+="},\"events\":{";{bool first=true;for(unsigned i=0;i<Events;++i)if(c.events[i]){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%u\":%u",first?"":",",i,c.events[i]);out+=row;first=false;}}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"},\"state\":%u,\"stateChanges\":%u,\"alien\":%u,\"fields\":{\"1D4\":%.4f,\"1D4min\":%.4f,\"1D4below\":%u,\"1D8\":%.4f,\"1D8max\":%.4f,"
        "\"1D8positive\":%u,\"flag1FC\":%u,\"flag1FD\":%u}",c.state,c.stateChanges,c.alien,c.f1d4,c.f1d4Min,c.f1d4Below,c.f1d8,c.f1d8Max,c.f1d8Positive,c.flagBC,c.flagC4);out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"copyView\":{\"runs\":%u,\"huntRuns\":%u,\"awarePositive\":%u,\"awareLast\":%.4f,\"awareMax\":%.4f",
        c.copyRuns,c.copyHuntRuns,c.copyAwarePositive,c.copyAwareLast,c.copyAwareMax);out+=row;
    kinds("huntByKind",c.copyHuntByKind);
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"alien\":{\"runs\":%u,\"selectedCopy\":%u,\"selectedHost\":%u,\"awarePositive\":%u,\"awareLast\":%.4f,\"awareMax\":%.4f}}",
        c.copyAlienRuns,c.copyAlienSelectedCopy,c.copyAlienSelectedHost,c.copyAlienAwarePositive,c.copyAlienAwareLast,c.copyAlienAwareMax);out+=row;
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"alienMirror\":%s,\"alienBranch\":{\"hooks\":{\"ref\":%s,\"record\":%s},\"runs\":%u,\"hiddenRuns\":%u,\"refCalls\":%u,"
        "\"answered\":%u,\"awareCalls\":%u,\"awarePositive\":%u,\"mirrored\":%u,\"awareLast\":%.4f,\"awareMax\":%.4f}",
        AlienKnob()?"true":"false",refHook?"true":"false",recordHook?"true":"false",c.alienRuns,c.alienHiddenRuns,c.alienRefCalls,c.alienAnswered,
        c.alienAwareCalls,c.alienAwarePositive,c.alienAwareMirrored,c.alienAwareLast,c.alienAwareMax);out+=row;
    {const auto& m=monitors;
        _snprintf_s(row,sizeof(row),_TRUNCATE,",\"monitorMirror\":%s,\"monitors\":{\"hooks\":{\"target\":%s,\"state\":%s,\"peak\":%s,\"director\":%s},"
            "\"target\":{\"calls\":%u,\"replica\":%u,\"answered\":%u,\"changed\":%u,\"local\":%u,\"copy\":%u,\"nobody\":%u,\"npc\":%u},"
            "\"state\":{\"calls\":%u,\"replica\":%u,\"answered\":%u,\"changed\":%u},\"peak\":{\"calls\":%u,\"replica\":%u,\"answered\":%u,\"changed\":%u},",
            MonitorKnob()?"true":"false",targetHook?"true":"false",stateHook?"true":"false",peakHook?"true":"false",directorHook?"true":"false",
            m.calls[0],m.replica[0],m.answered[0],m.changed[0],m.targetLocal,m.targetCopy,m.targetNobody,m.targetNpc,
            m.calls[1],m.replica[1],m.answered[1],m.changed[1],m.calls[2],m.replica[2],m.answered[2],m.changed[2]);out+=row;
        const auto hist=[&](const char* name,const uint32_t* by){out+="\"";out+=name;out+="\":{";bool first=true;
            for(unsigned k=0;k<8;++k)if(by[k]){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%u\":%u",first?"":",",k,by[k]);out+=row;first=false;}out+="},";};
        hist("stateNative",m.stateNative);hist("stateRead",m.stateRead);
        _snprintf_s(row,sizeof(row),_TRUNCATE,"\"sites\":{\"highestTarget\":%u,\"highestState\":%u,\"squadState\":%u,\"squadPeak\":%u,\"other\":%u},"
            "\"ticks\":%u,\"latches\":%u,\"latchNoBody\":%u,\"signature\":%u}",m.highestTarget,m.highestState,m.squadState,m.squadPeak,m.otherSite,
            m.ticks,m.latches,m.latchNoBody,m.signature);out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,",\"relay\":{\"sent\":%u,\"sendFailed\":%u,\"received\":%u,\"accepted\":%u,\"rejected\":%u,\"older\":%u,\"staleRuns\":%u,"
        "\"ageMs\":%u,\"awarenessCopy\":%.4f,\"lastRefusal\":\"%s\",\"npcs\":[",relay.sent,relay.sendFailed,relay.received,relay.accepted,relay.rejected,relay.older,relay.staleRuns,
        relay.have?GetTickCount()-relay.arrivedMs:0u,relay.last.awarenessCopy,relay.lastRefusal);out+=row;
    for(unsigned i=0;i<relay.last.count;++i){const auto& e=relay.last.entries[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"leaf\":%u,\"parent\":%u,\"selected\":\"%s\",\"alert\":%d,\"directorState\":%d,\"directorPeak\":%d,"
            "\"directorTarget\":\"%s\",\"answer\":\"%s\",\"awareSelected\":%.4f,\"awareCopy\":%.4f}",
            i?",":"",e.leaf,e.parent,RoleName(e.selected),e.alert==NoValue?-1:int(e.alert),e.directorState==NoValue?-1:int(e.directorState),
            e.directorPeak==NoValue?-1:int(e.directorPeak),RoleName(e.directorTarget),AnswerName(SelectAnswer(true,&e)),e.awareSelected,e.awareCopy);out+=row;}
    out+="]},\"replicas\":[";
    for(unsigned i=0;i<replicaCount;++i){const auto& v=replicaView[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"leaf\":%u,\"parent\":%u,\"kind\":%u,\"selected\":\"%s\",\"answer\":\"%s\",\"directorState\":%d,\"directorPeak\":%d,\"directorTarget\":\"%s\"}",
            i?",":"",v.leaf,v.parent,v.kind,RoleName(v.selected),AnswerName(v.answer),v.directorState==NoValue?-1:int(v.directorState),
            v.directorPeak==NoValue?-1:int(v.directorPeak),RoleName(v.directorTarget));out+=row;}
    out+="]}";
    return out;
}
}
