#include "game/clone_player_attack.h"
#include "game/player_attack_target.h"
#include "game/full_player_paired.h"
#include "game/npc_paired_native.h"
#include "game/npc_copy_kill.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
namespace aimp {
namespace {
uintptr_t base=0;
using SelectFn=uint32_t (__thiscall*)(void*,void*,uint32_t,uint32_t);
SelectFn original=nullptr;
SRWLOCK lock=SRWLOCK_INIT;
PlayerAttackTarget target;
DWORD armedAt=0;
bool installed=false;
void* victimOriginal=nullptr;
uintptr_t victimContinue=0;
bool victimInstalled=false;
volatile LONG victimBypasses=0;
volatile LONG reports=0;
volatile LONG calls=0,matches=0,overrides=0,skips=0;
void* breakoutOriginal=nullptr;
void* cameraOriginal=nullptr;
uintptr_t breakoutContinue=0,cameraContinue=0;
bool breakoutInstalled=false,cameraInstalled=false;
CloneBreakoutProof breakout;
DWORD breakoutAt=0;
bool breakoutConsumed=false;
void Skipped(uint32_t id,uintptr_t caller,const char* reason){
    if(InterlockedIncrement(&skips)<=16)
        AIMP_INFO("clone player-attack: bypass clone=%u caller=AI.exe+%08X reason=%s",id,static_cast<unsigned>(caller-base),reason);
}
bool Copy(uintptr_t at,void* out,size_t size){
    __try{memcpy(out,reinterpret_cast<const void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
PlayerAttackTarget Snapshot(DWORD& when){
    AcquireSRWLockShared(&lock);auto t=target;when=armedAt;ReleaseSRWLockShared(&lock);return t;
}
int __stdcall RouteBreakout(uintptr_t body,uintptr_t message){
    AcquireSRWLockExclusive(&lock);
    const bool valid=breakoutInstalled && cameraInstalled && !breakoutConsumed &&
        GetTickCount()-armedAt<=90000 && GetTickCount()-breakoutAt<=2000 &&
        ValidBreakoutMessage(base,target,breakout,body,message,Read);
    if(valid)breakoutConsumed=true;
    const auto id=target.id;
    ReleaseSRWLockExclusive(&lock);
    if(valid)AIMP_INFO("clone breakout: release routed clone=%u into native player-role break; no recognition/profile writes",id);
    return valid?1:0;
}
int __stdcall SkipBreakoutCamera(uintptr_t action){
    if(FullPlayerPairedOwnsAction(action,2))return 1;
    AcquireSRWLockShared(&lock);
    const bool valid=breakoutInstalled && cameraInstalled && GetTickCount()-armedAt<=90000 &&
        GetTickCount()-breakoutAt<=3000 && ValidBreakoutCameraSetup(base,target,breakout,action,Read);
    const auto id=target.id;
    ReleaseSRWLockShared(&lock);
    if(valid)AIMP_INFO("clone breakout: paired break action=%08X clone=%u; skipped local-player camera setup",static_cast<unsigned>(action),id);
    return valid?1:0;
}
// Both interior gates preserve flags/GPRs/x87/SSE, just like VictimGate.
// 379018: ESI=recipient body, EDI=12-byte break payload, before recognition test.
__declspec(naked) void BreakoutGate(){
    __asm {
        pushfd
        pushad
        mov ebx,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        push edi
        push esi
        call RouteBreakout
        test eax,eax
        jz native_path
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [breakoutContinue]
    native_path:
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [breakoutOriginal]
    }
}
__declspec(naked) void BreakoutCameraGate(){
    __asm {
        pushfd
        pushad
        mov ebx,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        push esi
        call SkipBreakoutCamera
        test eax,eax
        jz native_path
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [cameraContinue]
    native_path:
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [cameraOriginal]
    }
}
int __stdcall BypassVictimKill(uintptr_t action){
    DWORD when=0;const auto t=Snapshot(when);
    if(!t.body || GetTickCount()-when>90000 || !ValidCloneVictimSetup(base,t,action,Read))return 0;
    InterlockedIncrement(&victimBypasses);
    AIMP_INFO("clone player-attack: victim-init bypass clone=%u action=%08X kind=1 HP preserved; native damage/breakout unchanged",t.id,static_cast<unsigned>(action));
    return 1;
}
// Interior hook: preserve flags, all GPRs and x87/SSE state across the helper.
// ESI is the victim action at this exact retail instruction boundary.
__declspec(naked) void VictimGate(){
    __asm {
        pushfd
        pushad
        mov ebx,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        push esi
        call BypassVictimKill
        test eax,eax
        jz native_path
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [victimContinue]
    native_path:
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [victimOriginal]
    }
}
uint32_t __fastcall Select(void* self,void*,void* victim,uint32_t kind,uint32_t direction){
    const uintptr_t caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    uint32_t pairedSelection=0;
    if(NpcPairedNativeSelect(reinterpret_cast<uintptr_t>(self),reinterpret_cast<uintptr_t>(victim),
        caller-base,kind,direction,pairedSelection))return pairedSelection;
    DWORD when=0;const auto t=Snapshot(when);
    const auto selector=reinterpret_cast<uintptr_t>(self);
    if(t.body)InterlockedIncrement(&calls);
    // Every selection outside the opt-in prototype below: retail's, except a
    // host Joe's kill of the copy (npc_copy_kill.h), which becomes a grapple.
    if(!t.body||reinterpret_cast<uintptr_t>(victim)!=t.body)
        return NpcCopyKillSelect(selector,reinterpret_cast<uintptr_t>(victim),caller-base,kind,direction,original(self,victim,kind,direction));
    InterlockedIncrement(&matches);
    if(GetTickCount()-when>90000 || !PlayerAttackCaller(caller-base) || !ValidPlayerAttackTarget(base,t,Read)) {
        Skipped(t.id,caller,"expired/foreign-caller/target-lifetime");return original(self,victim,kind,direction);
    }
    uint32_t vt=0,context=0,attacker=0,ownerSelector=0,forced=0,count=0,table=0,attackerVt=0,attackerId=0;
    if(!Read(selector,&vt) || vt!=base+0xECC390 || !Read(selector+4,&context) || !context ||
       !Read(context+0x128,&attacker) || !attacker || attacker==t.body || attacker==t.player ||
       !Read(attacker,&attackerVt) || attackerVt!=base+0xEF5D80 || !Read(attacker+0x50,&attackerId) || !attackerId ||
       !Read(attacker+0x34B4,&ownerSelector) || ownerSelector!=selector ||
       !SupportedPlayerAttackAttacker(base,attacker,Read)) {
        Skipped(t.id,caller,"selector-owner");return original(self,victim,kind,direction);
    }
    if(!Read(selector+0x820,&forced) || forced!=0xffffffff) {
        Skipped(t.id,caller,"native-forced-selection");return original(self,victim,kind,direction);
    }
    if(
       !Read(selector+0x800,&count) || !(count&0xff) || (count&0xff)>25 ||
       !Read(selector+0x818,&table) || !table) {
        Skipped(t.id,caller,"descriptor-table");return original(self,victim,kind,direction);
    }
    count&=0xff;
    // Full audited 2D63D0 only reads the victim to classify its profile/recognition.
    // It returns an index in THIS attacker's table. Passing the native player as
    // classification input never changes the actual paired target passed by the
    // caller, and does not construct/share controllers or write actor pointers.
    uint32_t choice=original(self,reinterpret_cast<void*>(t.player),kind,direction);
    // Native selector81C may force kind2 even with kind1 requested. For this
    // opt-in prototype prefer the first genuinely eligible kind1 descriptor:
    // victim setup kills even THE_PLAYER on kind2, so mask1 alone is not enough.
    if(victimInstalled)for(uint32_t i=0;i<count;i++){
        uint32_t k=0,m=0,f=0,d=0,w=0;
        const uintptr_t candidate=table+i*0x74;
        if(Read(candidate+8,&k) && Read(candidate+0xC,&m) && Read(selector+0x64+i*0x50,&f) &&
           Read(candidate+0x12,&d) && Read(candidate+0x14,&w) && PlayerStruggleChoice(k,m,f,d,direction,w)){
            choice=i;break;
        }
    }
    uint32_t mask=0,flags=0,afterTable=0,descriptorKind=0;
    const uintptr_t descriptor=table+choice*0x74;
    if(choice>=count || !Read(selector+0x818,&afterTable) || afterTable!=table ||
       !Read(descriptor+0xC,&mask) || !Read(selector+0x64+choice*0x50,&flags) ||
       !Read(descriptor+8,&descriptorKind) || !PlayerAttackChoice(choice,count,mask,flags) ||
       !ValidPlayerAttackTarget(base,t,Read)) {
        Skipped(t.id,caller,"player-choice-ineligible-or-stale");
        return original(self,victim,kind,direction);
    }
    InterlockedIncrement(&overrides);
    if(InterlockedIncrement(&reports)<=24)
        AIMP_INFO("clone player-attack: clone=%u attacker=%u selected=%u kind=%u victimMask=%X caller=AI.exe+%08X; real paired victim unchanged",
            t.id,attackerId,choice,descriptorKind,mask,static_cast<unsigned>(caller-base));
    return choice;
}
}
bool ClonePlayerAttackSelectorReady(){return installed;}
void ClonePlayerAttackInstall(){
    if(installed)return;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t entry[]={0x83,0xEC,0x0C,0x57,0x8B,0xF9,0x8B,0x87,0x20,0x08,0,0};
    const uint8_t classify[]={0x8B,0x81,0x1C,0x03,0,0,0x85,0xC0,0x74,0x13,0x80,0x78,0x48,0};
    uint8_t bytes[sizeof(classify)]={};
    if(!Copy(base+0x2D63D0,bytes,sizeof(entry)) || memcmp(bytes,entry,sizeof(entry)) ||
       !Copy(base+0x2D640C,bytes,sizeof(classify)) || memcmp(bytes,classify,sizeof(classify))) {
        AIMP_WARN("clone player-attack: signature mismatch; disabled");return;
    }
    installed=HookFunction(reinterpret_cast<void*>(base+0x2D63D0),reinterpret_cast<void*>(&Select),reinterpret_cast<void**>(&original));
    const uint8_t gate[]={0x8B,0x4E,0x04,0x8B,0x41,0x64,0x38,0x58,0x1C,0x74,0x21,0x38,0x58,0x1F,0x74,0x1C};
    const uint8_t kill[]={0xE8,0x57,0xB5,0x15,0,0x8B,0x4E,0x04,0x6A,0x01,0xE8,0xFD,0x4C,0x12,0};
    uint8_t check[sizeof(gate)]={};
    if(installed && Copy(base+0x275681,check,sizeof(gate)) && !memcmp(check,gate,sizeof(gate)) &&
       Copy(base+0x2756B4,check,sizeof(kill)) && !memcmp(check,kill,sizeof(kill))){
        victimContinue=base+0x2756C3;
        victimInstalled=HookFunction(reinterpret_cast<void*>(base+0x275681),reinterpret_cast<void*>(&VictimGate),&victimOriginal);
    }
    AIMP_INFO("clone player-attack: selection hook=%d victim-init hook=%d; Ctrl+7 opt-in90s, prefer kind1; no controller construction",installed,victimInstalled);
    const uint8_t release[]={0x8B,0x86,0x1C,0x03,0,0,0x85,0xC0,0x74,0x25,0x80,0x78,0x48,0,0x74,0x1F};
    // Absolute address is relocated: verify the opcode, relocated operand,
    // and complete following load/call before installing the camera gate.
    const uint8_t cameraTail[]={0x8B,0x48,0x44,0xE8,0x3F,0xA3,0x16,0};
    uint32_t cameraGlobal=0;
    uint8_t cameraCode[13]={};
    if(victimInstalled && Copy(base+0x379018,check,sizeof(release)) && !memcmp(check,release,sizeof(release)) &&
       Copy(base+0x26E444,cameraCode,sizeof(cameraCode)) && cameraCode[0]==0xA1 &&
       Read(base+0x26E445,&cameraGlobal) && cameraGlobal==base+0x12F0C88 &&
       !memcmp(cameraCode+5,cameraTail,sizeof(cameraTail))){
        cameraContinue=base+0x26E451;
        cameraInstalled=HookFunction(reinterpret_cast<void*>(base+0x26E444),reinterpret_cast<void*>(&BreakoutCameraGate),&cameraOriginal);
        if(cameraInstalled){
            breakoutContinue=base+0x379028;
            breakoutInstalled=HookFunction(reinterpret_cast<void*>(base+0x379018),reinterpret_cast<void*>(&BreakoutGate),&breakoutOriginal);
        }
    }
    AIMP_INFO("clone breakout: release hook=%d camera isolation hook=%d; final-input proof only, expires2s",breakoutInstalled,cameraInstalled);
}
void ClonePlayerAttackClear(){
    AcquireSRWLockExclusive(&lock);const uint32_t id=target.id;target={};armedAt=0;breakout={};breakoutAt=0;breakoutConsumed=false;ReleaseSRWLockExclusive(&lock);
    if(id)AIMP_INFO("clone player-attack: summary clone=%u selectorCalls=%ld targetCalls=%ld overrides=%ld bypasses=%ld victimInitBypasses=%ld",
        id,InterlockedCompareExchange(&calls,0,0),InterlockedCompareExchange(&matches,0,0),
        InterlockedCompareExchange(&overrides,0,0),InterlockedCompareExchange(&skips,0,0),InterlockedCompareExchange(&victimBypasses,0,0));
}
bool ClonePlayerAttackCameraReady(){return cameraInstalled;}
bool ClonePlayerAttackActive(){DWORD when;return Snapshot(when).body!=0;}
bool ClonePlayerAttackArm(uint32_t id,uintptr_t body,uint32_t playerId,uintptr_t player){
    PlayerAttackTarget t;t.id=id;t.body=body;t.playerId=playerId;t.player=player;
    if(!installed || !body || !player || !Read(body+0x7C8,&t.link) || !Read(player+0x7C8,&t.playerLink) ||
       !Read(body+0x54,&t.pair[0]) || !Read(body+0x58,&t.pair[1]) || !ValidPlayerAttackTarget(base,t,Read))return false;
    InterlockedExchange(&reports,0);
    InterlockedExchange(&victimBypasses,0);
    InterlockedExchange(&calls,0);InterlockedExchange(&matches,0);InterlockedExchange(&overrides,0);InterlockedExchange(&skips,0);
    AcquireSRWLockExclusive(&lock);target=t;armedAt=GetTickCount();breakout={};breakoutAt=0;breakoutConsumed=false;ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("clone player-attack: ARMED clone=%u for90s; prefer kind1 + clone-only victim-init bypass=%d",id,victimInstalled);
    return true;
}
void ClonePlayerAttackPrepareBreakout(uintptr_t body,uintptr_t action,uint32_t counter,uint32_t threshold){
    if(!breakoutInstalled || !cameraInstalled || !threshold || threshold>1000 || counter!=threshold-1)return;
    DWORD when=0;const auto t=Snapshot(when);
    CloneBreakoutProof p;
    uint32_t victimAction=0,paired=0;
    if(body!=t.body || GetTickCount()-when>90000 || !Read(body+0x36C,&victimAction) ||
       !ValidCloneVictimSetup(base,t,victimAction,Read) || !Read(victimAction+0xB8,&paired) || paired!=action ||
       !Read(action+4,&paired))return;
    p.victimAction=victimAction;p.attacker=paired;
    if(!Read(p.attacker+0x50,&p.attackerId) || !Read(p.attacker+0x54,&p.attackerPair[0]) ||
       !Read(p.attacker+0x58,&p.attackerPair[1]) || !Read(action+0x88,&p.variant) ||
       !ValidBreakoutPair(base,t,p,Read))return;
    AcquireSRWLockExclusive(&lock);
    if(target.body==t.body && target.id==t.id && armedAt==when){
        breakout=p;breakoutAt=GetTickCount();breakoutConsumed=false;
        AIMP_INFO("clone breakout: final-input proof clone=%u attacker=%u victimAction=%08X variant=%u",t.id,p.attackerId,victimAction,p.variant);
    }
    ReleaseSRWLockExclusive(&lock);
}
void ClonePlayerAttackPoll(){
    DWORD when;const auto t=Snapshot(when);
    if(t.body && (GetTickCount()-when>90000 || !ValidPlayerAttackTarget(base,t,Read))) {
        uint32_t id=0,hp=0;
        const bool same=Read(t.body+0x50,&id) && id==t.id && Read(t.body+0x33C,&hp);
        AIMP_INFO("clone player-attack: stopping clone=%u age=%lu identityReadable=%d HP=%u",t.id,GetTickCount()-when,same,same?(hp&0xffff):0);
        ClonePlayerAttackClear();AIMP_INFO("clone player-attack: OFF (expired/dead/stale identity)");
    }
}
}
