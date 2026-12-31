#include "game/loading_screen.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uintptr_t kCompare=0x43B0DA,kSeconds=0xEF9A74;   // 0F 2F 05 <address>: comiss xmm0,[EF9A74]; then 76 4A (jbe: not yet)
constexpr float kRetail=5.f,kShort=0.5f;
alignas(4) volatile float seconds=kRetail;                 // read by the loading screen's thread on every turn of its loop
constexpr uintptr_t kInterface=0x134A78C,kStop=0x134A798,kRunning=0x134A79C,kOpen=0x1242075;   // 43AF50, the loading screen's thread
constexpr uint32_t kDone=0xC8,kMayClose=0xC9,kShownS=0xD0;
std::atomic<unsigned> told{0};
bool tried=false,installed=false;std::atomic<unsigned> shortened{0};
bool Copy(uintptr_t at,void* out,size_t n){__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;return Copy(at,&v,4)?v:0;}
uint8_t Byte(uintptr_t at){uint8_t v=0;return Copy(at,&v,1)?v:0;}
// The UI's screens: an array of them at +38, their number at +3C, each one's name at +34.
uintptr_t Screen(uintptr_t base){
    const auto ui=Word(base+kInterface),screens=ui?Word(ui+0x38):0,count=ui?Word(ui+0x3C):0;if(!screens||count>64)return 0;
    for(uint32_t i=0;i<count;++i){const auto s=Word(screens+4*i);char name[12]{};
        if(s&&Copy(Word(s+0x34),name,sizeof(name))&&!std::memcmp(name,"load_screen",12))return s;}
    return 0;
}
// Called from Present, which that thread's own loop draws with: nothing else touches the screen meanwhile.
void CloseTheSign(uintptr_t base){
    if(!Word(base+kStop)||!Word(base+kRunning)||!Byte(base+kOpen))return;
    const auto s=Screen(base);float shown=0;if(!s||Byte(s+kDone)||Byte(s+kMayClose)||!Copy(s+kShownS,&shown,4)||!(shown>kShort))return;
    __try{*reinterpret_cast<volatile uint8_t*>(s+kMayClose)=1;++told;}__except(EXCEPTION_EXECUTE_HANDLER){}
}
}
void LoadingScreenInstall(){
    if(tried)return;tried=true;
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    uint8_t code[9]{},want[9]={0x0F,0x2F,0x05,0,0,0,0,0x76,0x4A};const uint32_t address=uint32_t(base+kSeconds);std::memcpy(want+3,&address,4);
    float value=0;
    if(!Copy(base+kCompare,code,sizeof(code))||std::memcmp(code,want,sizeof(code))||!Copy(base+kSeconds,&value,4)||value!=kRetail){
        AIMP_WARN("loading screen: its minimum time is not where it was expected; it stays at 5 s");return;}
    // Only the operand: the 5.0 itself is shared with other code. Nothing loads yet, and the four bytes are the address of the same value.
    const uint32_t own=uint32_t(reinterpret_cast<uintptr_t>(&seconds));DWORD before=0;auto* at=reinterpret_cast<void*>(base+kCompare+3);
    if(!VirtualProtect(at,4,PAGE_EXECUTE_READWRITE,&before)){AIMP_WARN("loading screen: the code cannot be changed (%lu)",GetLastError());return;}
    std::memcpy(at,&own,4);DWORD ignored=0;VirtualProtect(at,4,before,&ignored);FlushInstructionCache(GetCurrentProcess(),at,4);
    installed=true;AIMP_INFO("loading screen: its minimum time can be set (retail 5 s)");
}
void LoadingScreenShort(bool on){
    const float want=on?kShort:kRetail;if(!installed)return;
    if(on)CloseTheSign(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)));
    if(seconds==want)return;
    seconds=want;if(on)++shortened;AIMP_INFO("loading screen: at least %.1f s from now on",want);
}
std::string LoadingScreenJson(){
    char out[120];_snprintf_s(out,sizeof(out),_TRUNCATE,"{\"installed\":%s,\"minimumS\":%.1f,\"shortened\":%u,\"signsClosed\":%u}",installed?"true":"false",double(seconds),shortened.load(),told.load());return out;}
}
