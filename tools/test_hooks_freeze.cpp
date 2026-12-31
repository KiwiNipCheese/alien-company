// The vendored MinHook itself (vendor/minhook/src/hook.c): enabling a hook suspends every other thread, whatever each is doing at
// that moment. One may be inside the loader (the game at startup) or inside a hooked CloseHandle that has a lock
// (game/level_overlay.cpp). Neither may keep the freeze waiting: nobody would ever be resumed. A child process takes the risk.
#include "MinHook.h"
#include <windows.h>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
__declspec(noinline) static int Target(int v){volatile int x=v;x=x+3;x=x*2;return x;}
__declspec(noinline) static int Second(int v){volatile int x=v;x=x+5;x=x*3;return x;}
static int (*volatile callTarget)(int)=&Target;static int (*volatile callSecond)(int)=&Second;
static int (*originalTarget)(int)=nullptr;static int (*originalSecond)(int)=nullptr;
static int Detour(int v){return originalTarget(v)+1;}
static int SecondDetour(int v){return originalSecond(v)+1;}
static HANDLE held=nullptr;
static DWORD WINAPI InTheLoader(void*){
    using Lock=LONG(NTAPI*)(ULONG,ULONG*,ULONG_PTR*);ULONG_PTR cookie=0;
    const auto lock=reinterpret_cast<Lock>(GetProcAddress(GetModuleHandleA("ntdll.dll"),"LdrLockLoaderLock"));
    if(!lock||lock(0,nullptr,&cookie)<0)return 1;SetEvent(held);Sleep(INFINITE);return 0;}
static SRWLOCK files=SRWLOCK_INIT;static BOOL (WINAPI* originalClose)(HANDLE)=nullptr;
static BOOL WINAPI Close(HANDLE h){AcquireSRWLockExclusive(&files);ReleaseSRWLockExclusive(&files);return originalClose(h);}
// Almost always inside its lock, and out of it again after a moment, unless it is stopped there.
static DWORD WINAPI InTheOverlay(void*){for(;;){AcquireSRWLockExclusive(&files);SetEvent(held);for(volatile int i=0;i<200000;i=i+1);ReleaseSRWLockExclusive(&files);SwitchToThread();}}
static DWORD WINAPI Loads(void*){for(;;){if(HMODULE m=LoadLibraryA("winmm.dll"))FreeLibrary(m);if(HMODULE m=LoadLibraryA("msimg32.dll"))FreeLibrary(m);}}
static void* P(int (*f)(int)){return reinterpret_cast<void*>(f);}
static int Child(const std::string& what){
    held=CreateEventA(nullptr,TRUE,FALSE,nullptr);
    if(MH_Initialize()!=MH_OK||MH_CreateHook(P(&Target),P(&Detour),reinterpret_cast<void**>(&originalTarget))!=MH_OK)return 2;
    if(what=="overlay"){
        if(MH_CreateHook(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleA("kernel32.dll"),"CloseHandle")),reinterpret_cast<void*>(&Close),
               reinterpret_cast<void**>(&originalClose))!=MH_OK||MH_EnableHook(MH_ALL_HOOKS)!=MH_OK)return 3;
        CreateThread(nullptr,0,&InTheOverlay,nullptr,0,nullptr);if(WaitForSingleObject(held,3000))return 7;
        if(MH_CreateHook(P(&Second),P(&SecondDetour),reinterpret_cast<void**>(&originalSecond))!=MH_OK||MH_EnableHook(P(&Second))!=MH_OK||callSecond(1)!=19)return 4;
        return 0;
    }
    if(what=="loader"){CreateThread(nullptr,0,&InTheLoader,nullptr,0,nullptr);if(WaitForSingleObject(held,3000))return 5;}
    else{for(int i=0;i<6;++i)CreateThread(nullptr,0,&Loads,nullptr,0,nullptr);Sleep(5);}
    return MH_EnableHook(P(&Target))==MH_OK&&callTarget(1)==9?0:6;
}
// 0 as it should be, 100 it hangs, else what the child says.
static unsigned Run(const char* what){
    char self[MAX_PATH]{};GetModuleFileNameA(nullptr,self,MAX_PATH);std::string line=std::string("\"")+self+"\" "+what;
    STARTUPINFOA si{sizeof(si)};PROCESS_INFORMATION pi{};
    if(!CreateProcessA(self,line.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi))return 99;
    DWORD code=100;if(WaitForSingleObject(pi.hProcess,5000)==WAIT_OBJECT_0)GetExitCodeProcess(pi.hProcess,&code);
    else{TerminateProcess(pi.hProcess,100);WaitForSingleObject(pi.hProcess,2000);}
    CloseHandle(pi.hThread);CloseHandle(pi.hProcess);return code;
}
int main(int argc,char** argv){
    // Not an ordinary exit: the loader is still locked, and that would wait for it.
    if(argc>1){const int code=Child(argv[1]);TerminateProcess(GetCurrentProcess(),unsigned(code));}
    unsigned rounds=8;if(const char* n=std::getenv("AIMP_FREEZE_ROUNDS"))rounds=unsigned(std::atoi(n));
    const unsigned loader=Run("loader"),overlay=Run("overlay");unsigned hung=0,wrong=0;
    for(unsigned i=0;i<rounds;++i){const auto c=Run("loads");hung+=c==100;wrong+=c&&c!=100;}
    std::printf("hook freeze: a thread in the loader %u, in a hooked CloseHandle %u, threads loading modules %u of %u hung, %u wrong (0: fine, 100: hung)\n",
        loader,overlay,hung,rounds,wrong);
    std::fflush(stdout);assert(!loader&&!overlay&&!hung&&!wrong);return 0;
}
