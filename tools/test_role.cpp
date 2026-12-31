#include "net/role_policy.h"
#include "core/relaunch_model.h"
#include "render/hud_notice_policy.h"
#include <cassert>
#include <cstdio>
#include <string>
#include <windows.h>
using namespace aimp;using role::Resolve;using role::Start;using role::Role;
namespace m=relaunch_model;
static Start From(const wchar_t* line,const char* mode="auto",const char* relaunchedAs=""){Start s;s.mode=mode;s.joinWord=m::ContainsConnectLobby(line);s.relaunchedAs=relaunchedAs;return s;}
static bool Is(const Role& r,const char* mode,bool alpha,bool lobby){return r.mode==mode&&r.alpha==alpha&&r.lobby==lobby;}
// A real process, started with that tail on its command line, answers which side it is: 1 host, 2 client.
static DWORD Started(const wchar_t* tail){
    wchar_t self[MAX_PATH]{};GetModuleFileNameW(nullptr,self,MAX_PATH);std::wstring line=L"\""+std::wstring(self)+L"\""+tail;
    SetEnvironmentVariableW(L"AIMP_TEST_ROLE",L"1");STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};DWORD code=0;
    assert(CreateProcessW(nullptr,&line[0],nullptr,nullptr,FALSE,0,nullptr,nullptr,&si,&pi));
    WaitForSingleObject(pi.hProcess,10000);GetExitCodeProcess(pi.hProcess,&code);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);SetEnvironmentVariableW(L"AIMP_TEST_ROLE",nullptr);return code;}
int main(){
    if(GetEnvironmentVariableW(L"AIMP_TEST_ROLE",nullptr,0)){const auto r=Resolve(From(GetCommandLineW()));return r.mode=="host"?1:r.mode=="client"&&!r.lobby?2:3;}
    assert(Started(L"")==1&&Started(L" +connect_lobby 109775241234567890")==2&&Started(L" -windowed")==1);
    // Command lines as Steam makes them.
    const wchar_t* plain=L"\"E:\\Steam Library\\Alien Isolation\\AI.exe\"";
    const wchar_t* join=L"\"E:\\Steam Library\\Alien Isolation\\AI.exe\" +connect_lobby 109775241234567890";
    assert(Is(Resolve(From(plain)),"host",true,true)&&Is(Resolve(From(join)),"client",true,false));
    assert(Is(Resolve(From(L"AI.exe -windowed +CONNECT_LOBBY  7 -x")),"client",true,false)&&Is(Resolve(From(L"AI.exe +connect_lobby")),"client",true,false)&&Is(Resolve(From(L"")),"host",true,true));
    // The next day: the same file, a normal start. An address left in the file names nobody any more.
    {auto s=From(plain);s.peer=76561198000000001ull;assert(Resolve(s).peer==0);s=From(join);s.peer=5;assert(Resolve(s).peer==0);}
    // The mod's own relaunch: its command line has no lobby, its record the side; and what may be left on the line does not count.
    assert(!m::ContainsConnectLobby(m::StripConnectLobby(join)));
    assert(Is(Resolve(From(m::StripConnectLobby(join).c_str(),"auto","client")),"client",true,false)&&Is(Resolve(From(plain,"auto","host")),"host",true,true)&&Is(Resolve(From(join,"auto","host")),"host",true,true));
    // ... and the relaunch's own overrides on top of that keep the side and bring the partner's address.
    for(const char* side:{"host","client"}){m::Record record;record.role=side;record.transport="steam";record.peer=76561198000000001ull;
        const auto r=Resolve(From(plain,"auto",side));const auto o=m::ChooseOverrides(r.peer,r.mode,r.lobby,"steam",&record);
        assert(o.mode==side&&o.lobbyEnabled==(record.role=="host")&&o.peerSteamId==record.peer&&!o.modeChanged);
        record.peer=0;const auto lost=m::ChooseOverrides(r.peer,r.mode,r.lobby,"steam",&record);assert(lost.mode==side);}     // an unusable address does not turn the side round
    // An aimp.ini of before.
    for(const wchar_t* line:{plain,join}){
        for(const char* mode:{"host","client"}){auto s=From(line,mode);s.alpha=true;s.lobby=mode[0]=='h';s.peer=9;const auto r=Resolve(s);assert(Is(r,mode,true,s.lobby)&&r.peer==9);}
        auto s=From(line,"somebody");s.alpha=true;assert(Is(Resolve(s),"somebody",true,false));}
    assert(Is(Resolve(From(plain,"off")),"off",false,false)&&Is(Resolve(From(join,"off")),"client",true,false)&&Is(Resolve(From(plain,"off","client")),"off",false,false));
    {auto s=From(join);s.steam=false;s.peer=3;const auto r=Resolve(s);assert(r.mode=="host"&&r.peer==3);s.mode="off";assert(Resolve(s).mode=="off");}   // no Steam, no invite
    // A click on Join Game while the game runs: words, nothing else.
    using C=role::Clicked;assert(C::What(0,false,false)==C::Say::Nothing&&C::What(5,true,false)==C::Say::Nothing&&C::What(5,false,false)==C::Say::CloseAndJoin&&C::What(5,false,true)==C::Say::HasCompany);
    hud_notice::Input in;in.joinClicked=1;assert(hud_notice::Text(in).find("close this game")!=std::string::npos);in.joinClicked=2;assert(hud_notice::Text(in).find("Your co-op game goes on")!=std::string::npos);
    in.down=true;in.returnInMs=5000;assert(hud_notice::Text(in).find("You are down")==0);
    std::puts("role: Join Game is the friend, every other start the host, a relaunch keeps its side PASS");
}