#include "game/npc_attack_pacing.h"
#include "game/npc_unseen_gate.h"
#include "game/fair_grab.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
namespace ap=npc_attack_pacing;
// Retail dde66521..., RVAs (npc_attack_pacing.h).
constexpr uintptr_t DirectorUpdate335E50=0x335E50,Pursue2D44A0=0x2D44A0,ClockRead2F3E24=0x2F3E24,HitEnd25DDD0=0x25DDD0,
    BreakBegin26E3F0=0x26E3F0,BreakEnd25F800=0x25F800,Finished2F2AC0=0x2F2AC0,Token2E0080=0x2E0080,Candidate2DFF80=0x2DFF80;
constexpr uintptr_t World=0x12F0C88,Clock=0x12410A8;
uintptr_t base=0;
bool attempted=false,updateHook=false,pursueHook=false,clockHook=false,hitEndHook=false,breakBeginHook=false,breakEndHook=false,
    finishedHook=false;

using UpdateFn=void(__thiscall*)(void*);
using PursueFn=bool(__thiscall*)(void*,uintptr_t,uintptr_t);
using ActionFn=void(__thiscall*)(void*);
using TokenFn=void(__thiscall*)(void*,uintptr_t,uintptr_t);
using CandidateFn=bool(__thiscall*)(void*,uint32_t,uintptr_t,uint8_t,uint8_t);
using FinishedFn=void(__thiscall*)(void*,uintptr_t,uint32_t);
UpdateFn originalUpdate=nullptr;PursueFn originalPursue=nullptr;FinishedFn originalFinished=nullptr;
ActionFn originalHitEnd=nullptr,originalBreakBegin=nullptr,originalBreakEnd=nullptr;
uintptr_t clockOriginal=0;

// The copy's pacing block. Written by the victim-action hooks (any thread the
// engine runs them on), read by the director update, the permission gates and
// the 2F3E24 gate: aligned 8/32-bit fields, no tearing; the counters are
// diagnostics.
alignas(16) ap::Shadow shadow{};
std::atomic<uintptr_t> copyBody{0},localBody{0};
std::atomic<uint32_t> copyId{0},copyGeneration{0};
std::atomic<bool> host{false},enabled{true};
std::atomic<unsigned> frames{0},tokenCalls{0},tokenFaults{0},candidateFaults{0},hits{0},hitEnds{0},breakBegins{0},breakEnds{0},
    windowedHits{0},windowedHitEnds{0},windowedBreakBegins{0},windowedBreakEnds{0},restores{0},gateCopy{0},gateDenied{0},
    pursueCopy{0},pursueDenied{0},clockCopy{0},resets{0},finished{0},grappleEnds{0},windowedFinished{0},windowedWrites{0};
SRWLOCK victimsLock=SRWLOCK_INIT;
ap::Victim victims[2]; // 0 the host's own player, 1 the copy

bool Copy(uintptr_t at,void* out,size_t n){
    if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
uint8_t Byte(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
float Real(uintptr_t at){float v=0;Copy(at,&v,4);return v;}
float Now(){double v=0;Copy(base+Clock,&v,8);return static_cast<float>(v);}
uintptr_t Director(){const auto world=Word(base+World);return world?Word(world+0x5C):0;}
bool Applies(){return enabled.load(std::memory_order_relaxed)&&host.load(std::memory_order_relaxed)&&copyBody.load(std::memory_order_relaxed);}
// `body` is the bound copy this director update saw (same body, same id).
bool IsCopy(uintptr_t body){
    const auto copy=copyBody.load(std::memory_order_relaxed);
    return body&&copy&&body==copy&&host.load(std::memory_order_relaxed)&&Word(body)==base+ap::CharacterVt&&Word(body+0x50)==copyId.load();
}
// Retail's local branches test the victim's spec+1F at the call: set for the
// copy only inside its ownership window (full_player_ownership.cpp).
bool Windowed(uintptr_t body){const auto spec=Word(body+0x64);return spec&&Byte(spec+0x1F);}

ap::DirectorSnapshot Snapshot(uintptr_t director){
    ap::DirectorSnapshot s;if(!director)return s;
    s.taken=Copy(director+ap::WindowOpen,&s.windowOpen,1)&&Copy(director+ap::Reopening,&s.reopening,1)&&
        Copy(director+ap::LastAttacker,&s.lastAttacker,4)&&Copy(director+ap::ClosedAt,&s.closedAt,4)&&
        Copy(director+ap::GrappleClock,&s.grappleClock,4)&&Copy(director+ap::GrappleSinceHit,&s.grappleSinceHit,4);
    return s;
}
// Put back what a windowed copy victim action wrote into the host's pacing.
void Restore(uintptr_t director,const ap::DirectorSnapshot& s){
    if(!s.taken||!director)return;
    __try{
        *reinterpret_cast<volatile uint8_t*>(director+ap::WindowOpen)=s.windowOpen;
        *reinterpret_cast<volatile uint8_t*>(director+ap::Reopening)=s.reopening;
        *reinterpret_cast<volatile uint32_t*>(director+ap::LastAttacker)=s.lastAttacker;
        *reinterpret_cast<volatile float*>(director+ap::ClosedAt)=s.closedAt;
        *reinterpret_cast<volatile float*>(director+ap::GrappleClock)=s.grappleClock;
        *reinterpret_cast<volatile uint32_t*>(director+ap::GrappleSinceHit)=s.grappleSinceHit;
        ++restores;
    }__except(EXCEPTION_EXECUTE_HANDLER){}
}
bool Changed(uintptr_t director,const ap::DirectorSnapshot& s);
// A windowed copy call that took retail's local branch changed the host's own
// pacing (counted in either mode); with the copy's pacing on it is put back.
void PutBack(uintptr_t director,const ap::DirectorSnapshot& before);
bool Changed(uintptr_t director,const ap::DirectorSnapshot& s){
    const auto now=Snapshot(director);
    return now.taken&&s.taken&&(now.windowOpen!=s.windowOpen||now.reopening!=s.reopening||now.lastAttacker!=s.lastAttacker||
        now.closedAt!=s.closedAt||now.grappleClock!=s.grappleClock||now.grappleSinceHit!=s.grappleSinceHit);
}

void PutBack(uintptr_t director,const ap::DirectorSnapshot& before){
    if(!Changed(director,before))return;
    ++windowedWrites;if(enabled.load())Restore(director,before);
}
// 2E0080(director, 0, target): retail's token reallocation for one target.
bool Token(uintptr_t director,uintptr_t target){
    __try{reinterpret_cast<TokenFn>(base+Token2E0080)(reinterpret_cast<void*>(director),0,target);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// 2E0080's count of candidate attackers (2E0144-2E0201): agents (not the
// Alien) targeting it that 2DFF80(i, target, 1, 1) admits, until an engaged one.
bool Candidate(uintptr_t director,uint32_t index,uintptr_t target,bool& out){
    __try{out=reinterpret_cast<CandidateFn>(base+Candidate2DFF80)(reinterpret_cast<void*>(director),index,target,1,1);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Candidates(uintptr_t director,uintptr_t target){
    const auto count=Word(director+ap::EntryCount),entries=Word(director+ap::EntryArray);uint32_t n=0;
    for(uint32_t i=0;i<count&&i<64;++i){
        const auto e=entries+i*ap::EntryStride,agent=Word(e+ap::EntryAgent);
        if(!agent||Word(Word(agent+0x64)+4)==1)continue;
        if(Word(e+ap::EntryEngaged)==target)break;
        if(Word(e+ap::EntryTarget)!=target)continue;
        bool ok=false;if(!Candidate(director,i,target,ok)){++candidateFaults;return n;}
        if(ok)++n;
    }
    return n;
}

void Observe(unsigned which,uintptr_t body,uintptr_t director,float now,bool open){
    unsigned engaged=0,tokens=0;ap::Engagement(director,body,engaged,tokens,Byte,Word);
    const auto kind=ap::VictimKind(base,body,Word);
    AcquireSRWLockExclusive(&victimsLock);
    ap::Rebind(victims[which],body);if(body)ap::Observe(victims[which],now,kind,open,engaged,tokens);
    ReleaseSRWLockExclusive(&victimsLock);
}

// 335E50 (thiscall director), once per world update (3D5074).
void __fastcall DirectorUpdate(void* self,void*){
    originalUpdate(self);
    const auto director=reinterpret_cast<uintptr_t>(self);++frames;
    enabled=Config::Get().npcAttackPacingCopy;
    FullPlayerNativeContext c;
    const bool bound=host&&FullPlayerCopyContext(c,false)&&c.base==base&&c.generation==CharacterSpawnGeneration()&&c.body&&
        Word(c.body)==base+ap::CharacterVt;
    const uintptr_t body=bound?c.body:0;
    if(body!=copyBody.load()||(bound&&(c.id!=copyId.load()||c.generation!=copyGeneration.load()))){
        ap::Reset(shadow);++resets;copyId=bound?c.id:0;copyGeneration=bound?c.generation:0;copyBody=body;
    }
    localBody=bound?c.local:0;
    npc_unseen_gate::friendBody.store(body,std::memory_order_release);
    if(!host)return;
    const float now=Now();
    ap::Frame(shadow,now,Real(director+ap::Breather),Real(director+ap::BreatherCap));
    if(body&&enabled&&(Word(body+0x33C)&0xFFFF)){
        // 335F82 for the local player: its token every frame; then 2E0080's
        // local-only +10C write, here the shadow's.
        if(Token(director,body))++tokenCalls;else ++tokenFaults;
        shadow.attackers=Candidates(director,body);
    }
    if(bound){
        Observe(0,c.local,director,now,Byte(director+ap::WindowOpen)!=0);
        Observe(1,body,director,now,shadow.windowOpen!=0);
    }
}
// 2D44A0 (thiscall director, attacker, target; ConditionAllowedToPursueTarget 2DD6A0).
bool __fastcall Pursue(void* self,void*,uintptr_t attacker,uintptr_t target){
    const bool original=originalPursue(self,attacker,target);
    if(!Applies()||!IsCopy(target))return original;
    ++pursueCopy;
    const bool answer=ap::Allowed(reinterpret_cast<uintptr_t>(self),attacker,target,true,shadow.windowOpen!=0,Byte,Word)&&
        !npc_unseen_gate::Resting(attacker,target,GetTickCount());
    if(original&&!answer)++pursueDenied;
    return answer;
}
// 2F3E24 gate: eax = the director whose F4/F8 2F3CA0 reads next, edi = the target.
uintptr_t __stdcall ClockDirector(uintptr_t target,uintptr_t director){
    if(!Applies()||!IsCopy(target))return director;
    ++clockCopy;return reinterpret_cast<uintptr_t>(&shadow);
}
__declspec(naked) void ClockGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm push dword ptr [ebx+1Ch]
    __asm push dword ptr [ebx]
    __asm call ClockDirector
    __asm mov dword ptr [ebx+1Ch],eax
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [clockOriginal]
}
// The copy's victim actions: retail writes the director only from the local
// branch; here the shadow gets the same write, and a windowed run's real
// director write is put back.
template<class Body>
void VictimAction(void* self,ActionFn original,std::atomic<unsigned>& count,std::atomic<unsigned>& windowedCount,Body write){
    const auto action=reinterpret_cast<uintptr_t>(self),victim=Word(action+4);
    const bool copy=IsCopy(victim),windowed=copy&&Windowed(victim);
    const auto director=Director();
    const auto before=windowed?Snapshot(director):ap::DirectorSnapshot{};
    original(self);
    if(!copy)return;
    write(action);++count;
    if(windowed){++windowedCount;PutBack(director,before);}
}
void __fastcall HitEnd(void* self,void*){
    const auto attacker=Word(reinterpret_cast<uintptr_t>(self)+0x68);
    VictimAction(self,originalHitEnd,hitEnds,windowedHitEnds,[&](uintptr_t){ap::HitEnd(shadow,Now(),attacker);});
}
void __fastcall BreakBegin(void* self,void*){
    VictimAction(self,originalBreakBegin,breakBegins,windowedBreakBegins,[&](uintptr_t){ap::BreakBegin(shadow);});
}
void __fastcall BreakEnd(void* self,void*){
    VictimAction(self,originalBreakEnd,breakEnds,windowedBreakEnds,[&](uintptr_t){ap::BreakEnd(shadow,Now());});
}
// 2F2AC0 (thiscall director, attacker, descriptor kind; ret 8): the attacker's
// attack ended. Its entry's target (+30) is the victim.
void __fastcall AttackFinished(void* self,void*,uintptr_t attacker,uint32_t kind){
    const auto director=reinterpret_cast<uintptr_t>(self);uintptr_t target=0;
    const auto count=Word(director+ap::EntryCount),entries=Word(director+ap::EntryArray);
    for(uint32_t i=0;i<count&&i<64;++i){const auto e=entries+i*ap::EntryStride;if(Word(e+ap::EntryAgent)==attacker){target=Word(e+ap::EntryTarget);break;}}
    const bool copy=IsCopy(target),windowed=copy&&Windowed(target);
    const auto before=windowed?Snapshot(director):ap::DirectorSnapshot{};
    originalFinished(self,attacker,kind);
    if(!copy)return;
    ++finished;if(kind==1)++grappleEnds;
    ap::AttackFinished(shadow,Now(),kind);
    if(windowed){++windowedFinished;PutBack(director,before);}
}
bool Match(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t got[24]{};return n<=sizeof(got)&&Copy(base+rva,got,n)&&!std::memcmp(got,bytes,n);}
}

void NpcAttackPacingInstall(){
    if(attempted)return;attempted=true;
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));ap::Reset(shadow);
    // 335E50: push ecx; push ebx; push edi; mov edi,ecx; xor ebx,ebx; its
    // per-frame token call 335F80 mov ecx,edi; call 2E0080 (relative, unrelocated).
    const uint8_t update[]={0x51,0x53,0x57,0x8B,0xF9,0x33,0xDB},tokenCall[]={0x8B,0xCF,0xE8,0xF9,0xA0,0xFA,0xFF};
    // 2DFF80: push ecx; push ebp; mov ebp,[esp+10] (ret 10); 2E0080: sub esp,14 (ret 8).
    const uint8_t candidate[]={0x51,0x55,0x8B,0x6C,0x24,0x10},token[]={0x83,0xEC,0x14};
    if(Match(DirectorUpdate335E50,update,sizeof(update))&&Match(0x335F80,tokenCall,sizeof(tokenCall))&&
       Match(Candidate2DFF80,candidate,sizeof(candidate))&&Match(Token2E0080,token,sizeof(token))&&Word(base+0x3D5075)==uint32_t(0x335E50-0x3D5079))
        updateHook=HookFunction(reinterpret_cast<void*>(base+DirectorUpdate335E50),reinterpret_cast<void*>(&DirectorUpdate),reinterpret_cast<void**>(&originalUpdate));
    // 2D44A0: push edi; mov edi,[esp+0C]; test edi,edi; jne; ... 2D44FD cmp byte [ecx+D8],0.
    const uint8_t pursue[]={0x57,0x8B,0x7C,0x24,0x0C,0x85,0xFF,0x75,0x06},pursueWindow[]={0x80,0xB9,0xD8,0,0,0,0};
    if(updateHook&&Match(Pursue2D44A0,pursue,sizeof(pursue))&&Match(0x2D44FD,pursueWindow,sizeof(pursueWindow)))
        pursueHook=HookFunction(reinterpret_cast<void*>(base+Pursue2D44A0),reinterpret_cast<void*>(&Pursue),reinterpret_cast<void**>(&originalPursue));
    // 2F3E21 mov eax,[eax+5C]; 2F3E24 cmp dword [eax+F8],0; 2F3E37 movss xmm1,[eax+F4].
    const uint8_t clockLoad[]={0x8B,0x40,0x5C,0x83,0xB8,0xF8,0,0,0,0},clockRead[]={0xF3,0x0F,0x10,0x88,0xF4,0,0,0};
    if(updateHook&&Match(0x2F3E21,clockLoad,sizeof(clockLoad))&&Match(0x2F3E37,clockRead,sizeof(clockRead)))
        clockHook=HookFunction(reinterpret_cast<void*>(base+ClockRead2F3E24),reinterpret_cast<void*>(&ClockGate),reinterpret_cast<void**>(&clockOriginal));
    // Victim actions: 25DDD0 (EADF28 destructor, from 2600B0 = EADF28 slot 0):
    // push -1; push SEH D26673; 25DDF0 mov [esi],EADF28. 26E3F0 = EAE4B8 slot
    // 24 (EAE518): sub esp,54. 25F800 (from 260310 = EAE4B8 slot 0): push -1;
    // push SEH D264E0; 25F81E mov [esi],EAE4B8. And their director stores.
    const uint8_t hitEndStore[]={0xC6,0x80,0xEC,0,0,0,1},breakBeginStore[]={0x88,0x99,0xD8,0,0,0},breakEndStore[]={0xC6,0x81,0xEC,0,0,0,1};
    if(updateHook&&Byte(base+HitEnd25DDD0)==0x6A&&Word(base+HitEnd25DDD0+3)==base+0xD26673&&Word(base+0x25DDF2)==base+ap::HitVictimVt&&
       Word(base+ap::HitVictimVt)==base+0x2600B0&&Match(0x25DE8B,hitEndStore,sizeof(hitEndStore)))
        hitEndHook=HookFunction(reinterpret_cast<void*>(base+HitEnd25DDD0),reinterpret_cast<void*>(&HitEnd),reinterpret_cast<void**>(&originalHitEnd));
    if(updateHook&&Word(base+ap::BreakVt+0x60)==base+BreakBegin26E3F0&&Match(BreakBegin26E3F0,reinterpret_cast<const uint8_t*>("\x83\xEC\x54\x53\x55\x56"),6)&&
       Match(0x26E5F8,breakBeginStore,sizeof(breakBeginStore)))
        breakBeginHook=HookFunction(reinterpret_cast<void*>(base+BreakBegin26E3F0),reinterpret_cast<void*>(&BreakBegin),reinterpret_cast<void**>(&originalBreakBegin));
    if(updateHook&&Byte(base+BreakEnd25F800)==0x6A&&Word(base+BreakEnd25F800+3)==base+0xD264E0&&Word(base+0x25F820)==base+ap::BreakVt&&
       Word(base+ap::BreakVt)==base+0x260310&&Match(0x25F89B,breakEndStore,sizeof(breakEndStore)))
        breakEndHook=HookFunction(reinterpret_cast<void*>(base+BreakEnd25F800),reinterpret_cast<void*>(&BreakEnd),reinterpret_cast<void**>(&originalBreakEnd));
    // 2F2AC0: mov eax,fs:[0]; push -1; push SEH D298F8 (ret 8); its local
    // grapple stamp 2F2BA2 movss [edi+F4],xmm0; 2F2BAA mov [edi+F8],eax.
    const uint8_t finishedEntry[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68},grappleStamp[]={0xF3,0x0F,0x11,0x87,0xF4,0,0,0,0x89,0x87,0xF8,0,0,0};
    if(updateHook&&Match(Finished2F2AC0,finishedEntry,sizeof(finishedEntry))&&Word(base+Finished2F2AC0+9)==base+0xD298F8&&
       Match(0x2F2BA2,grappleStamp,sizeof(grappleStamp))&&Match(0x2F2BC1,reinterpret_cast<const uint8_t*>("\xC2\x08\x00"),3))
        finishedHook=HookFunction(reinterpret_cast<void*>(base+Finished2F2AC0),reinterpret_cast<void*>(&AttackFinished),reinterpret_cast<void**>(&originalFinished));
    AIMP_INFO("npc attack pacing: director update 335E50=%d pursue 2D44A0=%d grapple clock 2F3E24=%d victim actions 25DDD0=%d 26E3F0=%d 25F800=%d "
              "attack finished 2F2AC0=%d (the client's copy paced like the host's player; [npc] attack_pacing_copy=%d)",
              updateHook,pursueHook,clockHook,hitEndHook,breakBeginHook,breakEndHook,finishedHook,Config::Get().npcAttackPacingCopy);
}
void NpcAttackPacingTick(uint64_t authority,bool gameplay){
    const auto self=SteamTransport::Get().SelfSteamId();
    host.store(updateHook&&gameplay&&authority&&self&&authority==self);
}
void NpcAttackPacingReset(){host=false;FairGrabReset();}
bool NpcAttackPacingApplies(){return updateHook&&Applies();}
int NpcAttackPacingAllowed(uintptr_t director,uintptr_t attacker,uintptr_t target){
    if(!updateHook||!Applies()||!IsCopy(target))return -1;
    ++gateCopy;
    const bool answer=ap::Allowed(director,attacker,target,false,shadow.windowOpen!=0,Byte,Word);
    // Retail's own answer for a non-local target is the token alone.
    if(!answer&&ap::Allowed(director,attacker,target,false,true,Byte,Word))++gateDenied;
    return answer?1:0;
}
npc_attack_pacing::DirectorSnapshot NpcAttackPacingSnapshot(){return updateHook?Snapshot(Director()):npc_attack_pacing::DirectorSnapshot{};}
bool NpcAttackPacingCopyHit(uintptr_t action,uintptr_t event,const npc_attack_pacing::DirectorSnapshot& before,bool copyWindowed){
    (void)event;
    if(!updateHook||!host.load()||!IsCopy(Word(action+4)))return false;
    const auto attacker=Word(action+0x68);
    ap::Hit(shadow,Now(),attacker);++hits;
    if(copyWindowed){++windowedHits;const auto director=Director();PutBack(director,before);}
    return enabled.load();
}
std::string NpcAttackPacingJson(){
    const auto director=base?Director():0;
    const auto real=Snapshot(director);
    const auto block=[](const char* name,unsigned open,unsigned reopening,float closedAt,float breather,float cap,float extra,float clock,
                        uint32_t sinceHit,uint32_t attackers){
        char out[320];_snprintf_s(out,sizeof(out),_TRUNCATE,"\"%s\":{\"open\":%u,\"reopening\":%u,\"closedAt\":%.3f,\"breather\":%.3f,\"cap\":%.3f,"
            "\"extra\":%.3f,\"grappleClock\":%.3f,\"sinceHit\":%u,\"attackers\":%u}",name,open,reopening,closedAt,breather,cap,extra,clock,sinceHit,attackers);
        return std::string(out);};
    std::string out;char head[1600];
    _snprintf_s(head,sizeof(head),_TRUNCATE,"{\"hooks\":{\"update\":%s,\"pursue\":%s,\"clock\":%s,\"hitEnd\":%s,\"breakBegin\":%s,\"breakEnd\":%s,"
        "\"finished\":%s},\"enabled\":%s,\"host\":%s,\"applies\":%s,\"copyId\":%u,\"now\":%.3f,\"counters\":{\"frames\":%u,\"resets\":%u,\"tokenCalls\":%u,"
        "\"tokenFaults\":%u,\"candidateFaults\":%u,\"hits\":%u,\"hitEnds\":%u,\"breakBegins\":%u,\"breakEnds\":%u,\"finished\":%u,\"grappleEnds\":%u,"
        "\"windowedHits\":%u,\"windowedHitEnds\":%u,\"windowedBreakBegins\":%u,\"windowedBreakEnds\":%u,\"windowedFinished\":%u,\"windowedWrites\":%u,\"restores\":%u,"
        "\"gateCopy\":%u,\"gateDenied\":%u,\"pursueCopy\":%u,\"pursueDenied\":%u,\"clockCopy\":%u},",
        updateHook?"true":"false",pursueHook?"true":"false",clockHook?"true":"false",hitEndHook?"true":"false",breakBeginHook?"true":"false",
        breakEndHook?"true":"false",finishedHook?"true":"false",enabled.load()?"true":"false",host.load()?"true":"false",
        NpcAttackPacingApplies()?"true":"false",copyId.load(),
        base?Now():0.f,frames.load(),resets.load(),tokenCalls.load(),tokenFaults.load(),candidateFaults.load(),hits.load(),hitEnds.load(),
        breakBegins.load(),breakEnds.load(),finished.load(),grappleEnds.load(),windowedHits.load(),windowedHitEnds.load(),
        windowedBreakBegins.load(),windowedBreakEnds.load(),windowedFinished.load(),windowedWrites.load(),
        restores.load(),gateCopy.load(),gateDenied.load(),pursueCopy.load(),pursueDenied.load(),clockCopy.load());
    out=head;
    out+=block("shadow",shadow.windowOpen,shadow.reopening,shadow.closedAt,shadow.breather,shadow.breatherCap,shadow.extraBreather,
               shadow.grappleClock,shadow.grappleSinceHit,shadow.attackers)+",";
    out+=block("director",real.windowOpen,real.reopening,real.closedAt,director?Real(director+ap::Breather):0.f,
               director?Real(director+ap::BreatherCap):0.f,director?Real(director+ap::ExtraBreather):0.f,real.grappleClock,real.grappleSinceHit,
               director?Word(director+ap::Attackers):0u);
    out+=",\"victims\":{";
    AcquireSRWLockShared(&victimsLock);
    for(unsigned w=0;w<2;++w){const auto& v=victims[w];char row[512];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%s\":{\"id\":%u,\"current\":%u,\"episodes\":%u,\"gaps\":%u,\"closedStarts\":%u,\"minGap\":%.3f,"
            "\"maxGap\":%.3f,\"meanGap\":%.3f,\"engagedMax\":%u,\"tokensMax\":%u,\"lastEnd\":%.3f,\"ring\":[",
            w?",":"",w?"copy":"local",v.body?Word(v.body+0x50):0u,unsigned(v.current),v.episodes,v.gaps,v.closedStarts,v.minGap,v.maxGap,
            v.gaps?v.sumGap/float(v.gaps):-1.f,v.engagedMax,v.tokensMax,v.lastEnd);
        out+=row;
        const unsigned n=v.episodes<ap::EpisodeRing?v.episodes:ap::EpisodeRing;
        for(unsigned i=0;i<n;++i){const auto& e=v.ring[(v.episodes-n+i)%ap::EpisodeRing];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"start\":%.3f,\"end\":%.3f,\"first\":%u,\"kinds\":%u,\"open\":%u,\"engaged\":%u,\"tokens\":%u}",
                i?",":"",e.start,e.end,unsigned(e.first),unsigned(e.kinds),unsigned(e.windowAtStart),unsigned(e.engagedMax),unsigned(e.tokensMax));
            out+=row;}
        out+="]}";
    }
    ReleaseSRWLockShared(&victimsLock);
    out+="}}";
    return out;
}
}
