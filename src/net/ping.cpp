#include "net/ping.h"
#include "core/config.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/game_state.h"
#include "net/transport.h"
#include <windows.h>
#include <xinput.h>
#include <atomic>
#include <cstdio>
namespace aimp { namespace {
constexpr uintptr_t kWorld=0x12F0C88,kUi=0x134A78C,kRay=0x3EBAB0,kRayWorld=0x130791C,kSound=0x410C90,kCharacterVt=0xEF5D80;
constexpr uint32_t kRayFilter=0xA;          // the line of sight, as copy_smooth.cpp
constexpr const char* kSay="Play_Popup_Confirm";
struct Slot {bool active=false,host=false;uint32_t since=0;ping::Mark mark;};
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
Slot slots[2];                              // 0 the own player's, 1 the partner's
ping::Mark waiting;bool haveWaiting=false,sayIt=false;uint32_t sequence=0,lastOwn=0,lastHeard=0,heardSequence=0;uint64_t heardFrom=0;
bool ready=false,hosts=false;
std::atomic<bool> pressed{false};std::atomic<uint32_t> presses{0},sent{0},sendFailed{0},received{0},refused{0},sounds{0},enemies{0},blocked{0};
uintptr_t image=0;bool rayOk=false,soundOk=false;const char* why="";
template<class T> T Read(uintptr_t at,T none={}){T v=none;__try{v=*reinterpret_cast<const volatile T*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){v=none;}return v;}
uint32_t Word(uintptr_t at){return at?Read<uint32_t>(at):0;}
bool Same(uintptr_t at,const void* want,size_t n){__try{return !std::memcmp(reinterpret_cast<const void*>(at),want,n);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
// How far the ray gets, 0..1 of its length.
float Cast(const float from[3],const float to[3]){
    alignas(16) float a[4]={from[0],from[1],from[2],0},b[4]={to[0],to[1],to[2],0},normal[4]{};float part=1;
    __try{return reinterpret_cast<bool(__cdecl*)(const float*,const float*,float*,float*,uint32_t)>(image+kRay)(a,b,&part,normal,kRayFilter)&&part>=0&&part<=1?part:1.f;}__except(EXCEPTION_EXECUTE_HANDLER){rayOk=false;return -1.f;}
}
void Say(){
    const auto ui=Word(image+kUi),player=ui?Word(ui+0x98):0;if(!player||!soundOk)return;
    __try{reinterpret_cast<void(__thiscall*)(uintptr_t,const char*,uint32_t)>(image+kSound)(player,kSay,0);++sounds;}__except(EXCEPTION_EXECUTE_HANDLER){soundOk=false;}
}
// A screen that has the player's buttons: the map, the pause menu, a device's own screen.
bool ScreenOpen(){
    static const char* const names[]={"hub","pause_menu","game_over_menu","rewire","hacking_game","reaction_game","minigames","terminal_interaction","crafting_screen"};
    const auto ui=Word(image+kUi),list=ui?Word(ui+0x38):0,count=ui?Word(ui+0x3C):0;if(!list||count>200)return false;
    for(uint32_t i=0;i<count;++i){const auto s=Word(list+4*i);if(!s||!Read<uint8_t>(s+0x28))continue;const auto name=Word(s+0x34);
        for(const char* n:names)if(name&&Same(name,n,std::strlen(n)+1))return true;}
    return false;
}
template<class F> void Characters(F&& each){
    const auto world=Word(image+kWorld),manager=world?Word(world+8):0,list=manager?Word(manager+0xD0):0,count=manager?Word(manager+0xD4):0;if(!list||count>256)return;
    for(uint32_t i=0;i<count;++i){const auto body=Word(list+4*i);if(body&&Word(body)==image+kCharacterVt&&each(body))return;}
}
bool Root(uintptr_t body,float out[3]){for(unsigned i=0;i<3;++i){out[i]=Read<float>(body+0x70+4*i,NAN);if(!std::isfinite(out[i]))return false;}return true;}
bool Aim(ping::Mark& m){
    if(!rayOk){why="no_ray";return false;}
    if(!GameState::Get().CameraValid()){why="no_camera";return false;}
    const auto pose=GameState::Get().LocalPose();const float flat=std::cos(pose.pitch);
    const float eye[3]={pose.position.x,pose.position.y,pose.position.z},dir[3]={std::sin(pose.yaw)*flat,std::sin(pose.pitch),std::cos(pose.yaw)*flat};
    const float to[3]={eye[0]+dir[0]*ping::kReachM,eye[1]+dir[1]*ping::kReachM,eye[2]+dir[2]*ping::kReachM};
    const float part=Cast(eye,to);if(part<0){why="ray_failed";return false;}
    const float wall=part*ping::kReachM;float nearest=wall+ping::kBehindM;uintptr_t who=0;float root[3];
    Characters([&](uintptr_t body){const float along=Root(body,root)?ping::Passes(eye,dir,root,nearest):-1.f;if(along>0){nearest=along;who=body;}return false;});
    if(who){m.name[0]=Word(who+0x54);m.name[1]=Word(who+0x58);if(Root(who,root)&&(m.name[0]||m.name[1])){m.at[0]=root[0];m.at[1]=root[1]+1.2f;m.at[2]=root[2];++enemies;return true;}m.name[0]=m.name[1]=0;}
    if(part>=1){why="nothing_there";return false;}
    const float at=wall>0.1f?wall-0.05f:wall;for(unsigned i=0;i<3;++i)m.at[i]=eye[i]+dir[i]*at;
    return true;
}
}
void PingInstall(uintptr_t base){
    if(image)return;image=base;
    const uint8_t ray[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x8B,0x0D},sound[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x81,0xEC,0xDC,0,0,0,0x8B,0x4D,0x08};
    rayOk=Same(base+kRay,ray,sizeof(ray))&&Word(base+kRay+8)==base+kRayWorld;soundOk=Same(base+kSound,sound,sizeof(sound));
    if(!rayOk||!soundOk)AIMP_WARN("ping: native signature mismatch (ray %d, sound %d)",int(rayOk),int(soundOk));
}
void PingPoll(){
    static bool down=false,first=true;static uint32_t keys[4]{};static unsigned count=0;static uint16_t button=0;
    using State=DWORD(WINAPI*)(DWORD,XINPUT_STATE*);static State pad=nullptr;
    const auto& c=Config::Get();if(!c.ping||twin::Active())return;
    if(first){first=false;count=ping::Keys(c.pingKey,keys);button=ping::Pad(c.pingPad);
        if(!count&&!c.pingKey.empty()&&c.pingKey!="none")AIMP_WARN("config: [net] ping_key '%s' names no key",c.pingKey.c_str());
        // The system's own library: this DLL stands in for xinput1_3 itself.
        if(button)if(const auto m=LoadLibraryExW(L"xinput1_4.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32))pad=reinterpret_cast<State>(GetProcAddress(m,"XInputGetState"));}
    DWORD front=0;GetWindowThreadProcessId(GetForegroundWindow(),&front);
    if(front!=GetCurrentProcessId()){down=true;return;}
    bool now=false;for(unsigned i=0;i<count;++i)now|=(GetAsyncKeyState(int(keys[i]))&0x8000)!=0;
    if(pad&&!now){
        // An empty port costs the system a search: asked again once in two seconds.
        static uint32_t absentAt=0;static bool absent=false;const auto t=GetTickCount();
        if(!absent||t-absentAt>2000){XINPUT_STATE s{};absent=pad(0,&s)!=ERROR_SUCCESS;absentAt=t;now=!absent&&(s.Gamepad.wButtons&button)!=0;}}
    if(now&&!down){pressed=true;++presses;}
    down=now;
}
void PingPhase(uintptr_t base,void*,unsigned mode){
    if(!image||base!=image||mode==1||mode==2)return;
    const auto now=GetTickCount();bool say=false,on,asked=pressed.exchange(false);Slot seen[2];
    {Lock l;on=ready&&Config::Get().ping;say=sayIt;sayIt=false;for(auto& s:slots)if(s.active&&(!on||now-s.since>=ping::kShownMs))s.active=false;seen[0]=slots[0];seen[1]=slots[1];}
    if(!on)return;
    if(asked&&now-lastOwn>=ping::kGapMs){
        ping::Mark m;m.sequence=1;
        if(ScreenOpen()){++blocked;why="a_screen_has_the_buttons";}
        else if(Aim(m)){lastOwn=now?now:1;why="marked";say=true;Lock l;m.sequence=++sequence;slots[0]={true,hosts,now,m};seen[0]=slots[0];waiting=m;haveWaiting=true;
            if(sequence==1)AIMP_INFO("ping: this player marked %s at (%.1f, %.1f, %.1f); first of this process",m.name[0]||m.name[1]?"a character":"a place",m.at[0],m.at[1],m.at[2]);}}
    // A marked character is followed by its name, which is the same on both PCs.
    for(unsigned k=0;k<2;++k){auto& s=seen[k];if(!s.active||(!s.mark.name[0]&&!s.mark.name[1]))continue;
        float root[3];bool found=false;Characters([&](uintptr_t body){if(Word(body+0x54)!=s.mark.name[0]||Word(body+0x58)!=s.mark.name[1])return false;found=Root(body,root);return true;});
        if(!found)continue;
        Lock l;if(slots[k].active&&slots[k].mark.sequence==s.mark.sequence){slots[k].mark.at[0]=root[0];slots[k].mark.at[1]=root[1]+1.2f;slots[k].mark.at[2]=root[2];}}
    if(say&&Config::Get().pingSound)Say();
}
void PingTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay){
    ping::Mark m;bool send=false;
    {Lock l;ready=gameplay&&authority&&count;hosts=authority==SteamTransport::Get().SelfSteamId();
        if(!ready){haveWaiting=false;return;}
        send=haveWaiting;m=waiting;haveWaiting=false;}
    if(!send)return;
    uint8_t bytes[ping::kBytes];const auto n=ping::Encode(m,bytes,sizeof(bytes));
    for(unsigned i=0;n&&i<count;++i)if(admitted[i]){if(SteamTransport::Get().Send(admitted[i],bytes,n,P2PSend::Reliable))++sent;else ++sendFailed;}
}
bool PingReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!ping::Is(data,size))return false;
    ping::Mark m;const auto now=GetTickCount();const bool ok=ping::Decode(data,size,m);
    Lock l;++received;
    if(sender!=heardFrom){heardFrom=sender;heardSequence=0;}
    if(!ok||!ready||!Config::Get().ping||(lastHeard&&now-lastHeard<ping::kGapMs/2)){++refused;return true;}
    lastHeard=now?now:1;heardSequence=m.sequence;slots[1]={true,!hosts,now,m};sayIt=true;return true;
}
unsigned PingShown(ping::Shown out[2]){
    const auto now=GetTickCount();unsigned n=0;Lock l;
    for(const auto& s:slots){if(!s.active)continue;const float alpha=ping::Alpha(now-s.since);if(!(alpha>0))continue;
        auto& o=out[n++];o={};o.host=s.host;o.enemy=s.mark.name[0]||s.mark.name[1];std::memcpy(o.at,s.mark.at,12);o.alpha=alpha;o.color=s.host?ping::kHostColor:ping::kFriendColor;}
    return n;
}
bool PingScreenOpen(){return image&&ScreenOpen();}
void PingTwinPress(){pressed=true;++presses;}
std::string PingJson(){
    char row[700];const auto now=GetTickCount();Lock l;const auto& a=slots[0];const auto& b=slots[1];
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"on\":%s,\"ready\":%s,\"presses\":%u,\"why\":\"%s\",\"sent\":%u,\"sendFailed\":%u,\"received\":%u,\"refused\":%u,\"sounds\":%u,\"enemies\":%u,\"blocked\":%u,"
        "\"own\":{\"active\":%s,\"ageMs\":%u,\"at\":[%.2f,%.2f,%.2f],\"name\":\"%08X:%08X\"},\"partner\":{\"active\":%s,\"ageMs\":%u,\"sequence\":%u,\"at\":[%.2f,%.2f,%.2f],\"name\":\"%08X:%08X\"}}",
        Config::Get().ping?"true":"false",ready?"true":"false",presses.load(),why,sent.load(),sendFailed.load(),received.load(),refused.load(),sounds.load(),enemies.load(),blocked.load(),
        a.active?"true":"false",a.active?now-a.since:0,a.mark.at[0],a.mark.at[1],a.mark.at[2],a.mark.name[0],a.mark.name[1],
        b.active?"true":"false",b.active?now-b.since:0,heardSequence,b.mark.at[0],b.mark.at[1],b.mark.at[2],b.mark.name[0],b.mark.name[1]);
    return row;
}
}
