#include "net/alive_beat.h"
#include "net/joinable_policy.h"
#include "net/transport.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstring>

namespace aimp { namespace {
constexpr uint32_t kMagic=0x31564C41;            // "ALV1"
struct Beat {uint32_t magic=kMagic,process=0,serial=0;};
std::atomic<uint64_t> target{0};std::atomic<bool> running{false};std::atomic<uint32_t> sent{0};
HANDLE thread=nullptr,stop=nullptr;              // session tick only
uint64_t anyFrom=0;uint32_t anyAt=0,waitsSince=0;  // the same thread
uint64_t heardFrom=0;uint32_t heardAt=0,heardProcess=0,heardCount=0;bool silent=false;   // session tick only; real time, not the session clock
DWORD WINAPI Run(void*){
    Beat beat;beat.process=GetCurrentProcessId();
    while(WaitForSingleObject(stop,joinable::kBeatMs)==WAIT_TIMEOUT){
        const auto to=target.load();if(!to)continue;
        beat.serial=++sent;SteamTransport::Get().SendBeat(to,&beat,sizeof(beat));
    }
    return 0;
}
uint32_t Now(){return uint32_t(GetTickCount64());}
}
void AliveBeatTo(uint64_t host){
    if(!target.load()&&host)waitsSince=Now();   // silence before anybody waited says nothing: neither side beats while both play
    target=host;
    if(!host||running)return;
    if(!stop)stop=CreateEventA(nullptr,TRUE,FALSE,nullptr);
    if(!stop)return;
    ResetEvent(stop);thread=CreateThread(nullptr,64*1024,&Run,nullptr,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr);
    if(!thread){static bool told=false;if(!told){told=true;AIMP_WARN("alive beat: no thread (%lu); a host that waits for this game judges it by its frames",GetLastError());}return;}
    // A PC that is busy loading must not starve it: that is all it is for.
    SetThreadPriority(thread,THREAD_PRIORITY_ABOVE_NORMAL);running=true;
}
void AliveBeatStop(){
    target=0;if(!running)return;
    SetEvent(stop);WaitForSingleObject(thread,2000);CloseHandle(thread);thread=nullptr;running=false;
}
void AliveBeatHeard(uint64_t sender){anyFrom=sender;anyAt=Now();}
bool AliveBeatHeardLately(uint64_t other){return other&&other==anyFrom&&int32_t(Now()-anyAt)<30000;}
bool AliveBeatReceive(uint64_t sender,const uint8_t* data,unsigned size){
    Beat beat;if(!data||size!=sizeof(beat))return false;
    std::memcpy(&beat,data,sizeof(beat));if(beat.magic!=kMagic)return false;
    if(sender!=heardFrom||beat.process!=heardProcess){heardFrom=sender;heardProcess=beat.process;heardCount=0;
        AIMP_INFO("alive beat: the other game's process %u speaks while one of the two is on its way in",beat.process);}
    heardAt=Now();++heardCount;silent=false;return true;
}
bool AliveBeatThere(uint64_t friendId){
    const bool ever=heardCount&&heardFrom==friendId;
    const uint32_t from=ever&&int32_t(waitsSince-heardAt)>0?waitsSince:heardAt;
    const bool there=joinable::FriendThere(from,ever,Now());
    if(!there&&!silent){silent=true;AIMP_WARN("alive beat: nothing from the other game's process %u for %u ms; this game does not wait for it",heardProcess,Now()-heardAt);}
    return there;
}
}
