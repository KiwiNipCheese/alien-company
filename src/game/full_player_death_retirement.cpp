// Native death commitment and terminal outcome sealing precede exact retirement.
#include "game/full_player_death_retirement.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <atomic>

namespace aimp { namespace {
using Update=void(__thiscall*)(void*,const uint32_t*);
using BodyDeath=void(__thiscall*)(void*);
using InputExit=void(__thiscall*)(void*,uintptr_t,uintptr_t);
uintptr_t image=0;
Update original=nullptr;
BodyDeath originalBodyDeath=nullptr;
InputExit originalInputExit=nullptr;
bool attempted=false,installed=false;
SRWLOCK storageLock=SRWLOCK_INIT;
FullPlayerDeathRetirementSnapshot storage;
uint64_t nextSerial=0;
INIT_ONCE executionOnce=INIT_ONCE_STATIC_INIT;CRITICAL_SECTION executionFence;
struct DeathScope {FullPlayerDeathRetirementSnapshot pin;unsigned bodyReturns=0;bool failed=false;};
thread_local DeathScope* deathScope=nullptr;
thread_local unsigned callbackDepth=0;
thread_local unsigned inputExitDepth=0;
struct InputClosure {FullPlayerDeathRetirementSnapshot pin;uint64_t serial=0,entry=0;uint32_t at=0;};
InputClosure inputClosure;
uint64_t nextInputClosure=0;
std::atomic<uint64_t> inputEntry{0};
thread_local const InputClosure* neutralScope=nullptr;
bool Read(uintptr_t at,void* out,size_t bytes){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),bytes);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t result=0;Read(at,&result,4);return result;}
bool Byte(uintptr_t at,uint8_t& value){return Read(at,&value,1);}
bool PutByte(uintptr_t at,uint8_t value){if(!at)return false;
    __try{*reinterpret_cast<uint8_t*>(at)=value;return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Same(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){
    return a.base==b.base&&a.body==b.body&&a.local==b.local&&a.inventory==b.inventory&&
        a.generation==b.generation&&a.id==b.id&&a.localId==b.localId;
}
BOOL CALLBACK InitFence(PINIT_ONCE,void*,void**){InitializeCriticalSection(&executionFence);return TRUE;}
struct Execution {
    CRITICAL_SECTION* lock=nullptr;uintptr_t manager=0;bool valid=false;
    Execution(){if(!image)return;manager=Word(image+0x134EF40);if(!manager)return;
        lock=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(lock);
        if(Word(image+0x134EF40)!=manager)return;
        InitOnceExecuteOnce(&executionOnce,&InitFence,nullptr,nullptr);EnterCriticalSection(&executionFence);valid=true;}
    ~Execution(){if(valid)LeaveCriticalSection(&executionFence);if(lock)LeaveCriticalSection(lock);}
};
bool Globals(const FullPlayerDeathRetirementSnapshot& s){
    return s.owner.base==image&&s.owner.generation==CharacterSpawnGeneration()&&s.manager&&s.pool&&s.world&&
        Word(image+0x134EF40)==s.manager&&Word(image+0x134EF3C)==s.pool&&Word(image+0x12F0C88)==s.world;
}
bool Exact(const FullPlayerDeathRetirementSnapshot& s){
    FullPlayerNativeContext current;
    return Globals(s)&&FullPlayerCopyContext(current,false)&&Same(current,s.owner)&&
        current.base==image&&current.generation==CharacterSpawnGeneration()&&
        Word(current.body)==image+0xEF5D80&&Word(current.body+0x50)==current.id&&
        Word(current.body+0x54)==s.leaf&&Word(current.body+0x58)==s.parent&&
        Word(current.body+0x64)==s.profile&&Word(current.body+0x7C8)==s.link&&
        Word(current.body+0x31C)==s.recognition&&Word(current.body+0x3AD0)==s.service&&
        Word(s.service)==image+0xEB19F0&&Word(s.service+0x24)==current.body;
}
bool Request(const FullPlayerDeathRetirementSnapshot& s){
    const auto body=s.owner.body;
    return s.request&&Word(body+0x2FF4)==s.request&&Word(s.request)==image+0xEB19DC&&
        Word(s.request+0x10)==10&&Word(s.request+0x14)==body+0x2CD0&&Word(s.request+0x1C)==2&&Word(s.request+0xC)!=4;
}
bool DeadBody(const FullPlayerDeathRetirementSnapshot& s){
    uint32_t packed=0;uint8_t complete=0;
    const auto body=s.owner.body;
    return Exact(s)&&Request(s)&&Read(body+0x33C,&packed,4)&&(packed>>16)&&!(packed&65535)&&
        Byte(body+0x28B,complete)&&complete==1&&Word(body+0x1100)==0;
}
bool Dead(const FullPlayerDeathRetirementSnapshot& s){
    uint8_t active=0;const auto body=s.owner.body;
    return DeadBody(s)&&Word(body+0x2F88)==image+0xEF7228&&
        Byte(body+0x2F94,active)&&active&&Word(body+0x2F90)==3&&Word(body+0x2FE4)==3&&
        Word(body+0x2FD0)==image+0x39710;
}
bool Pin(void* self,const uint32_t* descriptor,FullPlayerDeathRetirementSnapshot& out,uint32_t& prior){
    FullPlayerNativeContext c;uint32_t words[2]{};
    if(!FullPlayerCopyContext(c,false)||c.base!=image||c.generation!=CharacterSpawnGeneration()||
       reinterpret_cast<uintptr_t>(self)!=c.body+0x2F88||!Read(reinterpret_cast<uintptr_t>(descriptor),words,sizeof(words))||
       words[0]!=c.body+0x2CD0||words[1]!=words[0]+4||Word(words[0])!=c.body||
       Word(c.body+0x2F88)!=image+0xEF7228||Word(c.body+0x2FD0)!=image+0x39710||
       Word(Word(c.body)+0x84)!=image+0x3BFD80)return false;
    out={};out.owner=c;out.request=Word(c.body+0x2FF4);
    out.leaf=Word(c.body+0x54);out.parent=Word(c.body+0x58);out.profile=Word(c.body+0x64);
    out.link=Word(c.body+0x7C8);out.recognition=Word(c.body+0x31C);out.service=Word(c.body+0x3AD0);
    out.manager=Word(image+0x134EF40);out.pool=Word(image+0x134EF3C);out.world=Word(image+0x12F0C88);
    uint8_t active=0;
    return out.leaf&&out.parent&&out.profile&&out.link&&out.recognition&&out.service&&Exact(out)&&Request(out)&&
        Read(c.body+0x2F90,&prior,4)&&prior<=3&&Byte(c.body+0x2F94,active)&&active;
}
bool SameIdentity(const FullPlayerDeathRetirementSnapshot& a,const FullPlayerDeathRetirementSnapshot& b){
    return Same(a.owner,b.owner)&&a.profile==b.profile&&a.link==b.link&&a.recognition==b.recognition&&
        a.service==b.service&&a.leaf==b.leaf&&a.parent==b.parent&&a.manager==b.manager&&a.pool==b.pool&&a.world==b.world;
}
bool SamePin(const FullPlayerDeathRetirementSnapshot& a,const FullPlayerDeathRetirementSnapshot& b){return SameIdentity(a,b)&&a.request==b.request;}
bool InputStopped(const FullPlayerDeathRetirementSnapshot& s){
    uint8_t active=1;if(!Exact(s)||!Byte(s.owner.body+0x3AD5,active)||active)return false;
    // Original280990 tail-calls27F730; each of18 rows has its active word
    // at service+88+i*2C. Inactive rows may retain unrelated native metadata.
    for(unsigned i=0;i<18;++i){uint32_t value=1;if(!Read(s.service+0x88+i*0x2C,&value,4)||value)return false;}
    return true;
}
void __fastcall InputExited(void* self,void*,uintptr_t body,uintptr_t context){
    if(!FullPlayerCopyOwnsBody(body)){originalInputExit(self,body,context);return;}
    Execution execution;FullPlayerDeathRetirementSnapshot pin;uint8_t active=0;
    const bool own=installed&&execution.valid&&FullPlayerCopyContext(pin.owner,false)&&pin.owner.body==body;
    if(own){pin.leaf=Word(body+0x54);pin.parent=Word(body+0x58);pin.profile=Word(body+0x64);
        pin.link=Word(body+0x7C8);pin.recognition=Word(body+0x31C);pin.service=Word(body+0x3AD0);
        pin.manager=Word(image+0x134EF40);pin.pool=Word(image+0x134EF3C);pin.world=Word(image+0x12F0C88);}
    const auto request=Word(context+0x2C),control=Word(context+0x30);
    const auto entry=inputEntry.load();
    AcquireSRWLockExclusive(&storageLock);inputClosure={};ReleaseSRWLockExclusive(&storageLock);
    const bool eligible=own&&Exact(pin)&&Word(Word(pin.service)+0x58)==image+0x280990&&
        Byte(body+0x3AD5,active)&&active==1&&request&&control&&request==control+0xC&&
        Word(control)==image+0xEC23C0&&Word(control+4)>0&&Word(request)==image+0xEB199C&&
        Word(request+0x10)==6&&Word(request+0x14)==body+0x2CD0;
    AcquireSRWLockExclusive(&storageLock);++storage.inputExitCalls;if(eligible)++storage.inputExitEligible;ReleaseSRWLockExclusive(&storageLock);
    // Preserve the original service shutdown, stop, and both reference drops.
    // No snapshot lock crosses it; the old request may be freed on return.
    ++inputExitDepth;originalInputExit(self,body,context);--inputExitDepth;
    uint32_t retired[2]{1,1};
    if(!eligible||inputEntry.load()!=entry||!InputStopped(pin)||!Read(context+0x2C,retired,sizeof(retired))||retired[0]||retired[1])return;
    AcquireSRWLockExclusive(&storageLock);
    if(inputEntry.load()==entry&&nextInputClosure!=UINT64_MAX)inputClosure={pin,++nextInputClosure,entry,GetTickCount()};
    ReleaseSRWLockExclusive(&storageLock);
}
void NeutralizeStoppedInput(const FullPlayerDeathRetirementSnapshot& s){
    if(inputExitDepth)return;
    InputClosure closure;AcquireSRWLockShared(&storageLock);closure=inputClosure;ReleaseSRWLockShared(&storageLock);
    if(!closure.serial||closure.entry!=inputEntry.load()||!SameIdentity(closure.pin,s)||!Dead(s)||!InputStopped(s))return;
    const auto previous=neutralScope;neutralScope=&closure;
    const auto lease=FullPlayerCopyNeutralizeExitedDeadInput(s.owner,s.service,closure.serial);neutralScope=previous;
    if(!lease)return;
    AcquireSRWLockExclusive(&storageLock);
    if(storage.serial==s.serial&&!storage.failed&&inputClosure.serial==closure.serial&&inputEntry.load()==closure.entry){
        storage.inputExitSerial=closure.serial;storage.inputExitedMs=closure.at;
        if(storage.inputNeutralLease!=lease){storage.inputNeutralLease=lease;storage.inputNeutralMs=GetTickCount();}}
    ReleaseSRWLockExclusive(&storageLock);
}
// [net] death_rejoin. The copy's behaviour is never exited on its death: a local
// player's death ends in a checkpoint reload, so retail has no exit there either
// (307420 never visits
// the dead copy, inputExitSerial 0, its input updates stop at the kill). What a
// host that keeps its world can observe instead: native DEAD is stable and
// 282830 has not visited the copy's input service for kQuietInputMs. The private
// input is then neutralized under the input phase drain and that lease, like an
// ordinary neutral update's, permits the sealed dead copy's destroy.
constexpr uint32_t kQuietInputMs=1000;
// A copy killed inside a paired encounter (a Joe's strangle: twin attack, and every earlier `attack` run's host end state
// "sealed_waiting_native_death") never starts its native death: its paired break
// action (EAE4B8) stays current and the death phase (38AE0) never visits it. With
// [net] death_rejoin such a copy, sealed and dead this long with no death phase
// visit, is retired like a living copy (the native release frees its weapon).
constexpr uint32_t kUnstartedDeathMs=10000;
bool UnstartedDead(const FullPlayerDeathRetirementSnapshot& s,uint32_t now){
    return Config::Get().deathRejoin&&s.serial&&s.sealed&&s.sealedMs&&!s.request&&!s.visits&&!s.completed&&!s.failed&&
        !s.dispatching&&!s.dispatched&&!s.consumedCoreSerial&&uint32_t(now-s.sealedMs)>=kUnstartedDeathMs&&
        Exact(s)&&!(Word(s.owner.body+0x33C)&65535);
}
struct InputQuiet {FullPlayerDeathRetirementSnapshot pin;uint64_t entry=0;bool unstarted=false;};
thread_local const InputQuiet* quietScope=nullptr;
bool QuietBody(const InputQuiet& q){return q.unstarted?UnstartedDead(q.pin,GetTickCount()):Dead(q.pin);}
// Returns the neutral lease once the copy's input service has been unvisited for
// kQuietInputMs (0 while waiting or refused).
uint32_t NeutralizeQuietInput(const FullPlayerDeathRetirementSnapshot& s,bool unstarted){
    if(inputExitDepth||!Config::Get().deathRejoin)return 0;
    const auto entry=inputEntry.load();const auto now=GetTickCount();bool quiet=false,first=false;
    AcquireSRWLockExclusive(&storageLock);
    if(storage.serial==s.serial&&!storage.failed&&!storage.dispatched){
        if(!storage.inputQuietSinceMs||storage.inputQuietEntry!=entry){storage.inputQuietEntry=entry;storage.inputQuietSinceMs=now?now:1;storage.inputQuiet=false;}
        else if(uint32_t(now-storage.inputQuietSinceMs)>=kQuietInputMs){first=!storage.inputQuiet;storage.inputQuiet=quiet=true;}
    }
    ReleaseSRWLockExclusive(&storageLock);
    InputQuiet scope;scope.pin=s;scope.entry=entry;scope.unstarted=unstarted;
    if(!quiet||!QuietBody(scope))return 0;
    const auto previous=quietScope;quietScope=&scope;
    const char* why="";
    const auto lease=FullPlayerCopyNeutralizeQuietDeadInput(s.owner,s.service,entry,&why);quietScope=previous;
    static const char* lastWhy=nullptr;
    if(first||why!=lastWhy){lastWhy=why;uint8_t active=0;Byte(s.owner.body+0x3AD5,active);
        AIMP_INFO("full-player death retirement: dead copy id=%u input unvisited %u ms since %s (behaviour active=%u exits=%u/%u); neutral lease=%u (%s)",
            s.owner.id,kQuietInputMs,unstarted?"its unstarted death was sealed":"stable DEAD",unsigned(active),s.inputExitEligible,s.inputExitCalls,lease,why);}
    if(!lease)return 0;
    AcquireSRWLockExclusive(&storageLock);
    if(storage.serial==s.serial&&!storage.failed&&inputEntry.load()==entry&&storage.inputNeutralLease!=lease){
        storage.inputNeutralLease=lease;storage.inputNeutralMs=GetTickCount();}
    ReleaseSRWLockExclusive(&storageLock);
    return lease;
}void __fastcall BodyDied(void* self,void*){
    auto* scope=deathScope;
    if(!scope||reinterpret_cast<uintptr_t>(self)!=scope->pin.owner.body){
        deathScope=nullptr;++callbackDepth;originalBodyDeath(self);--callbackDepth;deathScope=scope;return;
    }
    Execution execution;
    //39710 calls Character VT84 at39912/return39914. That3BFD80
    // implementation calls3B88F0 at3BFD86: immediate return is3BFD8B.
    const bool eligible=execution.valid&&scope&&reinterpret_cast<uintptr_t>(self)==scope->pin.owner.body&&
        reinterpret_cast<uintptr_t>(_ReturnAddress())==image+0x3BFD8B&&Exact(scope->pin)&&Request(scope->pin);
    // 3B88F0 releases a dying character's weapon controller (+1100: detach at
    // +1528/+152C, free, zero) unless the body has a recognized input block
    // (+31C with byte +48 set: 3B89D2..3B89DF), i.e. a player. The copy has its
    // own private recognition block (byte 1), so its controller stayed and
    // DeadBody (+1100 == 0) refused every remote death (weapon=<controller>). For the copy's body death
    // only, present it as the non-player character it is, then restore the byte.
    const auto recognitionBlock=eligible&&Config::Get().deathRejoin?Word(scope->pin.owner.body+0x31C):0;uint8_t recognized=0;
    const bool unrecognize=recognitionBlock&&recognitionBlock==scope->pin.recognition&&Byte(recognitionBlock+0x48,recognized)&&recognized&&
        PutByte(recognitionBlock+0x48,0);
    ++callbackDepth;originalBodyDeath(self);--callbackDepth;
    if(unrecognize)PutByte(recognitionBlock+0x48,recognized);
    if(eligible){if(++scope->bodyReturns!=1||!DeadBody(scope->pin)){scope->failed=true;
        uint32_t packed=0;uint8_t complete=0;const auto body=scope->pin.owner.body;
        Read(body+0x33C,&packed,4);Byte(body+0x28B,complete);
        AIMP_WARN("full-player death retirement: body death returned without a dead unarmed body: returns=%u exact=%u request=%u health=%08X complete=%u weapon=%08X",
            scope->bodyReturns,unsigned(Exact(scope->pin)),unsigned(Request(scope->pin)),packed,unsigned(complete),Word(body+0x1100));}}
}
void __fastcall Updated(void* self,void*,const uint32_t* descriptor){
    const auto subject=reinterpret_cast<uintptr_t>(self);
    if(callbackDepth||subject<0x2F88||!FullPlayerCopyOwnsBody(subject-0x2F88)){
        auto* previous=deathScope;deathScope=nullptr;++callbackDepth;original(self,descriptor);--callbackDepth;deathScope=previous;return;
    }
    Execution execution;FullPlayerDeathRetirementSnapshot before;uint32_t prior=0;
    bool eligible=execution.valid&&!callbackDepth&&Pin(self,descriptor,before,prior);
    if(eligible){AcquireSRWLockExclusive(&storageLock);
        if(!storage.owner.body||storage.consumedCoreSerial){
            if(nextSerial==UINT64_MAX)eligible=false;
            else{storage=before;storage.serial=++nextSerial;storage.installed=installed;storage.reason="waiting_native_dead_transition";}}
        else if(!storage.request&&storage.sealed&&SameIdentity(storage,before))storage.request=before.request;
        else if(!SamePin(storage,before)){storage.failed=true;storage.stable=false;storage.reason="death_phase_incarnation_changed";eligible=false;}
        if(eligible){before.serial=storage.serial;eligible=!storage.failed&&!storage.dispatched;}
        ReleaseSRWLockExclusive(&storageLock);}
    DeathScope scope;scope.pin=before;auto* previous=deathScope;deathScope=eligible?&scope:nullptr;
    ++callbackDepth;original(self,descriptor);--callbackDepth;deathScope=previous;
    if(!eligible)return;
    const bool exact=Exact(before)&&Request(before),dead=exact&&Dead(before);
    const bool committedDead=exact&&Word(before.owner.body+0x2F90)==3;
    AcquireSRWLockExclusive(&storageLock);
    if(storage.serial==before.serial){
        ++storage.visits;
        if(!exact||scope.failed||(prior==3&&scope.bodyReturns)){storage.failed=true;storage.stable=false;storage.reason="death_phase_identity_changed";
            // Which part (a host retiring a dead copy saw this and could never reuse its contexts).
            FullPlayerNativeContext current;const bool context=FullPlayerCopyContext(current,false);
            const unsigned mask=(Globals(before)?0:1)|(context?0:2)|(context&&Same(current,before.owner)?0:4)|
                (Word(before.owner.body+0x54)==before.leaf?0:8)|(Word(before.owner.body+0x58)==before.parent?0:16)|
                (Word(before.owner.body+0x64)==before.profile?0:32)|(Word(before.owner.body+0x7C8)==before.link?0:64)|
                (Word(before.owner.body+0x31C)==before.recognition?0:128)|(Word(before.owner.body+0x3AD0)==before.service?0:256)|
                (Request(before)?0:512)|(scope.failed?1024:0)|(prior==3&&scope.bodyReturns?2048:0);
            AIMP_WARN("full-player death retirement: death phase identity changed mask=%03X prior=%u bodyReturns=%u (1 globals,2 context,4 owner,8 leaf,10 parent,20 profile,40 link,80 recognition,100 service,200 request,400 scope,800 repeat)",
                mask,prior,scope.bodyReturns);}
        // Only the observed native transition establishes completion. A first
        // poll of an already-dead body does not manufacture an original return.
        else if(!storage.failed&&prior!=3&&committedDead){
            if(!dead||scope.bodyReturns!=1||storage.completed){storage.failed=true;storage.reason="native_death_body_return_missing_or_repeated";}
            else{storage.completed=true;++storage.transitions;storage.bodyReturns=scope.bodyReturns;
                storage.completedMs=GetTickCount();storage.reason="native_dead_state_original_return";}
        }else if(!storage.failed&&prior==3&&dead&&storage.completed&&!scope.bodyReturns){
            storage.stable=true;storage.stableMs=GetTickCount();if(!storage.firstStableMs)storage.firstStableMs=storage.stableMs;
            storage.reason="native_dead_stable_phase_returned";
        }
    }
    ReleaseSRWLockExclusive(&storageLock);
    const auto current=FullPlayerDeathRetirementRead();
    if(current.serial==before.serial&&current.completed&&current.stable&&!current.failed&&!current.dispatched){
        NeutralizeStoppedInput(current);
        if(!current.inputExitSerial)NeutralizeQuietInput(current,false);
    }
}
bool SameSeal(const FullPlayerDeathSeal& a,const FullPlayerDeathSeal& b){return a.kind==b.kind&&a.peer==b.peer&&a.epoch==b.epoch&&
    a.generation==b.generation&&a.revision[0]==b.revision[0]&&a.revision[1]==b.revision[1]&&a.remoteLane==b.remoteLane;}
bool SealValid(const FullPlayerDeathSeal& s){
    if(s.kind==FullPlayerDeathSealKind::HostRetiredPeer)return s.peer&&s.epoch&&s.generation&&!s.revision[0]&&!s.revision[1]&&!s.remoteLane;
    if(!s.peer||!s.epoch||!s.generation||!s.revision[0]||s.remoteLane>1)return false;
    if(s.kind==FullPlayerDeathSealKind::OfflineNativeApplied)return !s.revision[1]&&s.remoteLane==0;
    return s.revision[1]&&(((s.kind==FullPlayerDeathSealKind::HostAcknowledged||s.kind==FullPlayerDeathSealKind::OfflineHostCaptured)&&s.remoteLane==1)||
        (s.kind==FullPlayerDeathSealKind::ClientSealed&&s.remoteLane==0));
}
}
bool FullPlayerDeathRetirementInstall(uintptr_t base){
    if(attempted)return installed&&base==image;
    attempted=true;image=base;
    const uint8_t expected[]={0x53,0x8B,0x5C,0x24,0x08,0x56,0x57,0x8B,0x3B};uint8_t actual[16]{};
    uint8_t body[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};
    uint8_t exit[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};
    const auto handler=uint32_t(base+0xD32E48);std::memcpy(body+3,&handler,4);
    const auto exitHandler=uint32_t(base+0xD29758);std::memcpy(exit+3,&exitHandler,4);
    if(!base||!Read(base+0x38AE0,actual,sizeof(expected))||std::memcmp(actual,expected,sizeof(expected))||
       !Read(base+0x3B88F0,actual,sizeof(body))||std::memcmp(actual,body,sizeof(body))||
       !Read(base+0x307420,actual,sizeof(exit))||std::memcmp(actual,exit,sizeof(exit)))return false;
    installed=HookFunction(reinterpret_cast<void*>(base+0x38AE0),reinterpret_cast<void*>(&Updated),reinterpret_cast<void**>(&original))&&
        HookFunction(reinterpret_cast<void*>(base+0x3B88F0),reinterpret_cast<void*>(&BodyDied),reinterpret_cast<void**>(&originalBodyDeath))&&
        HookFunction(reinterpret_cast<void*>(base+0x307420),reinterpret_cast<void*>(&InputExited),reinterpret_cast<void**>(&originalInputExit));
    AcquireSRWLockExclusive(&storageLock);storage.installed=installed;ReleaseSRWLockExclusive(&storageLock);return installed;
}
FullPlayerDeathRetirementSnapshot FullPlayerDeathRetirementRead(){
    AcquireSRWLockShared(&storageLock);const auto out=storage;ReleaseSRWLockShared(&storageLock);return out;
}
bool FullPlayerDeathRetirementReady(const FullPlayerNativeContext& owner){
    Execution execution;const auto s=FullPlayerDeathRetirementRead();
    return execution.valid&&!callbackDepth&&!inputExitDepth&&s.installed&&s.completed&&s.stable&&s.sealed&&!s.failed&&!s.dispatched&&
        !s.dispatching&&!s.consumedCoreSerial&&Same(s.owner,owner)&&Dead(s);
}
bool FullPlayerDeathRetirementSeal(const FullPlayerNativeContext& owner,const FullPlayerDeathSeal& seal){
    Execution execution;if(!execution.valid||callbackDepth||!installed||!SealValid(seal)||owner.generation!=seal.generation)return false;
    const auto remote=FullPlayerRemoteGetSnapshot();
    FullPlayerDeathRetirementSnapshot pin;pin.owner=owner;
    pin.leaf=Word(owner.body+0x54);pin.parent=Word(owner.body+0x58);pin.profile=Word(owner.body+0x64);pin.link=Word(owner.body+0x7C8);
    pin.recognition=Word(owner.body+0x31C);pin.service=Word(owner.body+0x3AD0);
    pin.manager=Word(image+0x134EF40);pin.pool=Word(image+0x134EF3C);pin.world=Word(image+0x12F0C88);
    if(!pin.leaf||!pin.parent||!pin.profile||!pin.link||!pin.recognition||!pin.service||!Exact(pin)||
       remote.peerId!=seal.peer||remote.epoch!=seal.epoch||remote.generation!=seal.generation||!remote.bound||!remote.verified||
       (Word(owner.body+0x33C)&65535))return false;
    // A reliable terminal seal may precede the next native death update. Keep
    // only exact lifetime/protocol evidence here; no callback completion is
    // inferred. The first real update later pins its own native request.
    AcquireSRWLockExclusive(&storageLock);
    if((!storage.owner.body||storage.consumedCoreSerial)&&nextSerial!=UINT64_MAX){
        storage=pin;storage.serial=++nextSerial;storage.installed=installed;storage.reason="sealed_waiting_native_death";}
    const bool accepted=storage.serial&&!storage.failed&&!storage.consumedCoreSerial&&SameIdentity(storage,pin)&&
        (!storage.sealed||SameSeal(storage.seal,seal));
    if(accepted){if(!storage.sealed)storage.sealedMs=GetTickCount()?GetTickCount():1;storage.seal=seal;storage.sealed=true;}ReleaseSRWLockExclusive(&storageLock);return accepted;
}
bool FullPlayerDeathRetirementTryDispatch(const FullPlayerNativeContext& owner,FullPlayerDeathRetirementDispatch dispatch,void* opaque){
    Execution execution;if(!execution.valid||!dispatch||!FullPlayerDeathRetirementReady(owner))return false;
    const auto s=FullPlayerDeathRetirementRead();AcquireSRWLockExclusive(&storageLock);storage.dispatching=true;ReleaseSRWLockExclusive(&storageLock);
    const bool result=dispatch(owner,opaque);
    // Native dispatch can synchronously destroy the body. Never read it here.
    AcquireSRWLockExclusive(&storageLock);if(storage.serial==s.serial){storage.dispatching=false;
        if(result){storage.dispatched=true;storage.reason="sealed_dead_native_destroy_dispatched";}}
    ReleaseSRWLockExclusive(&storageLock);return result;
}
bool FullPlayerDeathRetirementConsumed(const FullPlayerRetirementReceipt& receipt){
    Execution execution;if(!execution.valid||callbackDepth)return false;
    const auto s=FullPlayerDeathRetirementRead();if(!s.owner.body||s.consumedCoreSerial)return true;
    const auto core=FullPlayerRetirementRead();
    if(!s.dispatched||s.dispatching||s.failed||!Same(s.owner,receipt.owner)||!receipt.serial||
       core.active||core.failed||core.consumedSerial!=receipt.serial||core.receipt.serial!=receipt.serial||
       !Same(core.receipt.owner,receipt.owner)||!core.receipt.bodyDestroyed||!core.receipt.executorDestroyed||
       !core.receipt.serviceDestroyed||!core.receipt.inventoryReset||!core.receipt.inputDestroyed||!Globals(s))return false;
    AcquireSRWLockExclusive(&storageLock);if(storage.serial==s.serial){storage.consumedCoreSerial=receipt.serial;storage.reason="sealed_dead_retirement_consumed";}
    ReleaseSRWLockExclusive(&storageLock);return true;
}
bool FullPlayerDeathRetirementStartOver(){
    Execution execution;if(!execution.valid||callbackDepth||inputExitDepth||deathScope||neutralScope||quietScope)return false;
    AcquireSRWLockExclusive(&storageLock);
    const bool free=!storage.dispatching;
    if(free){storage={};storage.installed=installed;storage.reason="started_over";inputClosure={};}
    ReleaseSRWLockExclusive(&storageLock);return free;
}
bool FullPlayerDeathRetirementAllowsConstruction(){
    Execution execution;const auto s=FullPlayerDeathRetirementRead();
    return execution.valid&&installed&&!callbackDepth&&!inputExitDepth&&!s.dispatching&&!s.failed&&(!s.owner.body||s.consumedCoreSerial);
}
void FullPlayerDeathRetirementInputEntered(uintptr_t service){
    const auto body=Word(service+0x24);
    if(FullPlayerCopyOwnsBody(body)&&Word(body+0x3AD0)==service&&Word(service)==image+0xEB19F0)++inputEntry;
}
bool FullPlayerDeathRetirementInputExitCurrent(const FullPlayerNativeContext& owner,uintptr_t service,uint64_t serial){
    const auto* s=neutralScope;
    return installed&&s&&s->serial==serial&&s->entry==inputEntry.load()&&Same(s->pin.owner,owner)&&s->pin.service==service&&
        InputStopped(s->pin);
}
bool FullPlayerDeathRetirementInputQuietCurrent(const FullPlayerNativeContext& owner,uintptr_t service,uint64_t entry){
    const auto* s=quietScope;
    return installed&&Config::Get().deathRejoin&&s&&s->entry==entry&&inputEntry.load()==entry&&Same(s->pin.owner,owner)&&
        s->pin.service==service&&QuietBody(*s);
}
bool FullPlayerDeathRetirementQuietUnstarted(){return quietScope&&quietScope->unstarted;}
bool FullPlayerDeathRetirementUnstartedStalled(){
    Execution execution;return execution.valid&&!callbackDepth&&UnstartedDead(FullPlayerDeathRetirementRead(),GetTickCount());
}
bool FullPlayerDeathRetirementTryDispatchUnstarted(const FullPlayerNativeContext& owner,FullPlayerDeathRetirementDispatch dispatch,void* opaque){
    Execution execution;if(!execution.valid||callbackDepth||inputExitDepth||!dispatch||!installed)return false;
    const auto s=FullPlayerDeathRetirementRead();
    if(!Same(s.owner,owner)||!UnstartedDead(s,GetTickCount()))return false;
    if(!NeutralizeQuietInput(s,true))return false;
    AcquireSRWLockExclusive(&storageLock);storage.dispatching=true;ReleaseSRWLockExclusive(&storageLock);
    const bool result=dispatch(owner,opaque);
    // Native dispatch can synchronously destroy the body. Never read it here.
    AcquireSRWLockExclusive(&storageLock);if(storage.serial==s.serial){storage.dispatching=false;
        if(result){storage.dispatched=true;storage.reason="sealed_unstarted_death_native_destroy_dispatched";}}
    ReleaseSRWLockExclusive(&storageLock);
    if(result)AIMP_INFO("full-player death retirement: dead copy id=%u never started its native death; retired as a living copy",owner.id);
    return result;
}
}
