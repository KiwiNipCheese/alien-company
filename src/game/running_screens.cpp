#include "game/running_screens.h"
#include "game/running_screens_policy.h"
#include "game/screen_gate.h"
#include "game/spectate_gate.h"
#include "game/full_player_copy.h"
#include "game/checkpoint_control.h"
#include "core/code_signature.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"

#include <windows.h>
#include <intrin.h>
#include <xinput.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace aimp {
namespace {
constexpr uint32_t kRequest=0x374760,kRelease=0x374830,kPauseRequest=0x3821C0,kOpen=0x406310,kExit=0x416400,kUnpause=0x407040,kGone=0x4385A0,kUnregister=0x427A70,
    kCursor=0x577030,kLook=0x340D0,kUpdate=0x38F7E0,kController=0x12F194C,kRegistry=0x134A78C,kInput=0x1359B44,kWorld=0x12F0C88,kBodyVt=0xEF5D80,kHubVt=0xEFF260;
constexpr uint32_t kLeftMs=300;
constexpr uint32_t kHubMask=0x401,kPopupMask=0x4000,kTimedMask=0x800,kHalts=0x179FF,kFilm=0x10,kCursorBit=0x100;
constexpr uint32_t kFromFlash=0x407031,kFromUpdate=0x44CB61,kFromHud=0x4211A0;   // who asks: the return addresses
constexpr uint32_t kActive=0x0C,kPausedByFlash=0x1CE2,kMoves=0x1CE5;
constexpr uint32_t kBackKey=0x134A793,kBackRead=0x42D8D8,kMenuButton=0x14,kMapButton=0x0D,kUsables=0x12F0DE8,kUsedUi=0x27084;   // "back" by hand: a byte the screens' input reads and clears each frame

uintptr_t base=0;std::atomic<int> installed{0};
std::atomic<bool> allowed{false},haltWanted{false};std::atomic<uint32_t> hub{0};
std::atomic<int> leverWanted{0};
using RequestFn=bool(__fastcall*)(void*,void*,uint32_t,uint32_t);using UpdateFn=void(__fastcall*)(void*,void*);
using PauseFn=void(__fastcall*)(void*,void*);
using LookFn=void(__fastcall*)(void*,void*,uint32_t,uint32_t);LookFn originalLook=nullptr;std::atomic<uint32_t> looksHeld{0},unregistered{0};uint32_t leftSince=0;
RequestFn originalRequest=nullptr;UpdateFn originalUpdate=nullptr;uint32_t keptBefore=0;PauseFn originalPause=nullptr;
// Counters for the status; game thread unless atomic.
std::atomic<uint32_t> hubKept{0},popupsKept{0},messagesKept{0},pausesHeld{0},hubHalts{0},closes{0},forced{0},opened{0};
std::atomic<const char*> lastWhy{"none"};
running_screens::DownScreens downScreens;std::atomic<uint32_t> downClosed{0};   // the phase
running_screens::Closer closer;                       // game thread
running_screens::Leaving leaving;bool backKnown=false;   // game thread; backKnown: written once, by the install
std::atomic<bool> escapeAsked{false};std::atomic<uint32_t> comingAt{0},backs{0},exits{0},leftByForce{0};
uintptr_t heldBody=0;uint8_t busyBefore=0;std::atomic<bool> holding{false};

bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;return Copy(at,&v,4)?v:0;}
uint8_t Byte(uintptr_t at){uint8_t v=0;return Copy(at,&v,1)?v:uint8_t(0);}
void WriteWord(uintptr_t at,uint32_t v){__try{*reinterpret_cast<volatile uint32_t*>(at)=v;}__except(EXCEPTION_EXECUTE_HANDLER){}}
void Write(uintptr_t at,uint8_t v){__try{*reinterpret_cast<volatile uint8_t*>(at)=v;}__except(EXCEPTION_EXECUTE_HANDLER){}}
// holding: the partner has just gone; the hub closes for that, and the world does not stop once more before.
bool Runs(){return (allowed.load(std::memory_order_relaxed)||holding.load(std::memory_order_relaxed))&&!haltWanted.load(std::memory_order_relaxed);}
bool IsHub(uint32_t screen){return screen&&Word(screen)==base+kHubVt;}
bool Up(uint32_t screen){return IsHub(screen)&&Byte(screen+kActive)&&Byte(screen+kPausedByFlash);}
// A question lies on the screen (its halt is asked for, whether it holds or not).
bool Question(){const auto controller=Word(base+kController);return controller&&(Word(controller)&kPopupMask);}
uintptr_t OwnBody(){
    const auto world=Word(base+kWorld),inventory=world?Word(world+0x44):0;const auto body=inventory?Word(inventory+0x3BC0):0;
    return body&&Word(body)==base+kBodyVt?body:0;}

bool __fastcall Request(void* self,void* edx,uint32_t mask,uint32_t flag){
    const auto from=uint32_t(reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
    if(mask==kHubMask&&(from==kFromFlash||from==kFromUpdate)&&Runs()){++hubKept;return false;}
        return originalRequest(self,edx,mask,flag);
}
// 38F7E0, the controller's frame: what is asked for (+0) becomes what holds (+4). A question (4000: the save station's "overwrite?", asked for in nine places of the
// save manager, most of them written out in line) and a tutorial message (800) are left out of that while the world has to run on. A question's request
// stays: the game takes it back when it is answered, and until then it says that one is up.
void __fastcall Update(void* self,void* edx){
    const auto at=reinterpret_cast<uintptr_t>(self);const auto asked=Word(at),kept=Runs()?asked&(kPopupMask|kTimedMask):0u;
    if(kept&&!(keptBefore&kPopupMask)&&(kept&kPopupMask))++popupsKept;
    if(kept&&!(keptBefore&kTimedMask)&&(kept&kTimedMask))++messagesKept;
    keptBefore=kept;
    if(!kept){originalUpdate(self,edx);return;}
    WriteWord(at,asked&~kept);originalUpdate(self,edx);if(kept&kPopupMask)WriteWord(at,Word(at)|kPopupMask);   // the timed one is dropped: the game takes it back only while it holds, and it would come back for good
}
// The hub is on its way up: active, not up yet since then (its movie loads). Bounded: one that never gets there must not cost the pause menu.
constexpr uint32_t kComingMs=2500;
bool Coming(){const auto at=comingAt.load();return at&&uint32_t(GetTickCount64())-at<kComingMs;}
// The pause menu is wanted. With the hub up it would lie on top of it: the hub's own keys belong to the hub (retail: the world stands still there, and
// this function does nothing then), and whoever else asks (the partner, the overlay, a lost focus) gets the hub's retail halt.
void __fastcall Pause(void* self,void* edx){
    const auto from=uint32_t(reinterpret_cast<uintptr_t>(_ReturnAddress())-base);
    if(from==kFromHud&&allowed.load()&&Coming()){++pausesHeld;escapeAsked=true;return;}
    if(!allowed.load()||(!Up(hub.load())&&!Question())||(Word(base+kController)&&(Word(Word(base+kController)+4)&kHalts))){originalPause(self,edx);return;}
    ++pausesHeld;if(from==kFromHud){escapeAsked=true;return;}        // "back" as well, or not: HandOn
    haltWanted=true;++hubHalts;if(Up(hub.load()))originalRequest(self,nullptr,kHubMask,0);   // a question's own request holds from now on
    AIMP_INFO("screens: the game is paused with the map or a question open; it stands still until that is over");
}
// The camera manager's input (340D0 -> 31CF0) reads the look stick out of the input manager itself, past the player's action service: with the map open the
// right stick turned the view (map_open_host: yaw -3.14 to -0.01). The mouse it leaves alone while a cursor is wanted (31F7E). Its own
// switch for "no input", +226, is on for this call: what a halted world skips here is skipped as well (340F0, 340F9).
void __fastcall Look(void* self,void* edx,uint32_t a,uint32_t b){
    const auto held=screen_gate::body.load(std::memory_order_acquire);const auto at=reinterpret_cast<uintptr_t>(self)+0x226;
    if(!screen_gate::InputHeld(held)){originalLook(self,edx,a,b);return;}
    const auto before=Byte(at);++looksHeld;Write(at,1);originalLook(self,edx,a,b);Write(at,before);
}
// The registry's list (+38, +3C) read without its lock on the game thread, as pause_native.cpp's cached screen: a screen is what its vtable says.
uint32_t FindHub(){
    const auto registry=Word(base+kRegistry),list=registry?Word(registry+0x38):0,count=registry?Word(registry+0x3C):0;
    for(uint32_t i=0;list&&i<count&&i<128;++i){const auto screen=Word(list+4*i);if(IsHub(screen))return screen;}
    return 0;
}
void Cursor(bool on){
    const auto input=Word(base+kInput);if(!input)return;
    __try{reinterpret_cast<void(__fastcall*)(void*,void*,uint32_t,uint32_t)>(base+kCursor)(reinterpret_cast<void*>(uintptr_t(input)),nullptr,kCursorBit,on?1:0);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
void Hold(uintptr_t body){
    if(!holding||heldBody!=body){
        if(!holding){Cursor(true);++opened;AIMP_INFO("screens: %s is open, the world runs on",Up(hub.load())?"the map":"a question");}
        holding=true;heldBody=body;busyBefore=Byte(body+0x294);}
    if(!Byte(body+0x294))Write(body+0x294,1);
    screen_gate::Hold(body);
}
void Free(const char* why){
    screen_gate::Free();if(!holding)return;
    holding=false;Cursor(false);if(heldBody&&Word(heldBody)==base+kBodyVt)Write(heldBody+0x294,busyBefore);
    heldBody=0;AIMP_INFO("screens: the map is %s, its player has the controls again",why);
}
// The hub's own way out ("ExitHub", what its key does), or its end at once: what its movie calls when it is gone (407040, 4385A0).
bool Exit(uint32_t screen){
    __try{reinterpret_cast<void(__fastcall*)(void*,void*)>(base+kExit)(reinterpret_cast<void*>(uintptr_t(screen)),nullptr);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// The hub holds the four directions (register_HUB_input 4278D0 -> 4111D0), and as long as any screen does, the walking stick is off in the gameplay map
// (5770D0(map, 0)). Its movie gives them back on its way out (unregister_HUB_input -> 427A70 -> 5770D0(map, 1)). Taken off the screen it never gets there: the host
// went down with the map open, stood up again and could look about, not walk (map_closes_host). Unregistering twice is harmless.
void Unregister(uint32_t screen){
    __try{reinterpret_cast<void(__fastcall*)(void*,void*)>(base+kUnregister)(reinterpret_cast<void*>(uintptr_t(screen)),nullptr);++unregistered;}__except(EXCEPTION_EXECUTE_HANDLER){}}
bool HoldsDirections(uint32_t screen){
    const auto registry=Word(base+kRegistry),ui=registry?Word(registry+0x7C):0;if(!ui)return false;
    for(uint32_t i=0;i<4;++i){const auto list=ui+0x8C+i*0x34,count=Word(list);
        for(uint32_t k=0;k<count&&k<6;++k)if(Word(list+4+8*k)==screen)return true;}
    return false;
}
// The stick is pushed and the body stays where it is: one line that tells a wall from a
// stick that is switched off, or from a state of the body. Reads only.
constexpr uint32_t kStillMs=500,kStillAgainMs=10000,kStillLines=40;constexpr float kStillM=.03f,kPushed=.9f;
struct Still {uintptr_t body=0;float at[3]{};uint32_t since=0,said=0,lines=0,rawAt=0,rawAgain=0;bool pushed=false,told=false;float rawX=0,rawY=0;} still;
std::atomic<uint32_t> stillLines{0};
// What the player's own hand does, past the game's maps. Asked for only while the directions are off: the game itself says 0 then.
void RawStick(uint32_t now){
    if(still.rawAt&&now-still.rawAt<100)return;
    still.rawAt=now|1;still.rawX=still.rawY=0;
    if(twin::Active()){twin::RawStick(still.rawX,still.rawY);return;}
    DWORD pid=0;GetWindowThreadProcessId(GetForegroundWindow(),&pid);if(pid!=GetCurrentProcessId())return;
    const auto down=[](int key){return (GetAsyncKeyState(key)&0x8000)!=0;};
    still.rawX=float(down('D'))-float(down('A'));still.rawY=float(down('W'))-float(down('S'));if(still.rawX!=0||still.rawY!=0)return;
    if(still.rawAgain&&int32_t(now-still.rawAgain)<0)return;              // asking for a pad that is not there is slow
    using GetState=DWORD(WINAPI*)(DWORD,XINPUT_STATE*);
    static const auto get=[]{const auto dll=LoadLibraryW(L"xinput1_4.dll");return dll?reinterpret_cast<GetState>(GetProcAddress(dll,"XInputGetState")):nullptr;}();
    XINPUT_STATE pad{};if(!get||get(0,&pad)!=ERROR_SUCCESS){still.rawAgain=(now+10000)|1;return;}
    still.rawX=float(pad.Gamepad.sThumbLX)/32767.f;still.rawY=float(pad.Gamepad.sThumbLY)/32767.f;
}
// Screens but the hub that still hold a direction while their player is down. Rewire: 4386A0, what its movie calls to leave ("Rewire_Close": the map goes out, +46F = 0,
// the inputs are given back). Any other: 421AA0 alone, which signs it off from every input, and the log names it.
void CloseForDown(){
    const auto registry=Word(base+kRegistry),ui=registry?Word(registry+0x7C):0;if(!ui)return;
    static const uint8_t leave[]={0x8B,0x44,0x24,0x04,0x56,0x8B,0x30,0x68};uint8_t got[8]{};
    for(unsigned round=0;round<4;++round){
        uint32_t screen=0;for(uint32_t i=0;i<4&&!screen;++i){const auto list=ui+0x8C+i*0x34,count=Word(list);
            for(uint32_t k=0;k<count&&k<6;++k){const auto s=Word(list+4+8*k);if(s&&!IsHub(s)){screen=s;break;}}}
        if(!screen)return;
        const auto vt=Word(screen);const bool rewire=vt==base+0xEFD408&&Copy(base+0x4386A0,got,8)&&!std::memcmp(got,leave,8);
        char name[32]{};Copy(Word(screen+0x34),name,sizeof(name)-1);
        struct {uint32_t screen;uint32_t rest[15];} call{screen,{}};bool ok=true;
        __try{if(rewire)reinterpret_cast<void(__cdecl*)(void*)>(base+0x4386A0)(&call);
            else reinterpret_cast<void(__fastcall*)(void*,void*,uint32_t)>(base+0x421AA0)(reinterpret_cast<void*>(uintptr_t(ui)),nullptr,screen);}
        __except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
        const auto n=++downClosed;if(n<=20)AIMP_INFO("screens: %s@%06X still held the walking stick of a downed player; %s%s",name,vt?uint32_t(vt-base):0u,rewire?"closed":"signed off",ok?"":" (failed)");
        if(!ok)return;
    }
}
// Every screen that has registered one of the four directions, as "name@vtable:directions,".
std::string Holders(){
    const auto registry=Word(base+kRegistry),ui=registry?Word(registry+0x7C):0;std::string out;if(!ui)return out;
    uint32_t seen[8]{},which[8]{},n=0;
    for(uint32_t i=0;i<4;++i){const auto list=ui+0x8C+i*0x34,count=Word(list);
        for(uint32_t k=0;k<count&&k<6;++k){const auto screen=Word(list+4+8*k);uint32_t j=0;while(j<n&&seen[j]!=screen)++j;
            if(j==n){if(n==8)continue;seen[n++]=screen;}which[j]|=1u<<i;}}
    for(uint32_t j=0;j<n;++j){char name[32]{},text[96];Copy(Word(seen[j]+0x34),name,sizeof(name)-1);
        for(char& c:name)if(c&&(c<33||c>126||c=='"'||c=='\\'))c='?';
        const auto vt=Word(seen[j]);std::snprintf(text,sizeof(text),"%s%s@%06X:%X",j?",":"",name,vt?uint32_t(vt-base):0u,which[j]);out+=text;}
    return out;
}
void StillWatch(uintptr_t body,uint32_t now){
    const auto map=Word(base+kInput)?uintptr_t(Word(base+kInput))+0x48:0,controller=uintptr_t(Word(base+kController));
    float at[3]{},x=0,y=0;
    if(!body||!map||!Copy(body+0x70,at,12)||(controller&&(Word(controller+4)&kHalts))||holding||Byte(body+0x297)||spectate_gate::InputHeld(body)||!(Word(body+0x33C)&0xFFFF)){still.body=0;return;}
    const bool on=Byte(map+0x294E)!=0;
    if(on){Copy(map+0xA7C,&x,4);Copy(map+0xAC0,&y,4);}else{RawStick(now);x=still.rawX;y=still.rawY;}
    const float dx=at[0]-still.at[0],dz=at[2]-still.at[2];
    if(!(x*x+y*y>=kPushed*kPushed)||still.body!=body||!(dx*dx+dz*dz<kStillM*kStillM)){still.body=body;std::memcpy(still.at,at,12);still.since=now;still.pushed=x*x+y*y>=kPushed*kPushed;still.told=false;return;}
        if(!still.pushed||still.told||now-still.since<kStillMs||(still.said&&now-still.said<kStillAgainMs)||still.lines>=kStillLines)return;
    still.told=true;still.said=now|1;++still.lines;stillLines=still.lines;
    const auto action=Word(body+0x36C),kind=action?Word(action):0;const auto copy=FullPlayerRemoteGetSnapshot();const auto holders=Holders();
    AIMP_INFO("stick pushed, body still for %u ms: at %.3f,%.3f,%.3f stick %.2f/%.2f directions %s, held by [%s] | mode %u action %06X busy %u input held %u | halt asked %X applied %X | partner's body %.2f m off",
        now-still.since,at[0],at[1],at[2],x,y,on?"on (the game gets them: a wall, or the body's own state)":"OFF (the game gets none)",holders.c_str(),Word(body+0x2CF0),kind?uint32_t(kind-base):0u,Byte(body+0x294),
        screen_gate::InputHeld(body)?1u:0u,controller?Word(controller):0u,controller?Word(controller+4):0u,std::sqrt((copy.physical[0]-at[0])*(copy.physical[0]-at[0])+(copy.physical[2]-at[2])*(copy.physical[2]-at[2])));
}
bool Force(uint32_t screen){
    struct {uint32_t screen;uint32_t rest[15];} call{screen,{}};
    __try{using Callback=void(__cdecl*)(void*);reinterpret_cast<Callback>(base+kUnpause)(&call);Unregister(screen);reinterpret_cast<Callback>(base+kGone)(&call);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Keys as the game has them: the screens' buttons (42D660: [registry+7C], two tables of 44h bytes, +88 the newest) and the keyboard's own Escape, which no fade and
// no camera state makes deaf.
bool Button(uint32_t button){
    const auto registry=Word(base+kRegistry),ui=registry?Word(registry+0x7C):0;if(!ui)return false;
    const auto newest=Word(ui+0x88);return newest<2&&Byte(ui+newest*0x44+button);
}
uint32_t Keyboard(){const auto input=Word(base+kInput),keyboard=input?Word(input+0x4A74):0;return keyboard&&Byte(keyboard+0x11)?keyboard:0;}   // while it is the device in use
// A key by its scan code: held, or pressed since the last frame. The game copies the keys' state once a frame (60EA80: +114 to +14): a tap that begins and ends inside one long
// frame leaves no state, but the last key's code (+220), its lParam (+218; bit 30: a repeat) and "something was pressed" (+224, for one frame) are there (610EB0).
bool KeyDown(uint32_t scan){
    const auto keyboard=Keyboard();
    return keyboard&&((Byte(keyboard+0x14+scan)&0x80)||(Byte(keyboard+0x224)&&Word(keyboard+0x220)==scan&&!(Word(keyboard+0x218)&0x40000000)));
}
constexpr uint32_t kEscape=0x01,kTab=0x0F;
// The game gives Escape to the screens as "back" (42D660, button 9), but not while the world runs, a keyboard is in use and its player has a container, keypad, terminal,
// Rewire box or minigame open ([12F0DE8]+27084): then "back" is Q alone. In retail no map lies over those in a running world.
bool Deaf(){const auto usables=Word(base+kUsables);return Keyboard()&&usables&&Word(usables+kUsedUi);}
bool Back(){if(!backKnown)return false;Write(base+kBackKey,1);++backs;return true;}
// No map, or one that is not for its player to close: only the key is followed.
void NothingToLeave(){running_screens::Leaving::Now is;is.escape=KeyDown(kEscape)||Button(kMenuButton);escapeAsked=false;leaving.Step(is,1);}
void HandOn(uint32_t screen,uint32_t now){
    using Do=running_screens::Leaving::Do;
    running_screens::Leaving::Now is;is.there=true;is.going=Byte(screen+kMoves)!=0;
    is.escape=escapeAsked.exchange(false)||KeyDown(kEscape)||Button(kMenuButton);is.map=Button(kMapButton)||KeyDown(kTab);
    is.handOn=!Keyboard()||Deaf();                                      // a pad's Start closes the map as well
    switch(leaving.Step(is,now)){
    case Do::Back:if(Back())return;break;
    case Do::Exit:++exits;Exit(screen);return;                          // refused by the game until its movie is ready (408980): asked again
    case Do::Force:{++leftByForce;const bool done=Force(screen);AIMP_WARN("screens: the map did not go when its player closed it (locked %u); taken off the screen%s",Byte(screen+kMoves),done?"":" (failed)");return;}
    default:return;}
    ++exits;Exit(screen);
}
void Close(uint32_t screen,running_screens::Why why,running_screens::Closer::Do how){
    lastWhy=running_screens::Name(why);
    if(how==running_screens::Closer::Do::Force){++forced;const bool done=Force(screen);AIMP_INFO("screens: the map is taken off the screen: %s%s",running_screens::Name(why),done?"":" (failed)");}
    else{++closes;Exit(screen);AIMP_INFO("screens: the map closes: %s",running_screens::Name(why));}
}
} // namespace

void RunningScreensInstall(uintptr_t module){
    int none=0;if(!module||!installed.compare_exchange_strong(none,-1))return;
    base=module;
    struct Site {uint32_t rva;uint8_t bytes[8];} sites[]={
        {kRequest,{0x8B,0x11,0x8B,0x44,0x24,0x04,0x56,0x8B}},{kPauseRequest,{0x56,0x8B,0xF1,0x8B,0x46,0x04,0xA9,0xFF}},
        {kRelease,{0x8B,0x11,0x8B,0x44,0x24,0x04,0x85,0xD0}},{kOpen,{0x56,0x8B,0xF1,0x80,0xBE,0xE5,0x1C,0}},{kExit,{0x56,0x8B,0xF1,0x80,0xBE,0xE5,0x1C,0}},
        {kUnpause,{0x8B,0x44,0x24,0x04,0x8B,0x08,0xC6,0x81}},{kGone,{0x8B,0x44,0x24,0x04,0x56,0x8B,0x30,0x8B}},{kCursor,{0x8B,0x89,0x70,0x4A,0,0,0x85,0xC9}},
        {kLook,{0x51,0x56,0x8B,0xF1,0xE8,0xB7,0xEE,0x33}}};
    for(const auto& s:sites){uint8_t now[8]{};
        if(!Copy(base+s.rva,now,8)||!code_signature::MatchesHere(now,s.bytes,8,base+s.rva)){AIMP_ERR("screens: retail code at %06X not recognised; the map halts as in retail",s.rva);return;}}
    {const uint8_t bytes[8]={0xA1,0,0,0,0,0x8B,0x40,0x7C};uint8_t want[8]{},now[8]{};code_signature::Relocate(want,bytes,8,1,base,kRegistry);   // mov eax,[174A78C]
     const uint8_t frame[10]={0x53,0x55,0x56,0x8B,0xF1,0x8B,0x0D,0,0,0};uint8_t head[7]{};   // ...; mov ecx,[1759B44]
     if(!Copy(base+kUpdate,head,7)||!code_signature::MatchesHere(head,frame,7,base+kUpdate)){AIMP_ERR("screens: retail code at %06X not recognised; the map halts as in retail",kUpdate);return;}
     if(!Copy(base+kUnregister,now,8)||!code_signature::MatchesHere(now,want,8,base+kUnregister)){AIMP_ERR("screens: retail code at %06X not recognised; the map halts as in retail",kUnregister);return;}}
    {const uint8_t bytes[8]={0x80,0x3D,0,0,0,0,0x00,0x75};uint8_t want[8]{},now[8]{};code_signature::Relocate(want,bytes,8,2,base,kBackKey);   // cmp byte [174A793],0; jne
     backKnown=Copy(base+kBackRead,now,8)&&!std::memcmp(now,want,8);if(!backKnown)AIMP_WARN("screens: retail code at %06X not recognised; Escape closes the map by its own way out",kBackRead);}
    const bool ok=HookFunction(reinterpret_cast<void*>(base+kRequest),reinterpret_cast<void*>(&Request),reinterpret_cast<void**>(&originalRequest))&&
        HookFunction(reinterpret_cast<void*>(base+kUpdate),reinterpret_cast<void*>(&Update),reinterpret_cast<void**>(&originalUpdate))&&
        HookFunction(reinterpret_cast<void*>(base+kPauseRequest),reinterpret_cast<void*>(&Pause),reinterpret_cast<void**>(&originalPause))&&
        HookFunction(reinterpret_cast<void*>(base+kLook),reinterpret_cast<void*>(&Look),reinterpret_cast<void**>(&originalLook));
    if(ok)installed=1;
    AIMP_INFO("screens: halt request 374760, the controller's frame 38F7E0, pause request 3821C0, camera input 340D0 hooked=%d ([net] map_keeps_running=%d)",ok,Config::Get().mapKeepsRunning);
}
void RunningScreensAllow(bool connected){allowed=installed.load()==1&&connected&&Config::Get().mapKeepsRunning;}

bool RunningScreensHubHalted(uintptr_t module){
    const auto controller=module?Word(module+kController):0;
    // The map, a question or a tutorial message: a world that stands still for one player's screen is a pause of both.
    const auto holds=controller?Word(controller+4):0;
    return installed.load()==1&&(((holds&1)&&Up(hub.load()))||(holds&(kPopupMask|kTimedMask)));
}
bool RunningScreensResume(uintptr_t module){
    if(!RunningScreensHubHalted(module))return false;
    haltWanted=false;
    if(!allowed.load())return true;                    // retail's own halt: its player has to close it
    if(!Up(hub.load()))return true;                    // a question: the controller's next frame leaves its halt out again
    __try{reinterpret_cast<bool(__fastcall*)(void*,void*,uint32_t)>(base+kRelease)(reinterpret_cast<void*>(uintptr_t(Word(base+kController))),nullptr,kHubMask);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return true;
}
bool RunningScreensFilm(uintptr_t){
    const auto screen=hub.load();if(!allowed.load()||!IsHub(screen)||!Byte(screen+kActive))return false;
    Close(screen,running_screens::Why::Film,running_screens::Closer::Do::Force);Free("closed");closer.Reset();return true;
}
void RunningScreensPhase(uintptr_t module){
    if(installed.load()!=1||module!=base)return;
    StillWatch(OwnBody(),uint32_t(GetTickCount64()));
    {const auto own=OwnBody();if(downScreens.Due(own&&spectate_gate::downed.load(std::memory_order_relaxed)==own,uint32_t(GetTickCount64())))CloseForDown();}
    auto screen=hub.load();if(!IsHub(screen)){screen=FindHub();hub=screen;}
    if(const int wanted=leverWanted.exchange(0);wanted&&screen){
        if(wanted==1)__try{reinterpret_cast<void(__fastcall*)(void*,void*)>(base+kOpen)(reinterpret_cast<void*>(uintptr_t(screen)),nullptr);}__except(EXCEPTION_EXECUTE_HANDLER){}
        else Exit(screen);}
    const bool up=Up(screen),partner=allowed.load();
    // Coming up: from the frame it is active until it is up. Off the screen, or closing: neither.
    {static bool was=false;const bool active=IsHub(screen)&&Byte(screen+kActive);if(!active||up||Byte(screen+kMoves))comingAt=0;else if(!was)comingAt=uint32_t(GetTickCount64())|1;was=active;}
    const bool question=Question();
    if(!up&&!question)haltWanted=false;
    const bool halted=RunningScreensHubHalted(base);
    // A partner has come while the map was open and the world stood still for it.
    if(halted&&partner&&!haltWanted.load()){RunningScreensResume(base);return;}
    const bool runs=(up||question)&&!halted&&(partner||holding);
    // However it went: a hub that is off the screen and still holds the directions has left its player without the walking stick.
    if(IsHub(screen)&&!Byte(screen+kActive)&&HoldsDirections(screen)){const auto t=uint32_t(GetTickCount64());
        if(!leftSince)leftSince=t|1;else if(t-leftSince>=kLeftMs){leftSince=0;Unregister(screen);AIMP_WARN("screens: the map was gone and still held the walking stick; given back");}}
    else leftSince=0;
    if(!up&&partner&&!halted&&Coming()){HandOn(screen,uint32_t(GetTickCount64()));}else if(!runs)NothingToLeave();
    if(!runs){Free(up||question?"halted":"closed");if(!up&&!question)closer.Reset();return;}
    const auto body=OwnBody();const auto now=uint32_t(GetTickCount64());
    running_screens::Player is;is.known=body!=0&&(!holding||body==heldBody);
    if(body){is.paired=Byte(body+0x297)!=0;is.down=spectate_gate::InputHeld(body);is.health=Word(body+0x33C)&0xFFFF;is.mode=Word(body+0x2CF0);}
    const auto checkpoint=CheckpointRead();running_screens::World world;
    const auto controller=Word(base+kController);
    world.film=controller&&(Word(controller)&kFilm);world.load=checkpoint.LoadInFlight()||checkpoint.pending;world.partner=partner;
    const auto how=closer.Step(true,is,world,now);
    if(how!=running_screens::Closer::Do::Nothing&&up)Close(screen,closer.why,how);   // a question stays for its player to answer, who has the buttons back
    else if(up&&closer.why==running_screens::Why::None)HandOn(screen,now);else NothingToLeave();
    // On its way out for a reason of its own its player is free at once: a grab wants its button.
    if(body&&closer.why==running_screens::Why::None&&(Up(screen)||question))Hold(body);else Free("closing");
}
const char* RunningScreensTwinCommand(const std::string& command){
    if(!twin::Active())return "twin_only";
    if(command=="twin-hub:open"){leverWanted=1;return "hub_queued";}
    if(command=="twin-hub:close"){leverWanted=2;return "hub_queued";}
    return "unknown_command";
}
std::string RunningScreensJson(){
    const auto screen=hub.load();char out[1200];const auto holders=Holders();
    std::snprintf(out,sizeof(out),"{\"installed\":%s,\"allowed\":%s,\"known\":%s,\"active\":%s,\"up\":%s,\"halted\":%s,\"haltWanted\":%s,\"held\":%s,\"opened\":%u,\"kept\":%u,\"popupsKept\":%u,\"messagesKept\":%u,"
        "\"pausesHeld\":%u,\"hubHalts\":%u,\"closes\":%u,\"forced\":%u,\"looksHeld\":%u,\"unregistered\":%u,\"stick\":%u,\"downClosed\":%u,\"backs\":%u,\"exits\":%u,\"leftByForce\":%u,\"locked\":%u,\"deaf\":%s,\"directionsHeldBy\":\"%s\",\"stillLines\":%u,\"why\":\"%s\"}",installed.load()==1?"true":"false",allowed.load()?"true":"false",IsHub(screen)?"true":"false",
        IsHub(screen)&&Byte(screen+kActive)?"true":"false",Up(screen)?"true":"false",RunningScreensHubHalted(base)?"true":"false",haltWanted.load()?"true":"false",
        screen_gate::InputHeld(screen_gate::body.load())?"true":"false",opened.load(),hubKept.load(),popupsKept.load(),messagesKept.load(),pausesHeld.load(),hubHalts.load(),closes.load(),forced.load(),looksHeld.load(),unregistered.load(),unsigned(Byte(Word(base+kInput)+0x48+0x294E)),downClosed.load(),backs.load(),exits.load(),leftByForce.load(),IsHub(screen)?unsigned(Byte(screen+kMoves)):0u,Deaf()?"true":"false",holders.c_str(),stillLines.load(),lastWhy.load());
    return out;
}
}
