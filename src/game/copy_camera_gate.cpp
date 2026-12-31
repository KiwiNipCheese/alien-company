#include "game/copy_camera_gate.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "game/full_player_copy.h"
#include "game/full_player_paired.h"
#include "game/private_hiding_graph.h"
#include "game/own_view.h"
#include "game/own_effects.h"
#include "game/view_trace.h"
#include "game/beat_relay.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstring>
namespace aimp { namespace {
constexpr uintptr_t kMode=0x33540;
uintptr_t image=0;void* original=nullptr;bool installed=false;
std::atomic<uint32_t> dropped{0},passed{0},own{0},lastCaller{0},lastMode{0};
struct Site {std::atomic<uint32_t> rva{0},count{0};} sites[26];
uint32_t Word(uintptr_t at){uint32_t v=0;__try{v=*reinterpret_cast<const uint32_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){v=0;}return v;}

// pushfd + pushad: edi 0, esi 4, ebp 8, esp 12, ebx 16, edx 20, ecx 24, eax 28, flags 32, return address 36, mode 40, flag 44.
// 1: the call is dropped.
uint32_t __cdecl Decide(const uint32_t* frame){
    FullPlayerNativeContext c;
    if(!FullPlayerCopyContext(c,false)||c.base!=image||!copy_camera::AskedByCopy(c.body,frame[1],Word)){++own;return 0;}
    const uint32_t rva=uint32_t(frame[9]-image),mode=frame[10];
    const bool drop=Config::Get().ownershipCopyCameraGate;
    lastCaller=rva;lastMode=mode;++(drop?dropped:passed);
    for(auto& s:sites){
        uint32_t empty=0;
        if(s.rva.load()!=rva&&!s.rva.compare_exchange_strong(empty,rva)&&empty!=rva)continue;
        if(s.count++==0)AIMP_INFO("copy camera: the partner's action (returns to %08X) asked for this machine's camera mode %u: %s; first of this caller",
            rva,mode,drop?"refused":"LET THROUGH ([ownership] copy_camera_gate=0)");
        break;
    }
    return drop?1:0;
}
__declspec(naked) void Gate(){
    __asm{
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
        jnz refused
        jmp original
    refused:
        xor eax,eax
        ret 8
    }
}
uint8_t Byte(uintptr_t at){uint8_t v=0;__try{v=*reinterpret_cast<const uint8_t*>(at);}__except(EXCEPTION_EXECUTE_HANDLER){v=0;}return v;}
// --- names of the private graphs' cameras ---
constexpr uint32_t kFreeCameraVt=0xDC6914,kBoneAttachedVt=0xEF1A18;
bool named=false;std::atomic<uint32_t> renamed{0};
thread_local bool privateCamera=false;       // a CameraResource of a private graph makes its camera
bool Names(){return Config::Get().ownershipCopyCameraNames;}
// 16FA0 (thiscall entity, linked camera*, type, name, id; ret 10): every camera behaviour's entity asks here for its behaviour (+14).
using BehaviourFn=bool(__thiscall*)(void*,void*,const char*,const char*,uint32_t);BehaviourFn behaviourOriginal=nullptr;
bool __fastcall Behaviour(void* entity,void*,void* linked,const char* type,const char* name,uint32_t id){
    char own[copy_camera::kNameBytes];
    if(type&&!std::strcmp(type,"CameraShake")&&private_hiding_graph::AnyRetained(reinterpret_cast<uintptr_t>(entity))&&OwnEffectsDropShake(type))return false;   // the recoil of the partner's weapon
    if(name&&Names()&&private_hiding_graph::AnyRetained(reinterpret_cast<uintptr_t>(entity))){++renamed;name=copy_camera::PrivateName(own,name);}
    return behaviourOriginal(entity,linked,type,name,id);
}
// 2A8A0 (thiscall behaviour, name; ret 4) and 29310 (thiscall camera, name; ret 4): the names, set again with every change of a parameter.
using NameFn=void(__thiscall*)(void*,const char*);NameFn behaviourNameOriginal=nullptr,cameraNameOriginal=nullptr;
void __fastcall BehaviourName(void* self,void*,const char* name){
    char own[copy_camera::kNameBytes];
    if(Byte(reinterpret_cast<uintptr_t>(self)+0x38)==uint8_t(copy_camera::kMark))name=copy_camera::PrivateName(own,name);
    behaviourNameOriginal(self,name);
}
void __fastcall CameraName(void* self,void*,const char* name){
    char own[copy_camera::kNameBytes];
    if(Byte(reinterpret_cast<uintptr_t>(self)+0xEC)==uint8_t(copy_camera::kMark))name=copy_camera::PrivateName(own,name);
    cameraNameOriginal(self,name);
}
// 24E40 (thiscall CameraResource entity +14, handle*, message*; ret 8) finds its camera by name (33100) or makes it (33ED0).
using MakeFn=bool(__thiscall*)(void*,void*,void*);MakeFn makeOriginal=nullptr;
bool __fastcall Make(void* self,void*,void* handle,void* message){
    const bool before=privateCamera;
    privateCamera=Names()&&private_hiding_graph::AnyRetained(reinterpret_cast<uintptr_t>(self)-0x14);if(privateCamera)++renamed;
    const bool result=makeOriginal(self,handle,message);privateCamera=before;return result;
}
using FindFn=void*(__thiscall*)(void*,const char*);FindFn findOriginal=nullptr;
void* __fastcall FindCamera(void* manager,void*,const char* name){
    char own[copy_camera::kNameBytes];return findOriginal(manager,privateCamera?copy_camera::PrivateName(own,name):name);
}
using CreateFn=void*(__thiscall*)(void*,const char*,const void*,void*);CreateFn createOriginal=nullptr;
void* __fastcall CreateCamera(void* manager,void*,const char* name,const void* place,void* body){
    char own[copy_camera::kNameBytes];return createOriginal(manager,privateCamera?copy_camera::PrivateName(own,name):name,place,body);
}
bool Starts(uintptr_t rva,const uint8_t* bytes,size_t n){__try{return !std::memcmp(reinterpret_cast<const void*>(image+rva),bytes,n);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
template<size_t N> bool Hook(uintptr_t rva,const uint8_t (&bytes)[N],void* detour,void** out){
    return Starts(rva,bytes,N)&&HookFunction(reinterpret_cast<void*>(image+rva),detour,out);
}
bool InstallNames(){
    const uint8_t behaviour[]={0x53,0x56,0x8B,0x74,0x24,0x14,0x57,0x8B,0xF9,0x8B,0x5F,0x1C},name[]={0x56,0x8B,0x74,0x24,0x08,0x57,0x8B,0xF9,0x85,0xF6};
    const uint8_t make[]={0x83,0xEC,0x28,0x56,0x8B,0xF1,0x83,0x7E,0x10,0x00},find[]={0x8B,0x44,0x24,0x04,0x53,0x56,0x57,0x8B,0xF9,0x85,0xC0};
    const uint8_t create[]={0x53,0x55,0x8B,0x6C,0x24,0x0C,0x8B,0xD9,0x85,0xED},body[]={0x53,0x8B,0x5C,0x24,0x08,0x55,0x56,0x8B,0xF1};
    if(!Starts(0x16FA0,behaviour,sizeof(behaviour))||!Starts(0x2A8A0,name,sizeof(name))||!Starts(0x29310,name,sizeof(name))||!Starts(0x24E40,make,sizeof(make))||
       !Starts(0x33100,find,sizeof(find))||!Starts(0x33ED0,create,sizeof(create))||!Starts(0x29220,body,sizeof(body)))return false;
    // The setters first: a name that is marked must stay marked.
    return Hook(0x2A8A0,name,reinterpret_cast<void*>(&BehaviourName),reinterpret_cast<void**>(&behaviourNameOriginal))&&
        Hook(0x29310,name,reinterpret_cast<void*>(&CameraName),reinterpret_cast<void**>(&cameraNameOriginal))&&
        Hook(0x33100,find,reinterpret_cast<void*>(&FindCamera),reinterpret_cast<void**>(&findOriginal))&&
        Hook(0x33ED0,create,reinterpret_cast<void*>(&CreateCamera),reinterpret_cast<void**>(&createOriginal))&&
        Hook(0x24E40,make,reinterpret_cast<void*>(&Make),reinterpret_cast<void**>(&makeOriginal))&&
        Hook(0x16FA0,behaviour,reinterpret_cast<void*>(&Behaviour),reinterpret_cast<void**>(&behaviourOriginal));
}
// --- the watch ---
copy_camera::Watch watch;
std::atomic<uint32_t> framesOwn{0},framesCopy{0},framesElse{0},givenBack{0},onCopyMs{0};std::atomic<int> viewOf{-1};
uint32_t onCopySince=0,quietAt=0;char shownName[copy_camera::kNameBytes]{};
bool InImage(uint32_t vt){return vt>image+0x1000&&vt<image+0x1400000;}
// The camera the picture comes from; while one gives way to another, the one it goes to (32E10: manager +1E4 blends, +1EC from +2C to +30).
uintptr_t ShownCamera(uintptr_t manager){
    const auto now=Word(manager+0x1D8),blend=Word(manager+0x1EC);
    return blend&&Byte(blend+0x78)&&now==Word(manager+0x1E4)&&Word(blend+0x30)?Word(blend+0x30):now;
}
bool HangsOn(uintptr_t camera,uintptr_t body){
    if(Word(camera+0x148)==body)return true;
    const auto list=Word(camera+0xBC),n=Word(camera+0xC0);
    for(unsigned i=0;list&&i<n&&i<24;++i){const auto b=Word(list+i*4);if(b&&Word(b)==image+kBoneAttachedVt&&Word(b+0xE4)==body)return true;}
    return false;
}
// A private camera is never shown; its behaviour must not keep a body that may go.
void LetGoOfBodies(uintptr_t manager,uint32_t now){
    if(!renamed.load(std::memory_order_relaxed)||uint32_t(now-quietAt)<500)return;quietAt=now;
    const auto list=Word(manager+0x6C),n=Word(manager+0x70);
    for(unsigned i=0;list&&i<n&&i<4096;++i){const auto b=Word(list+i*4);
        if(b&&Word(b)==image+kBoneAttachedVt&&Byte(b+0x38)==uint8_t(copy_camera::kMark)&&Word(b+0xE4))*reinterpret_cast<volatile uint32_t*>(b+0xE4)=0;}
}
}
// --- this player's own narrow view (own_view.h) ---
namespace {
namespace ov=own_view;
constexpr uint32_t kAuthored=0xEADB58;
ov::Cameras ownCameras;ov::Watch ownWatch;ov::Cut ownCut;
uint32_t ownGeneration=0,ownTogether=0;std::atomic<uint32_t> ownLifted{0},ownGivenUp{0},ownHeldMs{0};std::atomic<bool> loseFinished{false};std::atomic<uint32_t> lost{0};
char ownLast[200]="none";
bool ReadWord(uintptr_t at,uint32_t* out){__try{*out=*reinterpret_cast<const uint32_t*>(at);return true;}__except(EXCEPTION_EXECUTE_HANDLER){*out=0;return false;}}
float Metres(uintptr_t at){float v=0;const uint32_t w=Word(at);std::memcpy(&v,&w,4);return v==v?v:0;}
bool NameIs(uintptr_t camera,const char* want){char name[copy_camera::kNameBytes]{};
    __try{std::memcpy(name,reinterpret_cast<const void*>(camera+0xEC),sizeof(name)-1);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}return !std::strcmp(name,want);}
bool PairOf(uintptr_t entity,uint32_t pair[2]){using Pair=uint32_t*(__thiscall*)(void*,uint32_t*);        // 4C3360: an entity's script pair
    __try{reinterpret_cast<Pair>(image+0x4C3360)(reinterpret_cast<void*>(entity),pair);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void OwnView(uint32_t now){
    if(const auto generation=CharacterSpawnGeneration();generation!=ownGeneration){ownGeneration=generation;ownCameras={};ownWatch={};ownCut={};}
    const auto manager=Word(Word(image+0x12F0C88)+0x58);const auto script=reinterpret_cast<void*>(Word(image+0x134EF40));
    const auto own=npc_position_native::NativePlayer(image,ReadWord);if(!manager||!script||!own)return;
    const uint32_t request=Word(own+0x3570),action=Word(own+0x36C),kind=action&&Word(action)>image?uint32_t(Word(action)-image):0;
    const bool living=(Word(own+0x33C)&0xFFFF)!=0,authored=kind==kAuthored;
    if(authored)ownWatch.Authored(now);
    if(ownCut.See(authored,request?Word(request+0x3C):0,request?Word(request+0x40):0,kind,now)&&living){
        const uint32_t next=Word(own+0x3574);
        _snprintf_s(ownLast,sizeof(ownLast),_TRUNCATE,"%08X:%08X after %u ms, then action %06X, output%s%s%s",ownCut.leaf,ownCut.parent,ownCut.seenAt-ownCut.startedAt,ownCut.action,
            ownCut.stopped?" stop_applied":"",ownCut.interrupted?" Interrupted":"",ownCut.stopped||ownCut.interrupted?"":" none");
        AIMP_INFO("own animation: %s; no \"finished\". Its command %08X:%08X state %u kind %u, the next %08X:%08X kind %u; action now %06X, HP %u, interaction %08X:%08X",ownLast,
            request?Word(request+0x3C):0,request?Word(request+0x40):0,request?Word(request+0x2C):0,request?Word(request+0x28):0,next?Word(next+0x3C):0,next?Word(next+0x40):0,next?Word(next+0x28):0,
            kind,Word(own+0x33C)&0xFFFF,Word(own+own_interaction::kLeaf),Word(own+own_interaction::kParent));}
    // Alone it is retail's own business: only in a world where a partner was.
    FullPlayerNativeContext c;if(FullPlayerCopyContext(c,false)&&c.body)ownTogether=ownGeneration;
    if(ownTogether!=ownGeneration||!Config::Get().ownershipOwnLookWatch)return;
    const auto camera=ShownCamera(manager);const auto vt=camera?Word(camera):0;
    ov::State s;s.movement=living&&ov::Ordinary(kind);s.shown=InImage(vt)&&vt!=image+kFreeCameraVt&&NameIs(camera,"1st_person_animated");
    s.interaction=Word(own+own_interaction::kLeaf);s.x=Metres(own+0x70);s.z=Metres(own+0x78);
    const auto step=ownWatch.See(ownCameras,s,now);if(step==ov::Step::None)return;
    const uint32_t parent=ownWatch.parent;
    if(step==ov::Step::GiveUp){++ownGivenUp;AIMP_WARN("own view: the narrow camera of device %08X does not go; left alone",parent);return;}
    // The way its own Stop_camera goes: the camera off, with it the limits, and both ready for the next use. The vent's interaction hangs on the same end.
    const char* why=step==ov::Step::Lift?BeatRelayCallPin(script,ov::kOnce,parent,ov::kReset):BeatRelayCallPin(script,ov::kCamera,parent,ov::kDeactivate);
    const uint32_t held=Word(own+own_interaction::kParent);
    if(s.interaction==ov::kVentInteraction)BeatRelayCallPin(script,s.interaction,held,own_interaction::kStop);
    if(step==ov::Step::Lift){++ownLifted;ownHeldMs=ownWatch.heldMs;}
    AIMP_WARN("own view: this player walks with the narrow camera of device %08X (its look limits) still on for %u ms%s; its own stop is called%s: %s (%u so far; last cut animation: %s)",parent,
        ownWatch.heldMs,s.interaction==ov::kVentInteraction?", and the vent's interaction still holds it":"",step==ov::Step::Lift?"":" again, the camera itself",why?why:"called",ownLifted.load(),ownLast);
}
}
bool OwnViewOutput(uintptr_t entity,uint32_t key){
    if(!named||!entity||(key!=ov::kOn&&key!=ov::kOff&&key!=ov::kFinished&&key!=ov::kStopped&&key!=ov::kInterrupted))return false;
    const uint32_t leaf=Word(entity+0xC);const bool camera=key==ov::kOn||key==ov::kOff;
    if(camera?leaf!=ov::kCamera:leaf!=ownCut.leaf||!ownCut.playing)return false;
    uint32_t pair[2]{};if(private_hiding_graph::AnyRetained(entity)||!PairOf(entity,pair)||pair[0]!=leaf)return false;
    if(key==ov::kOn){ownCameras.On(pair[1],GetTickCount());return false;}
    if(key==ov::kOff){ownCameras.Off(pair[1]);return false;}
    if(key==ov::kFinished&&leaf==ov::kEnterVent&&pair[1]==ownCut.parent&&loseFinished.exchange(false)){++lost;AIMP_WARN("own view: twin: the climb's \"finished\" is dropped");return true;}
    ownCut.Output(pair[0],pair[1],key);return false;
}
const char* OwnViewTwinCommand(const std::string& command){
    if(!twin::Active())return "twin_only";
    if(command.substr(command.find(':')+1)!="lose-finished")return "view_bad_argument";
    loseFinished=true;return "view_finished_will_be_lost";
}
void CopyCameraWatch(){
    ViewTraceFrame();
    if(!named)return;
    OwnView(GetTickCount());
    const auto manager=Word(Word(image+0x12F0C88)+0x58);const auto now=GetTickCount();if(!manager)return;
    LetGoOfBodies(manager,now);
    FullPlayerNativeContext c;const auto camera=ShownCamera(manager);const auto vt=camera?Word(camera):0;
    if(!FullPlayerCopyContext(c,false)||c.base!=image||!c.body||!c.local||!InImage(vt)||vt==image+kFreeCameraVt){watch.Due(false,now);onCopySince=0;viewOf=-1;return;}
    const bool copy=HangsOn(camera,c.body);const auto body=Word(camera+0x148);
    viewOf=copy?1:body==c.local?0:2;++(copy?framesCopy:body==c.local?framesOwn:framesElse);
    if(copy){if(!onCopySince)onCopySince=now?now:1;onCopyMs=(std::max)(onCopyMs.load(),uint32_t(now-onCopySince));}else onCopySince=0;
    __try{std::memcpy(shownName,reinterpret_cast<const void*>(camera+0xEC),sizeof(shownName)-1);}__except(EXCEPTION_EXECUTE_HANDLER){shownName[0]=0;}
    for(char& ch:shownName)if(ch&&(ch<32||ch>126||ch=='"'||ch=='\\'))ch='?';
    if(!watch.Due(copy,now)||!Config::Get().ownershipCopyCameraWatch)return;
    using BodyFn=void(__thiscall*)(void*,void*);        // 29220: the camera's body and that of every behaviour of it
    __try{reinterpret_cast<BodyFn>(image+0x29220)(reinterpret_cast<void*>(camera),reinterpret_cast<void*>(c.local));}__except(EXCEPTION_EXECUTE_HANDLER){return;}
    if(++givenBack<=20)AIMP_WARN("copy camera: this player's view (camera \"%s\") hung on the partner's body for %u ms; given back (%u so far)",shownName,copy_camera::kWatchMs,givenBack.load());
}
void CopyCameraGateInstall(uintptr_t base){
    if(installed)return;
    image=base;
    // push ebp; mov ebp,esp; and esp,-40; sub esp,34; push ebx; push esi; mov esi,ecx; mov eax,[esi+1E0]; mov ecx,[ebp+8]
    const uint8_t enter[]={0x55,0x8B,0xEC,0x83,0xE4,0xC0,0x83,0xEC,0x34,0x53,0x56,0x8B,0xF1,0x8B,0x86,0xE0,0x01,0,0,0x8B,0x4D,0x08};
    bool same=false;__try{same=!std::memcmp(reinterpret_cast<const void*>(base+kMode),enter,sizeof(enter));}__except(EXCEPTION_EXECUTE_HANDLER){}
    installed=same&&HookFunction(reinterpret_cast<void*>(base+kMode),reinterpret_cast<void*>(&Gate),&original);
    if(!installed)AIMP_WARN("copy camera: native signature mismatch at 33540; the partner's actions can take this machine's view");
    else AIMP_INFO("copy camera: gate installed at 33540, refusing=%d",int(Config::Get().ownershipCopyCameraGate));
    named=InstallNames();
    if(!named)AIMP_WARN("copy camera: native signature mismatch in the camera names; the partner's hiding can take this player's cupboard view");
    else AIMP_INFO("copy camera: names of the private graphs' cameras: %s; watch %s",Names()?"own":"SHARED ([ownership] copy_camera_names=0)",Config::Get().ownershipCopyCameraWatch?"on":"off");
}
std::string CopyCameraGateJson(){
    char row[1100];_snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"names\":%s,\"renamed\":%u,\"view\":%d,\"camera\":\"%s\",\"framesOwn\":%u,\"framesCopy\":%u,\"framesElse\":%u,"
        "\"onCopyMs\":%u,\"givenBack\":%u,\"ownLook\":{\"on\":%u,\"device\":\"%08X\",\"lifted\":%u,\"heldMs\":%u,\"gaveUp\":%u,\"cuts\":%u,\"lost\":%u,\"last\":\"%s\"},\"dropped\":%u,\"passed\":%u,\"own\":%u,\"lastCaller\":\"%08X\",\"lastMode\":%u,\"callers\":{",
        installed?"true":"false",named?"true":"false",renamed.load(),viewOf.load(),shownName,framesOwn.load(),framesCopy.load(),framesElse.load(),onCopyMs.load(),givenBack.load(),
        ownCameras.count,ownCameras.count?ownCameras.parents[ownCameras.count-1]:0,ownLifted.load(),ownHeldMs.load(),ownGivenUp.load(),ownCut.cuts,lost.load(),ownLast,dropped.load(),passed.load(),own.load(),lastCaller.load(),lastMode.load());
    std::string out=row;bool first=true;
    for(auto& s:sites)if(s.rva.load()){_snprintf_s(row,sizeof(row),_TRUNCATE,"%s\"%06X\":%u",first?"":",",s.rva.load(),s.count.load());out+=row;first=false;}
    return out+"}}";
}
}