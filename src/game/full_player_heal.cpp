#include "game/full_player_heal.h"
#include "game/full_player_equipment.h"
#include "game/full_player_held.h"
#include "game/full_player_copy.h"
#include "game/native_health_sync.h"
#include "game/character_spawn.h"
#include "net/session_timeouts.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <cmath>
#include <atomic>
#include <algorithm>

namespace aimp { namespace {
// Retail SHA256 dde66521798aae8c39ed4e7a3400f561fcecfff83619d1426b9e0cedf5819a90.
// Only the shipped small_medikit Health subclass is supported. Native use,
// percentage calculation, clamp, Heal callback and inventory debit stay native.
uintptr_t base=0;bool installed=false,attempted=false;
std::atomic<uintptr_t> retainedInventory{0},retainedBody{0},retainedMedicalItem{0};
std::atomic<uint64_t> dispatchLease{0};
SRWLOCK lock=SRWLOCK_INIT;
using Use=void(__thiscall*)(void*);
using HealthUse=bool(__thiscall*)(void*,uintptr_t);
using Heal=void(__thiscall*)(void*,uint32_t);
using Recipe=uintptr_t(__thiscall*)(void*,const char*);
Use originalUse=nullptr;HealthUse originalHealthUse=nullptr;Heal originalHeal=nullptr;
Recipe nativeRecipe=nullptr;
uintptr_t originalRecipeBranch=0,originalNoticeBranch=0,recipeBase=0,recipeUpgrade=0,noticeDone=0;
struct Source {bool enabled=false;uint32_t generation=0,revision=0,head=0,count=0;
    uintptr_t body=0;uint32_t id=0,link=0;FullPlayerHealEvent events[16]{};FullPlayerEquipmentState equipment[16]{};} source;
struct Receiver {FullPlayerHealEvent event{};FullPlayerNativeContext owner{};
    uint64_t peer=0,epoch=0,serial=0;uint32_t received=0,admitted=0;bool active=false,authoritative=false;} receiver;
FullPlayerHealSnapshot status;
uint64_t serial=0;
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t out=0;Copy(at,&out,4);return out;}
bool Signature(uintptr_t at,const uint8_t* bytes,size_t n){uint8_t got[32]{};return n<=sizeof(got)&&Copy(base+at,got,n)&&!std::memcmp(got,bytes,n);}
struct Execution {CRITICAL_SECTION* section=nullptr;uintptr_t manager=0;bool valid=false;
    Execution(){if(!base||!(manager=Word(base+0x134EF40)))return;section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
        EnterCriticalSection(section);valid=Word(base+0x134EF40)==manager;}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
// Nothing here ends the session (net/feature_recovery.h). Every native call below is made only under an exact pin of
// body, inventory and item, so a use that does not fit writes nothing; it is passed over and the next equipment sets the counts.
constexpr uint32_t kUseMs=20000;              // what a use may wait for its equipment and input before it is passed over
std::atomic<bool> twinFail{false};
void SourceMissed(const char* reason){AcquireSRWLockExclusive(&lock);++status.sourceMissed;status.reason=reason;ReleaseSRWLockExclusive(&lock);
    AIMP_WARN("native medical: this player's medkit use is not told to the partner: %s",reason);}
// The medkit's own share of the maximum (50 %, 75 % with the better recipe), through the native commit that also sets a joining
// friend's health; that checks the body itself and takes it in its own actor phase.
const char* GiveHealth(uintptr_t body,uint32_t recipeLevel){const auto packed=Word(body+0x33C),hp=packed&65535u,maximum=packed>>16;
    if(!hp||!maximum)return "dead";if(hp>=maximum)return "full";
    return NativePlayerHealthSeedCopy((std::min)(maximum,hp+maximum*(recipeLevel>1?75u:50u)/100u),maximum);}
void PassOver(const Receiver& r,const char* reason,bool health){
    AcquireSRWLockExclusive(&lock);const bool ours=receiver.serial==r.serial&&status.revision==r.event.revision;
    if(ours){++status.softFailures;status.pending=false;status.appliedRevision=r.event.revision;status.reason=reason;receiver.active=false;++serial;dispatchLease=0;}
    ReleaseSRWLockExclusive(&lock);if(!ours)return;
    const char* given=health&&r.authoritative?GiveHealth(r.owner.body,r.event.recipeLevel):"not_ours_to_give";
    AIMP_WARN("native medical: the copy does not repeat medkit use %u: %s; passed over (health: %s)",r.event.revision,reason,given);}
uintptr_t Local(){const auto world=Word(base+0x12F0C88),list=Word(world+8);
    return list&&Word(list+0x84)?Word(Word(list+0x80)):0;}
bool Same(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){return a.base==b.base&&a.body==b.body&&a.id==b.id&&
    a.local==b.local&&a.localId==b.localId&&a.inventory==b.inventory&&a.generation==b.generation;}
struct Pin {uintptr_t body=0,inventory=0,item=0,world=0,manager=0;uint32_t generation=0,id=0,leaf=0,parent=0,link=0,key=0;};
bool MedicalItem(uintptr_t item){char name[15]{};return item&&Word(item)==base+0xEF4050&&Word(item+0xC)==7&&
    Word(item+0x14)&&Word(item+0x1C)==6&&Copy(Word(item+8),name,sizeof(name))&&!std::strcmp(name,"small_medikit")&&
    (Word(item+0x78)&65535)==50&&(Word(item+0x78)>>16)==75;}
bool Exact(const Pin& p){return p.body&&p.id&&p.generation==CharacterSpawnGeneration()&&Word(base+0x12F0C88)==p.world&&
    Word(base+0x134EF40)==p.manager&&Word(p.body)==base+0xEF5D80&&Word(p.body+0x50)==p.id&&Word(p.body+0x54)==p.leaf&&
    Word(p.body+0x58)==p.parent&&Word(p.body+0x7C8)==p.link&&Word(p.body+0x344)==p.body&&
    Word(p.inventory+0x3BC0)==p.body&&MedicalItem(p.item)&&Word(p.item+0x14)==p.key;}
bool PinActor(uintptr_t body,uintptr_t inventory,uintptr_t item,Pin& p){p={body,inventory,item,Word(base+0x12F0C88),Word(base+0x134EF40),
    CharacterSpawnGeneration(),Word(body+0x50),Word(body+0x54),Word(body+0x58),Word(body+0x7C8),Word(item+0x14)};
    return p.world&&p.manager&&p.leaf&&p.parent&&p.link&&Exact(p);}
bool Count(const Pin& p,uint32_t& count){count=0;unsigned matches=0;
    for(unsigned i=0;i<34;++i){const auto row=p.inventory+0x68+i*20;if(Word(row)!=p.item)continue;
        if(++matches!=1||Word(p.item+0x4C)!=row)return false;count=Word(row+8);if(!count||count>6)return false;}
    return matches?true:Word(p.item+0x4C)==0;}
bool Lifetime(const Receiver& r){FullPlayerNativeContext now;const auto remote=FullPlayerRemoteGetSnapshot();
    return r.active&&FullPlayerCopyContext(now)&&Same(now,r.owner)&&remote.active&&remote.bound&&remote.verified&&
        !remote.restartRequired&&remote.peerId==r.peer&&remote.epoch==r.epoch&&
        remote.generation==r.owner.generation&&remote.actorId==r.owner.id;}
bool Current(const Receiver& r){const auto remote=FullPlayerRemoteGetSnapshot();
    // No physical baseline is asked for: the copy may be in the use's own animation already (its owner's button came first).
    return Lifetime(r)&&!remote.pairedHeld&&!remote.scriptedHeld;}
struct Scope {Pin pin;FullPlayerNativeContext owner{};bool remote=false,authoritative=false,healthVisited=false,healVisited=false,commitVisited=false;
    uint32_t recipeLevel=0,beforeHealth=0,expectedHealth=0,amount=0;uint64_t lease=0;const char* fault=nullptr;};
thread_local Scope* scope=nullptr;
bool ScopeExact(){return scope&&(!scope->remote||(scope->lease&&dispatchLease.load()==scope->lease))&&Exact(scope->pin);}
bool RecipeLevel(uint32_t& level){level=0;const auto catalog=Word(Word(base+0x12F0C88)+0x40);
    if(!catalog||Word(catalog)!=base+0xEF3EA4||!nativeRecipe)return false;
    const auto recipe=nativeRecipe(reinterpret_cast<void*>(catalog),"medikit_recipe");
    if(!recipe)return true;level=Word(recipe+0xA4);return level<=3;}
void __fastcall NativeHeal(void* self,void*,uint32_t amount){
    if(!scope){originalHeal(self,amount);return;}
    const auto component=reinterpret_cast<uintptr_t>(self);
    if(!ScopeExact()||component!=scope->pin.body+0x320||scope->healVisited||amount>32767){
        scope->fault="medical_native_heal_identity";if(!scope->remote)originalHeal(self,amount);return;}
    const auto packed=Word(scope->pin.body+0x33C);float scale=0;
    if(!Copy(scope->pin.body+0x340,&scale,4)||!std::isfinite(scale)||scale<=0||scale>16){
        scope->fault="medical_health_scale_invalid";if(!scope->remote)originalHeal(self,amount);return;}
    const auto maximum=uint32_t(float(packed>>16)*scale)&65535u;
    scope->beforeHealth=packed&65535;scope->expectedHealth=scope->beforeHealth+amount;
    if(scope->expectedHealth>maximum)scope->expectedHealth=maximum;
    scope->amount=amount;scope->healVisited=true;originalHeal(self,amount);
}
bool __fastcall UseHealth(void* self,void*,uintptr_t body){
    const auto item=reinterpret_cast<uintptr_t>(self);
    if(scope){if(!ScopeExact()||item!=scope->pin.item||scope->healthVisited){
            scope->fault="medical_native_use_identity";return scope->remote?false:originalHealthUse(self,body);}
        scope->healthVisited=true;return originalHealthUse(self,scope->pin.body);}
    // A private Health item cannot bypass the admitted use event by invoking its
    // virtual method directly or by arriving from an old held graph callback.
    FullPlayerNativeContext retained;
    const auto row=Word(item+0x4C);
    if(item==retainedMedicalItem.load()||body==retainedBody.load()||
       (FullPlayerCopyContext(retained,false)&&(body==retained.body||
       (row>=retained.inventory+0x68&&row<retained.inventory+0x68+34*20))))return false;
    return originalHealthUse(self,body);
}
uintptr_t __stdcall RecipeTarget(){
    if(!scope||!scope->remote)return originalRecipeBranch;
    if(!ScopeExact()){scope->fault="medical_recipe_lifetime_changed";return recipeBase;}
    return scope->recipeLevel>1?recipeUpgrade:recipeBase;
}
uintptr_t __stdcall NoticeTarget(){return scope&&scope->remote?noticeDone:originalNoticeBranch;}
#define SAVE_MEDICAL __asm lea esp,[esp-4] __asm pushfd __asm pushad __asm mov ebx,esp __asm sub esp,528 __asm and esp,0FFFFFFF0h __asm fxsave [esp]
#define RETURN_MEDICAL __asm mov [ebx+36],eax __asm fxrstor [esp] __asm mov esp,ebx __asm popad __asm popfd __asm ret
__declspec(naked) void RecipeBranch(){SAVE_MEDICAL __asm call RecipeTarget RETURN_MEDICAL}
__declspec(naked) void NoticeBranch(){SAVE_MEDICAL __asm call NoticeTarget RETURN_MEDICAL}
#undef SAVE_MEDICAL
#undef RETURN_MEDICAL
void __fastcall InventoryUse(void* self,void*){
    const auto inventory=reinterpret_cast<uintptr_t>(self),item=Word(inventory+0x3BC8);
    if(!MedicalItem(item)){originalUse(self);return;}
    Execution execution;FullPlayerNativeContext retained;
    const bool remote=inventory==retainedInventory.load()||FullPlayerHeldRetainedInventory(inventory,retained)||
        (FullPlayerCopyContext(retained,false)&&inventory==retained.inventory);
    // Remote ordinary input can animate use, but only a reliable exact use
    // event is allowed to debit/heal. Phase invokes the original under a pin.
    if(remote){
        if(execution.valid&&scope&&scope->remote&&scope->pin.inventory==inventory&&scope->pin.item==item&&
           !scope->healthVisited&&ScopeExact())originalUse(self);
        return;
    }
    bool capture=false;uint32_t generation=0;
    AcquireSRWLockShared(&lock);capture=source.enabled&&!status.failed;generation=source.generation;ReleaseSRWLockShared(&lock);
    if(!capture){originalUse(self);return;}
    Scope current;uint32_t before=0;FullPlayerEquipmentState equipment;FullPlayerRemoteState input;
    const auto now=GetTickCount();const auto local=Local();
    if(!execution.valid||generation!=CharacterSpawnGeneration()||Word(Word(base+0x12F0C88)+0x44)!=inventory||
       !PinActor(local,inventory,item,current.pin)||!Count(current.pin,before)||!before||
       // The cached equipment snapshot may be a few frames old at 10-15 fps.
       !RecipeLevel(current.recipeLevel)||!FullPlayerEquipmentCapture(equipment,now,1000)){
        SourceMissed("medical_source_precondition_missing");originalUse(self);return;}
    bool equipmentMatches=equipment.selected==9&&equipment.held.itemKey==current.pin.key;
    bool foundCount=false;for(unsigned i=0;i<equipment.held.count;++i)if(equipment.held.items[i].key==current.pin.key)
        foundCount=equipment.held.items[i].count==before;
    if(!equipmentMatches||!foundCount){SourceMissed("medical_source_equipment_snapshot_changed");originalUse(self);return;}
    const bool haveInput=FullPlayerCaptureLocalState(input,now);
    auto* prior=scope;scope=&current;originalUse(self);scope=prior;
    uint32_t after=0;
    const bool counted=Exact(current.pin)&&Count(current.pin,after);
    if(counted&&after==before&&!current.healVisited)return;   // the game did not use it (full health): nothing happened
    if(!counted||after+1!=before||!current.healthVisited||!current.healVisited){
        SourceMissed(current.fault?current.fault:"medical_source_native_debit_or_heal_missing");return;}
    FullPlayerHealEvent event;event.sourceMs=now;event.itemKey=current.pin.key;event.beforeCount=before;
    event.equipmentRevision=equipment.revision;event.afterTransitionRevision=haveInput?input.transitionRevision:equipment.afterTransitionRevision;
    event.recipeLevel=current.recipeLevel;
    AcquireSRWLockExclusive(&lock);
    if(!source.enabled||source.generation!=generation||status.failed){ReleaseSRWLockExclusive(&lock);return;}
    // (Another body: the level gave this player a new one, game/player_swap.h. The journal holds no pointer into the old one.)
    if(source.count==16||source.revision==UINT32_MAX){ReleaseSRWLockExclusive(&lock);SourceMissed("medical_source_journal_full");return;}
    source.body=local;source.id=current.pin.id;source.link=current.pin.link;event.revision=++source.revision;
    source.events[(source.head+source.count)%16]=event;source.equipment[(source.head+source.count)%16]=equipment;++source.count;
    status.sourceCompletedRevision=source.revision;status.sourceQueued=source.count;status.reason="native_medical_source_debited";
    ReleaseSRWLockExclusive(&lock);
}
} // namespace
bool FullPlayerHealInstall(uintptr_t module){
    if(installed)return module==base;if(attempted||!module)return false;attempted=true;base=module;
    const uint8_t use[]={0x56,0x8B,0xF1,0x83,0xBE,0xC8,0x3B,0,0,0};
    const uint8_t health[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0xF1};
    const uint8_t heal[]={0x56,0x8B,0xF1,0x8B,0x46,0x24};
    const uint8_t recipe[]={0x85,0xC0,0x74,0x14,0x83,0xB8,0xA4,0,0,0,1};
    const uint8_t notice[]={0x80,0x78,0x1C,0,0x74,0x13};
    if(!Signature(0x38EB50,use,sizeof(use))||!Signature(0x3C3670,health,sizeof(health))||
       !Signature(0x3BBBB0,heal,sizeof(heal))||!Signature(0x3C368E,recipe,sizeof(recipe))||
       !Signature(0x3BBBF7,notice,sizeof(notice)))return false;
    nativeRecipe=reinterpret_cast<Recipe>(base+0x3A2160);recipeBase=base+0x3C36A6;recipeUpgrade=base+0x3C36A0;noticeDone=base+0x3BBC10;
    installed=HookFunction(reinterpret_cast<void*>(base+0x38EB50),reinterpret_cast<void*>(&InventoryUse),reinterpret_cast<void**>(&originalUse))&&
        HookFunction(reinterpret_cast<void*>(base+0x3C3670),reinterpret_cast<void*>(&UseHealth),reinterpret_cast<void**>(&originalHealthUse))&&
        HookFunction(reinterpret_cast<void*>(base+0x3BBBB0),reinterpret_cast<void*>(&NativeHeal),reinterpret_cast<void**>(&originalHeal))&&
        HookFunction(reinterpret_cast<void*>(base+0x3C368E),reinterpret_cast<void*>(&RecipeBranch),reinterpret_cast<void**>(&originalRecipeBranch))&&
        HookFunction(reinterpret_cast<void*>(base+0x3BBBF7),reinterpret_cast<void*>(&NoticeBranch),reinterpret_cast<void**>(&originalNoticeBranch));
    AcquireSRWLockExclusive(&lock);status.available=installed;status.reason=installed?"medical_native_ready":"medical_hook_install_failed";ReleaseSRWLockExclusive(&lock);
    return installed;
}
bool FullPlayerHealAvailable(){return installed;}
bool FullPlayerHealSourceBegin(uint32_t generation){Execution execution;if(!installed||!execution.valid||!generation||generation!=CharacterSpawnGeneration())return false;
    AcquireSRWLockExclusive(&lock);bool valid=!status.failed;
    if(source.enabled)valid=valid&&source.generation==generation;
    else if(valid){source={};source.enabled=true;source.generation=generation;status.sourceEnabled=true;status.sourceCompletedRevision=0;status.sourceQueued=0;}
    ReleaseSRWLockExclusive(&lock);return valid;}
bool FullPlayerHealCaptureSource(FullPlayerHealEvent& out,FullPlayerEquipmentState* before){out={};if(before)*before={};AcquireSRWLockShared(&lock);
    const bool valid=source.enabled&&source.generation==CharacterSpawnGeneration()&&!status.failed&&source.count;
    if(valid){out=source.events[source.head];if(before)*before=source.equipment[source.head];}ReleaseSRWLockShared(&lock);return valid;}
bool FullPlayerHealSourceAck(uint32_t revision){AcquireSRWLockExclusive(&lock);
    const bool valid=source.enabled&&source.count&&source.events[source.head].revision==revision;
    if(valid){source.events[source.head]={};source.equipment[source.head]={};source.head=(source.head+1)%16;--source.count;status.sourceQueued=source.count;}
    ReleaseSRWLockExclusive(&lock);return valid;}
uint32_t FullPlayerHealSourceCompletedRevision(uint32_t generation){AcquireSRWLockShared(&lock);
    const auto result=source.enabled&&source.generation==generation?source.revision:0;ReleaseSRWLockShared(&lock);return result;}
bool FullPlayerHealSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerHealEvent& event,bool authoritative,uint32_t age){
    if(!installed||!peer||!epoch||generation!=CharacterSpawnGeneration()||!FullPlayerHealValid(event))return false;
    // Reliable retries preserve the original queue deadline. An applied receipt
    // can be acknowledged after an ACK loss without replaying native use.
    AcquireSRWLockShared(&lock);
    const bool duplicate=receiver.peer==peer&&receiver.epoch==epoch&&receiver.owner.generation==generation&&
        status.revision==event.revision&&receiver.authoritative==authoritative&&FullPlayerHealSame(receiver.event,event)&&!status.failed;
    ReleaseSRWLockShared(&lock);if(duplicate)return true;   // however late: it still is what the owner did
    Execution execution;if(!execution.valid)return false;Receiver next;next.event=event;next.peer=peer;next.epoch=epoch;
    next.active=true;next.authoritative=authoritative;next.received=next.admitted=GetTickCount();(void)age;
    if(!FullPlayerCopyContext(next.owner)||next.owner.generation!=generation||!Current(next))return false;
    retainedInventory=next.owner.inventory;retainedBody=next.owner.body;
    // The receiver endpoint chooses authority. An already replica-owned player
    // health lane must never be promoted by a medical request or replay flag.
    if(authoritative&&(NativePlayerHealthRead(false).active||NativePlayerHealthRead(true).active))return false;
    AcquireSRWLockExclusive(&lock);bool valid=!status.failed;
    if(receiver.peer)valid=valid&&receiver.peer==peer&&receiver.epoch==epoch&&Same(receiver.owner,next.owner);
    if(valid&&status.revision==event.revision){valid=FullPlayerHealSame(receiver.event,event)&&receiver.authoritative==authoritative;
        ReleaseSRWLockExclusive(&lock);return valid;}
    valid=valid&&!status.pending&&event.revision>status.appliedRevision;   // the transport is ordered: one between was given up by its owner
    if(valid){next.serial=++serial;receiver=next;dispatchLease=next.serial;status.peer=peer;status.epoch=epoch;status.generation=generation;status.revision=event.revision;
        status.pending=true;status.reason="medical_queued_native_phase";}
    ReleaseSRWLockExclusive(&lock);return valid;
}
void FullPlayerHealPhase(const FullPlayerNativeContext& owner){
    Execution execution;if(!execution.valid)return;Receiver work;bool pending=false;
    AcquireSRWLockShared(&lock);work=receiver;pending=status.pending&&!status.failed;ReleaseSRWLockShared(&lock);if(!pending)return;
    const auto now=GetTickCount();
    if(!Same(owner,work.owner)||!Lifetime(work)){PassOver(work,"medical_receiver_lifetime_or_authority",false);return;}
    if(uint32_t(now-work.admitted)>session_timeouts::kNativeApplicationMs){PassOver(work,"medical_native_dispatch_expired",true);return;}
    if(!Current(work)){   // grabbed or hidden right after the use: its time starts again when the copy is free
        AcquireSRWLockExclusive(&lock);if(receiver.serial==work.serial)receiver.received=now;ReleaseSRWLockExclusive(&lock);return;}
    if(uint32_t(now-work.received)>kUseMs){PassOver(work,"medical_dependency_expired",true);return;}
    const auto equipment=FullPlayerEquipmentRead();const auto remote=FullPlayerRemoteGetSnapshot();
    if(equipment.failed){PassOver(work,"medical_equipment_failed",true);return;}
    // A late edge can be retired in order instead of applied; both consume it.
    if(equipment.appliedRevision<work.event.equipmentRevision||
       (std::max)(remote.transitionApplied,remote.transitionRetired)<work.event.afterTransitionRevision)return;
    if(twinFail.exchange(false)){PassOver(work,"twin_injected_failure",true);return;}
    Scope current;current.remote=true;current.authoritative=work.authoritative;current.owner=owner;current.recipeLevel=work.event.recipeLevel;current.lease=work.serial;
    const auto item=Word(owner.inventory+0x3BC8);const auto controller=Word(owner.body+0x1100),runtime=Word(controller+9*4);
    uint32_t before=0;FullPlayerNativeContext runtimeOwner;
    if(!PinActor(owner.body,owner.inventory,item,current.pin)||current.pin.key!=work.event.itemKey||
       !controller||Word(controller+0x1528)!=owner.body||!FullPlayerHeldOwnedRuntime(runtime,runtimeOwner)||!Same(runtimeOwner,owner)||
       Word(runtime+0x44)!=item||!Count(current.pin,before)||before!=work.event.beforeCount){
        PassOver(work,"medical_selected_private_item_or_count_mismatch",true);return;}
    retainedMedicalItem=item;
    const auto initialHp=Word(owner.body+0x33C)&65535u;
    if(!initialHp){PassOver(work,"medical_dead_participant",false);return;}
    if(!work.authoritative&&!NativeHealthSyncSuppress(owner.body+0x320)){PassOver(work,"medical_receiver_health_authority_missing",false);return;}
    // Clear/Submit/Phase share CATHODE before bookkeeping; no copied native work
    // can run after the admitted receiver is revoked.
    AcquireSRWLockShared(&lock);const bool valid=receiver.active&&receiver.serial==work.serial&&status.pending&&!status.failed;
    ReleaseSRWLockShared(&lock);if(!valid)return;
    auto* previous=scope;scope=&current;
    reinterpret_cast<Use>(base+0x39CB30)(reinterpret_cast<void*>(owner.inventory));
    scope=previous;
    uint32_t after=0;const auto hp=Word(owner.body+0x33C)&65535u;
    const auto expected=work.authoritative?current.expectedHealth:initialHp;
    if(!Exact(current.pin)||!Count(current.pin,after)||after+1!=before||!current.healthVisited||!current.healVisited||
       (work.authoritative&&!current.commitVisited)||hp!=expected||(Word(item+0x6C)&255)!=1){
        PassOver(work,current.fault?current.fault:"medical_native_debit_health_readback_mismatch",!current.healVisited);return;}
    AcquireSRWLockExclusive(&lock);
    if(receiver.serial==work.serial&&receiver.active&&!status.failed){status.pending=false;status.appliedRevision=work.event.revision;
        status.beforeHealth=initialHp;status.afterHealth=hp;status.beforeCount=before;status.afterCount=after;status.reason="medical_native_use_debit_applied";}
    ReleaseSRWLockExclusive(&lock);
}
void FullPlayerHealPassOver(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerHealEvent& event,bool authoritative,const char* reason){
    Execution execution;Receiver r;r.event=event;r.peer=peer;r.epoch=epoch;r.authoritative=authoritative;
    const bool copy=execution.valid&&FullPlayerCopyContext(r.owner)&&r.owner.generation==generation;
    AcquireSRWLockExclusive(&lock);
    if(event.revision<=status.appliedRevision){ReleaseSRWLockExclusive(&lock);return;}
    r.serial=++serial;receiver=r;dispatchLease=0;status.peer=peer;status.epoch=epoch;status.generation=generation;status.revision=event.revision;status.pending=false;
    ReleaseSRWLockExclusive(&lock);PassOver(r,reason,copy);}
void FullPlayerHealTwinFail(){twinFail=true;}
FullPlayerHealSnapshot FullPlayerHealRead(){AcquireSRWLockShared(&lock);auto out=status;out.available=installed;ReleaseSRWLockShared(&lock);return out;}
void FullPlayerHealClear(){Execution execution;AcquireSRWLockExclusive(&lock);++serial;dispatchLease=0;receiver={};source={};status={};status.available=installed;
    status.reason="medical_cleared";ReleaseSRWLockExclusive(&lock);}
bool FullPlayerHealRetireReady(){Execution execution;AcquireSRWLockShared(&lock);const bool result=!status.pending;ReleaseSRWLockShared(&lock);return result;}
bool FullPlayerHealCommitAllowed(uintptr_t component,uint32_t health,uintptr_t caller){
    if(!scope||!scope->remote||!scope->authoritative||!scope->healVisited||scope->commitVisited||
       caller!=base+0x3BBBF1||component!=scope->pin.body+0x320||health!=scope->expectedHealth||!ScopeExact())return false;
    scope->commitVisited=true;return true;
}
bool FullPlayerHealSuppressUi(uintptr_t caller){return scope&&scope->remote&&caller==base+0x38DF04;}
bool FullPlayerHealActivationAllowed(uintptr_t inventory,uintptr_t item){return scope&&scope->remote&&scope->pin.inventory==inventory&&
    scope->pin.item==item&&!scope->healthVisited&&ScopeExact();}
} // namespace aimp
