#include "game/holder_swing.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "game/full_player_copy.h"
#include "game/native_event_relay.h"
#include "game/npc_position_native.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
namespace aimp { namespace {
namespace hs=holder_swing;
uintptr_t image=0,swingReturn=0,batonReturn=0;void* original=nullptr;bool installed=false,shotsInstalled=false;
std::atomic<uint32_t> asked{0},allowed{0},refused{0},byCopy{0},baton{0},lastJoe{0},shots{0},shotStaggers{0},shotDeaths{0},shotKept{0},atHeld{0},heldLost{0};
uint32_t Word(uintptr_t at){uint32_t v=0;__try{v=*reinterpret_cast<const uint32_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){v=0;}return v;}
bool Read(uintptr_t at,uint32_t* out){__try{*out=*reinterpret_cast<const uint32_t*>(at);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// Is this the partner's holder, struck by the other one of the two players?
bool Partner(uint32_t joe,uint32_t striker,bool& copyStrikes){
    const uint32_t held=hs::Holds(uint32_t(image),joe,Word);
    if(!held)return false;
    FullPlayerNativeContext c;
    if(!FullPlayerCopyContext(c,false)||c.base!=image)return false;
    copyStrikes=striker==uint32_t(c.body);
    return hs::HoldsPartner(held,striker,npc_position_native::NativePlayer(image,Read),uint32_t(c.body));
}
// pushad: edi 0, esi 4, ebp 8, esp 12, ebx 16, edx 20, ecx 24, eax 28; flags 32, return address 36. 1: "not an android", the original is not called.
uint32_t __cdecl Decide(const uint32_t* frame){
    const bool stun=frame[9]==batonReturn;const uint32_t joe=frame[6]-0x50,striker=stun?Word(frame[1]+4):Word(frame[0]+0x24);
    ++asked;bool copyStrikes=false;
    if(!Partner(joe,striker,copyStrikes))return 0;
    const bool on=Config::Get().ownershipSwingAtHolder;const uint32_t id=Word(joe+0x50);
    const uint32_t n=on?++allowed:++refused;
    if(copyStrikes)++byCopy;if(stun)++baton;lastJoe=id;
    if(n<=20||n%50==0)AIMP_INFO("holder swing: %s strikes Joe %u, which holds the other player: %s (%s, number %u)",copyStrikes?"the partner's copy":"this player",id,
        on?"the swing starts":"refused by the game's own rule",stun?"baton":"jack",n);
    return on?1u:0u;
}
__declspec(naked) void Gate(){
    __asm {
        mov eax,[esp]
        cmp eax,swingReturn
        je ours
        cmp eax,batonReturn
        je ours
        jmp dword ptr [original]
    ours:
        pushfd
        pushad
        mov eax,esp
        push eax
        call Decide
        add esp,4
        mov [esp+28],eax
        popad
        popfd
        test eax,eax
        jnz android_no
        jmp dword ptr [original]
    android_no:
        xor eax,eax
        ret
    }
}
}
bool HolderSwingHoldsPartner(uintptr_t joe,uintptr_t striker){
    bool copyStrikes=false;
    return installed&&Config::Get().ownershipSwingAtHolder&&Partner(uint32_t(joe),uint32_t(striker),copyStrikes);
}
namespace {
using HitFn=void(__thiscall*)(uintptr_t,const void*,uint32_t);          // 25E470: the grab, the hit event, the health it takes; ret 8
using ReceiveFn=void(__thiscall*)(uintptr_t,const void*);
HitFn originalHit=nullptr;
// The free player's body when it fired this at the Joe that holds the other one; 0: anything else.
uintptr_t FreeShooter(uintptr_t grab,uintptr_t payload,uintptr_t joe,bool& copyShoots,uintptr_t& heldHit){
    const uint32_t held=hs::Holds(uint32_t(image),uint32_t(joe),Word);
    if(!held||Word(joe+0x36C)!=grab||!NativeEventRelayHosts())return 0;
    FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false)||c.base!=image)return 0;
    const auto own=npc_position_native::NativePlayer(image,Read);
    const auto fired=[&](uintptr_t body){return body&&Word(body+0x54)&&Word(payload)==Word(body+0x54)&&Word(payload+4)==Word(body+0x58);};
    const uintptr_t by=fired(own)?own:fired(c.body)?c.body:0;copyShoots=by&&by==c.body;
    if(!hs::HoldsPartner(held,uint32_t(by),uint32_t(own),uint32_t(c.body)))return 0;
    if(Word(payload+8)==Word(joe+0x54)&&Word(payload+12)==Word(joe+0x58))return by;
    heldHit=held;return 0;                                                          // both of the pair are registered under the grab: this one was at the partner
}
void __fastcall Hit(uintptr_t grab,void*,const void* payload,uint32_t amount){
    const auto event=reinterpret_cast<uintptr_t>(payload),joe=uintptr_t(Word(grab+4));const auto ammo=uint16_t(Word(event+0x18));bool copyShoots=false;
    uintptr_t heldHit=0;const uintptr_t by=hs::Gun(ammo)?FreeShooter(grab,event,joe,copyShoots,heldHit):0;
    const auto before=uint16_t(by?Word(joe+0x33C):heldHit?Word(heldHit+0x33C):0);
    originalHit(grab,payload,amount);
    if(heldHit){++atHeld;const auto left=uint16_t(Word(heldHit+0x33C));if(left<before)heldLost+=before-left;}     // the engine takes nothing for it
    if(!by)return;
    const auto after=uint16_t(Word(joe+0x33C));
    // A dead Joe lets go by the game's own rule (25E7E8), as one that a stunning round has struck.
    const bool holds=Word(joe+0x36C)==grab&&hs::Holds(uint32_t(image),uint32_t(joe),Word)&&!(Word(grab+8)&6);
    const auto shot=hs::AfterShot(before,after,holds);
    const bool on=Config::Get().ownershipShotFreesPartner;const uint32_t n=++shots;
    const bool ready=Word(Word(joe)+0x2C)==image+hs::kMessage&&!(Word(joe+0x4243)&255);        // the second: 390910, what 3A5AD0 asks first
    if(shot==hs::Shot::Dead)++shotDeaths;
    else if(shot==hs::Shot::Stagger&&on&&ready){
        const uint32_t swing[8]={Word(by+0x54),Word(by+0x58),Word(joe+0x54),Word(joe+0x58),0,0,0,0};
        reinterpret_cast<ReceiveFn>(image+hs::kGrabSwing)(grab+0x60,swing);                        // a swing at a Joe in its grab: the held one is let go
        // The blow lands (3CDC64 -> 3A5AD0 builds this message 4 for the body's 3760C0): the Joe staggers.
        alignas(16) uint32_t message[hs::kMessageWords]={uint32_t(by),0,0,0,uint32_t(by)};message[16]=hs::kStaggerMessage;
        reinterpret_cast<ReceiveFn>(image+hs::kMessage)(joe,message);++shotStaggers;
    }else if(shot==hs::Shot::Stagger)++shotKept;
    if(n<=40||n%50==0)AIMP_INFO("holder shot: %s hit Joe %u, which holds the other player: ammo %u, HP %u -> %u, %s (its action now %06X)",copyShoots?"the partner's copy":"this player",
        Word(joe+0x50),ammo,before,after,shot==hs::Shot::Dead?"dead":shot==hs::Shot::No?"let go by itself, or no harm done":!on?"the hold goes on (option off)":ready?"it staggers":"the hold goes on (no receiver)",
        Word(Word(joe+0x36C))-uint32_t(image));
}
}
void HolderSwingInstall(uintptr_t base){
    if(installed)return;
    image=base;swingReturn=base+hs::kSwingReturn;batonReturn=base+hs::kBatonReturn;
    // mov eax,[ecx+14]; mov eax,[eax+4]; cmp eax,2 | je; cmp eax,7; je; and the question behind both calls: test al,al; je; mov ecx,[target+36C]; ... [+70].
    const uint8_t ask[]={0x8B,0x41,0x14,0x8B,0x40,0x04,0x83,0xF8,0x02,0x74,0x08,0x83,0xF8,0x07,0x74,0x03,0x33,0xC0,0xC3};
    const uint8_t swing[]={0x84,0xC0,0x74,0x16,0x8B,0x8E,0x6C,0x03,0,0,0x8B,0x11,0x8B,0x42,0x70,0xFF,0xD0};
    const uint8_t stun[]={0x84,0xC0,0x74,0x25,0x8B,0x8F,0x6C,0x03,0,0,0x8B,0x11,0x8B,0x42,0x70,0xFF,0xD0};
    bool ok=false;
    __try{ok=!std::memcmp(reinterpret_cast<const void*>(base+hs::kAsk),ask,sizeof(ask))&&!std::memcmp(reinterpret_cast<const void*>(swingReturn),swing,sizeof(swing))&&
        !std::memcmp(reinterpret_cast<const void*>(batonReturn),stun,sizeof(stun));}__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    installed=ok&&HookFunction(reinterpret_cast<void*>(base+hs::kAsk),reinterpret_cast<void*>(&Gate),&original);
    if(!installed)AIMP_WARN("holder swing: native signature mismatch at 384D0/27B8E5/26B6AB; a player cannot strike a Joe that holds its partner");
    else AIMP_INFO("holder swing: gate installed at 384D0, on=%d",int(Config::Get().ownershipSwingAtHolder));
    // 3A5AD0: push ebp; mov ebp,esp; and esp,-16; mov eax,fs:[0] ... push 4; call edx (ret 4). 25E470, 25EAB0: push ebp; mov ebp,esp; and esp,-16; push -1.
    const uint8_t stagger[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x64,0xA1},four[]={0x6A,0x04,0xFF,0xD2},grab[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x6A,0xFF};
    const auto same=[&](uint32_t rva,const uint8_t* bytes,size_t n){for(size_t i=0;i<n;++i)if((Word(base+rva+i)&255)!=bytes[i])return false;return true;};
    shotsInstalled=same(hs::kStagger,stagger,sizeof(stagger))&&same(hs::kStagger+0x26,four,sizeof(four))&&same(hs::kGrabHit,grab,sizeof(grab))&&same(hs::kGrabSwing,grab,sizeof(grab))&&
        Word(base+hs::kGrabTable+0x24)==base+hs::kGrabSwing&&Word(base+hs::kGrabTable+0x34)==base+0x25EC00&&Word(base+hs::kGrabTable+0x38)==base+0x25EBD0&&
        HookFunction(reinterpret_cast<void*>(base+0x25E470),reinterpret_cast<void*>(&Hit),reinterpret_cast<void**>(&originalHit));
    if(!shotsInstalled)AIMP_WARN("holder shot: native signature mismatch at 3A5AD0/25E470/25EAB0; a shot does not end a Joe's hold on the other player");
    else AIMP_INFO("holder shot: the hits on a grab hooked at 25E470, on=%d",int(Config::Get().ownershipShotFreesPartner));
}
// What 280740 and 27B720 ask before this player's own swing starts, as it stands now: an open screen (376530), the game's mode ([12F0C88]+48, +14 = 3), whether
// its action and the gun layer's (type 23) can be broken off (+8 bit 1), +2B4, an Interaction (+427C/+4280), the item service (+3A0), the jack, the attack buttons.
static std::string OwnGate(){
    const auto b=uintptr_t(npc_position_native::NativePlayer(image,Read));if(!b)return "null";
    const auto service=Word(b+0x3AD0),action=Word(b+0x36C),controls=Word(Word(b+0x31C)+0x44),weapons=Word(b+0x1100),extra=Word(service+0x3A0);
    char row[420];_snprintf_s(row,sizeof(row),_TRUNCATE,"{\"screen\":\"%08X\",\"mode\":%u,\"action\":\"%06X\",\"actionFlags\":%u,\"b2B4\":%u,\"interaction\":\"%08X:%08X\",\"service3A0\":%u,\"jack\":%s,\"slot\":%u,"
        "\"attack\":[%u,%u,%u,%u],\"queued\":%u,\"playerPrompt\":\"%08X\"}",Word(Word(image+0x12F0DE8)+0x27084),Word(Word(Word(image+0x12F0C88)+0x48)+0x14),action?Word(action)-uint32_t(image):0u,Word(action+8)&255,
        Word(b+0x2B4)&255,Word(b+0x427C),Word(b+0x4280),extra?Word(extra+0x3C)&255:0u,Word(weapons+8)?"true":"false",Word(weapons+0x150C),Word(controls+0x2BC)&255,Word(controls+0x2FC)&255,
        Word(controls+0x3BC)&255,Word(controls+0x73C)&255,Word(service+0x64)>>8&255,Word(b+0x2C90));
    return row;
}
std::string HolderSwingJson(){
    char row[360];_snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"on\":%s,\"asked\":%u,\"allowed\":%u,\"refused\":%u,\"byCopy\":%u,\"baton\":%u,\"lastJoe\":%u,"
        "\"shots\":{\"installed\":%s,\"on\":%s,\"hits\":%u,\"staggers\":%u,\"deaths\":%u,\"kept\":%u,\"atPartner\":%u,\"partnerLost\":%u},\"own\":",
        installed?"true":"false",Config::Get().ownershipSwingAtHolder?"true":"false",asked.load(),allowed.load(),refused.load(),byCopy.load(),baton.load(),lastJoe.load(),
        shotsInstalled?"true":"false",Config::Get().ownershipShotFreesPartner?"true":"false",shots.load(),shotStaggers.load(),shotDeaths.load(),shotKept.load(),atHeld.load(),heldLost.load());
    return row+OwnGate()+"}";
}
}