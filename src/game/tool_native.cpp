#include "game/tool_native.h"
#include "game/access_native.h"
#include "game/npc_position_native.h"
#include "game/door_use_source.h"
#include "game/door_trace.h"
#include "game/door_catalog.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "net/session_timeouts.h"
#include "core/log.h"
#include "core/hooks.h"
#include "core/code_signature.h"
#include <algorithm>
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp {namespace {
uintptr_t base=0;bool installed=false;
std::atomic<bool> revoked{true};
// [net] tool_refusal_recover (ToolNativeConfigure). Read under CATHODE where it matters.
std::atomic<bool> recoverRefusals{false};
uint32_t wins=0,syncs=0;   // captured native wins / LogicAll syncs (twin status)
bool Copy(uintptr_t at,void* out,size_t n){__try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(base&&Word(base+0x134EF40)){
    section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    if(!Word(base+0x134EF40)){LeaveCriticalSection(section);section=nullptr;}}}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
// CATHODE is the sole native/state lock. No separate bookkeeping lock is held
// over engine calls, callbacks or reference destructors.
using Method=bool(__thiscall*)(void*,void*,void*);
using Output=void(__thiscall*)(void*,void*,void*,double);
using Assign=void*(__thiscall*)(void*,const void*);
using Callback=void*(__thiscall*)(void*,void*,void*,unsigned,unsigned,void*);
using Matrix=void*(__thiscall*)(void*,float*);
Method originalFalse=nullptr;Output originalWin=nullptr,originalSynced=nullptr;
Assign assignHandle=nullptr,assignTrigger=nullptr;Callback makeCallback=nullptr;Matrix worldMatrix=nullptr;
ToolNativeSnapshot state;tool_wire::LoadKey load;tool_wire::Epoch localEpoch,peerEpoch;uint64_t peerId=0,nextTransaction=0;
struct Player {uint32_t body=0,id=0,leaf=0,parent=0,link=0,manager=0,pool=0,world=0;} player;
struct Binding {npc_position_native::LogicalBinding mechanism,package,hacking,all;DoorPathSnapshot door;};
Binding known[tool_catalog::Capacity]{};bool observed[tool_catalog::Capacity]{};
// From the minigame's win to the end of the interaction (LogicAll's second pin), and from there to the lock's own switch:
// the player's animations and any hitch lie between. The retained callbacks prove the chain, not the clock.
constexpr uint32_t WinLifeMs=30000;
struct Source {Binding binding;uint32_t won=0,synced=0,message=0;bool win=false;} sources[tool_catalog::Capacity];
struct Apply {Binding binding;FullPlayerNativeContext remoteOwner;bool check=false,remote=false,dispatched=false,unread=false;uint32_t dispatchUntil=0,until=0;} apply;
void Fail(const char* why){state.failed=true;state.open=false;state.reason=why;revoked.store(true,std::memory_order_release);}
bool WorldCurrent(){return state.generation&&state.generation==CharacterSpawnGeneration()&&player.manager&&player.pool&&
    Word(base+0x134EF40)==player.manager&&Word(base+0x134EF3C)==player.pool&&Word(base+0x12F0C88)==player.world;}
bool LocalCurrent(bool interaction){return WorldCurrent()&&player.body&&npc_position_native::NativePlayer(base,Read)==player.body&&
    Word(player.body)==base+0xEF5D80&&Word(player.body+0x50)==player.id&&Word(player.body+0x54)==player.leaf&&
    Word(player.body+0x58)==player.parent&&Word(player.body+0x7C8)==player.link&&
    (!interaction||((Word(player.body+0x33C)&0xffff)&&!(Word(player.body+0x294)>>24)&&!FullPlayerBootstrapInputHeld(player.body)));}
uint32_t Combine(uint32_t a,uint32_t b){if(!b)return a;if(!a)return b;uint64_t v=uint64_t(a)|(uint64_t(b)<<32);v=~v+v*262144;v=(v^(v>>31))*21;v=(v^(v>>11))*65;return uint32_t((v>>22)^v);}
bool Resolve(unsigned index,tool_catalog::Node node,uint32_t vt,npc_position_native::LogicalBinding& binding){
    const auto path=tool_catalog::Path(index,node);uint32_t parent=path.ids[path.count-2];
    for(unsigned i=path.count-2;i>0;--i)parent=Combine(path.ids[i-1],parent);
    const npc_position_native::Authored authored{path.ids[path.count-1],parent,path};entity_path::Path actual;
    return npc_position_native::Bind(base,authored.leaf,parent,&authored,1,Read,actual,&binding,vt);
}
bool Equal(const npc_position_native::LogicalBinding& a,const npc_position_native::LogicalBinding& b){return a.entity==b.entity&&a.allocation==b.allocation;}
bool Equal(const Binding& a,const Binding& b){return Equal(a.mechanism,b.mechanism)&&Equal(a.package,b.package)&&Equal(a.hacking,b.hacking)&&
    Equal(a.all,b.all)&&a.door.entity==b.door.entity&&a.door.allocation==b.door.allocation&&a.door.generation==b.door.generation;}
bool Bind(unsigned index,Binding& b){return index<tool_catalog::Count()&&WorldCurrent()&&
    Resolve(index,tool_catalog::Node::MechanismLock,0xE62C28,b.mechanism)&&Resolve(index,tool_catalog::Node::PackageLock,0xE62C28,b.package)&&
    Resolve(index,tool_catalog::Node::Hacking,0xE052D0,b.hacking)&&Resolve(index,tool_catalog::Node::All,0xE38188,b.all)&&
    Word(b.mechanism.entity+0x14)==base+0xE62880&&Word(b.package.entity+0x14)==base+0xE62880&&
    Word(b.hacking.entity+0x14)==base+0xE04F18&&Word(b.all.entity+0x14)==base+0xE37DC0&&
    DoorPathRead(tool_catalog::Path(index,tool_catalog::Node::Door),b.door)&&b.door.generation==state.generation&&!(b.door.flags&0x30000);}
bool Observe(unsigned index,Binding& b){if(!Bind(index,b))return false;
    if(observed[index])return Equal(known[index],b);known[index]=b;observed[index]=true;++state.observed;return true;}
bool Reach(uintptr_t body,const Binding& b){float matrix[12]{},p[3]{};worldMatrix(reinterpret_cast<void*>(b.hacking.entity),matrix);
    if(!Copy(body+0x70,p,sizeof(p)))return false;float squared=0;
    for(unsigned i=0;i<3;++i){const float q=matrix[3+4*i];if(!std::isfinite(q)||!std::isfinite(p[i]))return false;const float d=q-p[i];squared+=d*d;}
    return std::isfinite(squared)&&squared<=9.0f;}
bool SourceCurrent(bool remote,const Binding& b,const FullPlayerNativeContext* expected=nullptr){
    if(!LocalCurrent(!remote))return false;if(!remote)return Reach(player.body,b);
    const auto s=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext c;full_player_input::Frame input;
    return s.active&&s.bound&&s.baseline&&s.verified&&!s.inputRevoked&&!s.restartRequired&&!s.pairedHeld&&
        s.peerId==peerId&&s.epoch==peerEpoch.session&&s.generation==state.generation&&
        FullPlayerCopyContext(c)&&c.local==player.body&&c.generation==state.generation&&
        (!expected||(c.body==expected->body&&c.id==expected->id&&c.inventory==expected->inventory&&c.local==expected->local&&c.localId==expected->localId))&&
        FullPlayerCopyPresentedInput(c.body,input)&&Reach(c.body,b);
}
bool Unlocked(const Binding& b){uint8_t mechanism=2,package=2;return Copy(b.mechanism.entity+0x20,&mechanism,1)&&!mechanism&&
    Copy(b.package.entity+0x20,&package,1)&&!package&&!(b.door.flags&0x30200);}
bool HackingAncestry(uint32_t message,const Binding& binding){uint32_t seen[32]{};unsigned count=0;
    while(message&&count<32){for(unsigned i=0;i<count;++i)if(seen[i]==message)return false;seen[count++]=message;
        if(!Word(message+0x24))return false;
        if(Word(message+0x20)==0x10000000&&Word(message+8)==binding.hacking.allocation)return true;
        message=Word(message+0xC);
    }return false;
}
bool Release(Source& source){
    if(source.message){state.retiring=true;if(!WorldCurrent()){Fail("tool_source_pool_changed");return false;}
        uint32_t empty=0;assignTrigger(&source.message,&empty);if(source.message){Fail("tool_source_release_failed");return false;}}
    source={};state.retiring=false;return true;
}
void RetireSources(bool all){for(auto& source:sources)if(source.win&&(all||GetTickCount()-source.won>WinLifeMs))Release(source);}
int NativeIndex(void* self,void* handle,tool_catalog::Node node){const auto allocation=Word(reinterpret_cast<uintptr_t>(handle)),entity=Word(allocation+12);
    if(!allocation||!entity||reinterpret_cast<uintptr_t>(self)!=entity+0x14)return -1;entity_path::Path path;
    if(!entity_path::Capture(entity,Read,path))return -1;return tool_catalog::Index(path,node);}
void CaptureWin(uintptr_t caller,void* self,void* handle,void* trigger){
    Execution e;
    if(e.section&&state.armed&&state.open&&!revoked.load(std::memory_order_acquire)&&caller==base+0x11128B){
        const int i=NativeIndex(self,handle,tool_catalog::Node::Hacking);Binding b;const auto message=Word(reinterpret_cast<uintptr_t>(trigger));
        if(i>=0&&Observe(unsigned(i),b)&&b.hacking.allocation==Word(reinterpret_cast<uintptr_t>(handle))&&
            (Word(message+0x20)&0x20ffff)==0x200001&&Word(message+0x24)&&LocalCurrent(false)&&Reach(player.body,b)){
            auto& source=sources[i];if(Release(source)){source.win=true;source.won=GetTickCount();source.binding=b;++wins;}
        }
    }
}
void __fastcall Win(void* self,void*,void* handle,void* trigger,double delay){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());Execution e;
    CaptureWin(caller,self,handle,trigger);originalWin(self,handle,trigger,delay);
}
void CaptureSynced(uintptr_t caller,void* self,void* handle,void* trigger){
    Execution e;
    if(e.section&&state.armed&&state.open&&!revoked.load(std::memory_order_acquire)&&caller==base+0x146F63){
        const int i=NativeIndex(self,handle,tool_catalog::Node::All);Binding b;const auto message=Word(reinterpret_cast<uintptr_t>(trigger));
        if(i>=0){auto& source=sources[i];
            if(source.win&&!source.message&&GetTickCount()-source.won<=WinLifeMs&&Observe(unsigned(i),b)&&Equal(source.binding,b)&&
                b.all.allocation==Word(reinterpret_cast<uintptr_t>(handle))&&Word(message+8)==b.hacking.allocation&&
                Word(message+0x20)==0x10000000&&Word(message+0x24)&&LocalCurrent(false)){
                assignTrigger(&source.message,trigger);source.synced=GetTickCount();++syncs;
                if(source.message!=message)Fail("tool_synced_reference_failed");
            }
        }
    }
}
void __fastcall Synced(void* self,void*,void* handle,void* trigger,double delay){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());Execution e;
    CaptureSynced(caller,self,handle,trigger);originalSynced(self,handle,trigger,delay);
}
// A write the tool channel does not own: host-owned door access decides it
// (access_native.cpp; refused on the client unless it is the host's value).
bool Unowned(void* self,void* handle,void* trigger){
    return AccessNativeSwitchGate(self,handle,trigger,false)?true:originalFalse(self,handle,trigger);
}
bool __fastcall SetFalse(void* self,void*,void* handle,void* trigger){
    Execution e;if(!e.section)return Unowned(self,handle,trigger);
    const int i=NativeIndex(self,handle,tool_catalog::Node::MechanismLock);
    if(i<0)return Unowned(self,handle,trigger);
    auto& source=sources[i];const auto message=Word(reinterpret_cast<uintptr_t>(trigger));
    const bool retained=source.message&&door_use_source::DescendsFrom(message,source.message,Read);
    Binding classified;const bool exact=WorldCurrent()&&Bind(unsigned(i),classified)&&
        classified.mechanism.allocation==Word(reinterpret_cast<uintptr_t>(handle));
    // A missed/expired input proof must never turn the same authored success
    // into an unrestricted local unlock. LogicAll's native callback still pins
    // the exact HackingGame in its ancestry after input/authority retirement.
    if(!retained&&!(exact&&HackingAncestry(message,classified)))return Unowned(self,handle,trigger);
    Binding b;const bool valid=state.open&&!revoked.load(std::memory_order_acquire)&&!state.failed&&!state.request&&
        // Won: the ancestry names this station's own HackingGame. Neither the clock nor what holds the player now undoes that.
        state.armed&&Observe(unsigned(i),b)&&(!retained||Equal(source.binding,b))&&
        b.mechanism.allocation==Word(reinterpret_cast<uintptr_t>(handle))&&LocalCurrent(false);
    if(valid){if(nextTransaction==UINT64_MAX)Fail("tool_transaction_exhausted");else{
        state.local={};state.local.load=load;state.local.source=localEpoch;state.local.target=peerEpoch;
        state.local.transaction=++nextTransaction;state.local.sourceMs=GetTickCount();state.local.path=tool_catalog::Path(unsigned(i),tool_catalog::Node::MechanismLock);
        state.request=true;state.reason="awaiting_host_world_commit";
        AIMP_INFO("tool: hack station %d won here; the world follows when the host has it",i);}}
    // The write is refused either way (the door stays locked here, as on the host). With recoverable
    // refusals only this completion is lost: no reference survives it (Release below) and the
    // channel's own request, if any, is untouched.
    else if(!state.failed){AIMP_WARN("tool: the win at hack station %d is lost here (open=%d, another one waits=%d, armed=%d)",i,int(state.open),int(state.request),int(state.armed));if(recoverRefusals.load(std::memory_order_relaxed)){++state.refused;state.lastRefusal="local_source_expired_or_busy";}
        else Fail("tool_completion_source_expired_or_busy");}
    Release(source);return true; // Native world side effects wait for authority.
}
// The lever's 410420 check runs in a connected session, after full_player_held hooked it: this mod's own
// detour passes (core/code_signature.h; tools/snapshot/native_paths_check.py hack).
bool Signature(uintptr_t rva,const uint8_t* expected,size_t n){uint8_t bytes[20]{};return n<=sizeof(bytes)&&Copy(base+rva,bytes,n)&&code_signature::MatchesHere(bytes,expected,n,base+rva);}

// ---- Twin hack lever and station census (twin.cpp "twin-tool-hack:", "twin-tool-watch:") ----
// Retail RVAs (AI.exe dde66521..., verified with capstone and the vtables below):
//   HackingGame       primary E052D0, interface E04F18: +280 1111B0 UI event handler (event 1 = the
//                     movie's win: requires the "hacking_game" movie registered with the UI manager
//                     [134A78C] (lookup 410420), then emits win 4D2990 from 11128B), +284 110B80 trigger
//                     (requests the minigame: +13 pending, "Play_HACKING_Startup", output triggered).
//   UI_ReactionGame   primary E043D8, interface E04030: +280 110250 UI event handler (event 1 -> +39C
//                     1100B0: output success 4D2740, then +398), no movie check.
//   LogicAll          interface E37DC0: +39C 163CB0 Pin1 (stores the pin; the last pin runs 546D90).
//   LogicSwitch       value byte entity+20 (LogicSwitch_2 = the station's EnableReactionMinigame).
//   LogicOnce         primary E62738, interface E62398, +284 1B4A00 trigger: fires on_success once and
//                     sets entity+20 = 1 (the watch reads that byte).
// The UI posts its events through 930640 (kind | 0x10000000, here 0x10200001: the 0x200000 "UI call"
// bit, event 1); the lever calls the same +280 handler synchronously with an owned callback of that kind
// (526FF0), so every check of the real completion (CaptureWin's 11128B caller, the LogicAll sync, the
// mechanism switch ancestry, the friend's reach) runs exactly as for a player's win.
constexpr unsigned LeverEventAfterMs=600,LeverMovieWaitMs=8000;
struct Station {bool resolved=false;uint8_t kind=0;int8_t mechanism=-1,package=-1;int door=-1;uint32_t doorFlags=0;bool posValid=false;float pos[3]{};};
Station census[tool_catalog::Capacity];unsigned censusCount=0;uint32_t censusAt=0;
// The census runs only while someone reads it (the twin status), never in an unobserved session.
std::atomic<uint32_t> censusWanted{0};
struct Lever {unsigned serial=0,station=0;int step=0;uint8_t kind=0;bool pin=false,trigger=false,movie=false,event=false;uint32_t at=0;const char* reason="idle";} lever;
std::atomic<int> leverRequest{-1};
struct Watch {entity_path::Path path;bool used=false,resolved=false;int fired=-1;};Watch watches[2];
using Find=uint32_t(__thiscall*)(void*,const char*);
const char* KindName(uint8_t k){return k==1?"hacking":k==2?"reaction":"unknown";}
bool BindNode(unsigned index,tool_catalog::Node node,uint32_t vt,uint32_t iface,npc_position_native::LogicalBinding& b){
    return Resolve(index,node,vt,b)&&Word(b.entity+0x14)==base+iface;}
bool BindPath(const entity_path::Path& path,uint32_t vt,npc_position_native::LogicalBinding& b){
    if(path.count<2)return false;uint32_t parent=path.ids[path.count-2];
    for(unsigned i=path.count-2;i>0;--i)parent=Combine(path.ids[i-1],parent);
    const npc_position_native::Authored authored{path.ids[path.count-1],parent,path};entity_path::Path actual;
    return npc_position_native::Bind(base,authored.leaf,parent,&authored,1,Read,actual,&b,vt);}
uint8_t StationKind(unsigned index){npc_position_native::LogicalBinding s;uint8_t v=2;
    if(!BindNode(index,tool_catalog::Node::ReactionSwitch,0xE62C28,0xE62880,s)||!Copy(s.entity+0x20,&v,1)||v>1)return 0;return v?2:1;}
// Slot `slot` of the interface must be `expected`; one owned callback of `kind` bound to the entity itself.
bool CallSlot(void* manager,const npc_position_native::LogicalBinding& b,uint32_t slot,uint32_t expected,unsigned kind){
    const auto iface=b.entity+0x14,vt=Word(iface);if(!vt||Word(vt+slot)!=base+expected)return false;
    unsigned handle=0,message=0,empty=0;assignHandle(&handle,&b.allocation);
    makeCallback(manager,&message,&handle,kind,0,nullptr);
    if(!message){assignHandle(&handle,&empty);return false;}
    const bool r=reinterpret_cast<Method>(base+expected)(reinterpret_cast<void*>(iface),&handle,&message);
    assignTrigger(&message,&empty);assignHandle(&handle,&empty);return r;}
void Census(){
    const auto now=GetTickCount();if(now-censusAt<250&&censusCount)return;censusAt=now;censusCount=tool_catalog::Count();
    for(unsigned i=0;i<censusCount;++i){auto& s=census[i];s={};npc_position_native::LogicalBinding m,p,h;uint8_t v=2;
        if(BindNode(i,tool_catalog::Node::MechanismLock,0xE62C28,0xE62880,m)&&Copy(m.entity+0x20,&v,1)&&v<=1)s.mechanism=int8_t(v);
        v=2;if(BindNode(i,tool_catalog::Node::PackageLock,0xE62C28,0xE62880,p)&&Copy(p.entity+0x20,&v,1)&&v<=1)s.package=int8_t(v);
        if(BindNode(i,tool_catalog::Node::Hacking,0xE052D0,0xE04F18,h)){float matrix[12]{};worldMatrix(reinterpret_cast<void*>(h.entity),matrix);
            for(unsigned k=0;k<3;++k)s.pos[k]=matrix[3+4*k];s.posValid=std::isfinite(s.pos[0])&&std::isfinite(s.pos[1])&&std::isfinite(s.pos[2]);}
        s.kind=StationKind(i);s.resolved=s.mechanism>=0&&s.package>=0&&s.kind;
        const auto door=tool_catalog::Path(i,tool_catalog::Node::Door);s.door=door_catalog::Index(door);
        DoorPathSnapshot d;if(DoorPathRead(door,d))s.doorFlags=d.flags;}
    for(auto& w:watches){if(!w.used)continue;npc_position_native::LogicalBinding b;uint8_t v=2;
        w.resolved=BindPath(w.path,0xE62738,b)&&Word(b.entity+0x14)==base+0xE62398&&Word(base+0xE62398+0x284)==base+0x1B4A00;
        w.fired=w.resolved&&Copy(b.entity+0x20,&v,1)&&v<=1?int(v):-1;}
}
void LeverPhase(void* manager){
    const int requested=leverRequest.exchange(-1);const auto now=GetTickCount();
    if(requested>=0){const unsigned serial=lever.serial+1;lever={};lever.serial=serial;lever.station=unsigned(requested);lever.step=1;lever.at=now;lever.reason="queued";}
    if(lever.step<=0||lever.step>=3)return;
    const unsigned i=lever.station;npc_position_native::LogicalBinding all,game;
    if(i>=tool_catalog::Count()){lever.step=-1;lever.reason="lever_bad_station";return;}
    if(lever.step==1){
        // Vtable slots and the movie lookup prologue (83 EC 08 53 55 56 8B F1) of this executable.
        const uint8_t find[]={0x83,0xEC,0x08,0x53,0x55,0x56,0x8B,0xF1};
        if(Word(base+0xE04F18+0x280)!=base+0x1111B0||Word(base+0xE04F18+0x284)!=base+0x110B80||
           Word(base+0xE04030+0x280)!=base+0x110250||Word(base+0xE04030+0x39C)!=base+0x1100B0||
           Word(base+0xE37DC0+0x39C)!=base+0x163CB0||!Signature(0x410420,find,sizeof(find))){lever.step=-1;lever.reason="lever_signature_mismatch";return;}
        lever.kind=StationKind(i);
        if(!lever.kind){lever.step=-1;lever.reason="lever_station_unresolved";return;}
        // LogicAll_1 Pin1 is the player's interaction stopping; the lever has no interaction.
        if(!BindNode(i,tool_catalog::Node::All,0xE38188,0xE37DC0,all)){lever.step=-1;lever.reason="lever_logic_all_unresolved";return;}
        lever.pin=CallSlot(manager,all,0x39C,0x163CB0,0x4000000);
        if(lever.kind==1){
            if(!BindNode(i,tool_catalog::Node::Hacking,0xE052D0,0xE04F18,game)){lever.step=-1;lever.reason="lever_hacking_unresolved";return;}
            lever.trigger=CallSlot(manager,game,0x284,0x110B80,0x4000000);}
        lever.step=2;lever.at=now;lever.reason="minigame_requested";return;
    }
    if(now-lever.at<LeverEventAfterMs)return;
    if(lever.kind==1){
        const auto ui=Word(base+0x134A78C);
        lever.movie=ui&&reinterpret_cast<Find>(base+0x410420)(reinterpret_cast<void*>(ui),reinterpret_cast<const char*>(base+0xE0542C))!=0;
        if(!lever.movie&&now-lever.at<LeverMovieWaitMs){lever.reason="waiting_hacking_movie";return;}
        if(!BindNode(i,tool_catalog::Node::Hacking,0xE052D0,0xE04F18,game)){lever.step=-1;lever.reason="lever_hacking_unresolved";return;}
        lever.event=CallSlot(manager,game,0x280,0x1111B0,0x10200001);
        lever.reason=!lever.event?"lever_event_refused":lever.movie?"win_event_delivered":"win_event_without_movie";
    }else{
        if(!BindNode(i,tool_catalog::Node::Reaction,0xE043D8,0xE04030,game)){lever.step=-1;lever.reason="lever_reaction_unresolved";return;}
        lever.event=CallSlot(manager,game,0x280,0x110250,0x10200001);
        lever.reason=lever.event?"success_event_delivered":"lever_event_refused";
    }
    lever.step=3;
}
void TwinPhase(void* manager){if(!CharacterSpawnGeneration())return;LeverPhase(manager);
    const auto wanted=censusWanted.load(std::memory_order_relaxed);if(wanted&&GetTickCount()-wanted<3000)Census();}
std::string PathText(const entity_path::Path& p){std::string s;char id[10];for(unsigned i=0;i<p.count;++i){snprintf(id,sizeof(id),"%s%08X",i?"/":"",p.ids[i]);s+=id;}return s;}
}}
namespace aimp {
bool ToolNativeInstall(uintptr_t image){if(installed)return image==base;if(!image)return false;base=image;
    const uint8_t output[]={0x55,0x8B,0xEC,0xDD,0x45,0x10,0x8B,0x45,0x0C,0x8B,0x55,0x08};
    const uint8_t setFalse[]={0x56,0x8B,0xF1,0x80,0x7E,0x0C,0x01,0x57};
    const uint8_t trigger[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0xF1,0x3B,0xFE};
    const uint8_t handle[]={0x55,0x8B,0x6C,0x24,0x08,0x56,0x8B,0xF1,0x3B,0xEE};
    const uint8_t factory[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68,0x2F,0x6A,0xD3,0x00};
    // Factory SEH address is relocated. DoorTrace already checks it; verify the
    // fixed prologue here plus concrete switch ABI and both output tokens.
    if(!Signature(0x4D2990,output,sizeof(output))||!Signature(0x4CEEF0,output,sizeof(output))||!Signature(0x1B4D60,setFalse,sizeof(setFalse))||
       !Signature(0xAA130,trigger,sizeof(trigger))||!Signature(0x673C0,handle,sizeof(handle))||!Signature(0x526FF0,factory,6)||
       Word(base+0xE62880+0x3A0)!=base+0x1B4D60||Word(base+0x4D29A4)!=base+0x13534C8||Word(base+0x4CEF04)!=base+0x1352750)return false;
    assignHandle=reinterpret_cast<Assign>(base+0x673C0);assignTrigger=reinterpret_cast<Assign>(base+0xAA130);
    makeCallback=reinterpret_cast<Callback>(base+0x526FF0);worldMatrix=reinterpret_cast<Matrix>(base+0x4C2900);
    bool okay=HookFunction(reinterpret_cast<void*>(base+0x4D2990),reinterpret_cast<void*>(&Win),reinterpret_cast<void**>(&originalWin));
    okay=HookFunction(reinterpret_cast<void*>(base+0x4CEEF0),reinterpret_cast<void*>(&Synced),reinterpret_cast<void**>(&originalSynced))&&okay;
    okay=HookFunction(reinterpret_cast<void*>(base+0x1B4D60),reinterpret_cast<void*>(&SetFalse),reinterpret_cast<void**>(&originalFalse))&&okay;
    installed=okay;return okay;
}
bool ToolNativeAvailable(){return installed;}
bool ToolNativeCallOriginalSetFalse(void* self,void* handle,void* trigger){return originalFalse&&originalFalse(self,handle,trigger);}
bool ToolNativeArm(const tool_wire::LoadKey& key,const tool_wire::Epoch& own,const tool_wire::Epoch& other,uint64_t peer){
    if(!installed||!key.Valid()||!own.Valid()||!other.Valid()||!peer||own.generation!=CharacterSpawnGeneration()||!NpcPositionScopeMatches())return false;
    Execution e;if(!e.section)return false;
    if(state.armed)return !revoked.load(std::memory_order_acquire)&&!state.failed&&load==key&&localEpoch==own&&peerEpoch==other&&peerId==peer&&LocalCurrent(false);
    for(const auto& source:sources)if(source.message)return false;
    if(state.failed)return false;state={};state.installed=true;state.generation=own.generation;player={};
    player.manager=Word(base+0x134EF40);player.pool=Word(base+0x134EF3C);player.world=Word(base+0x12F0C88);
    player.body=npc_position_native::NativePlayer(base,Read);player.id=Word(player.body+0x50);player.leaf=Word(player.body+0x54);
    player.parent=Word(player.body+0x58);player.link=Word(player.body+0x7C8);
    if(!player.id||!player.link||!LocalCurrent(false))return false;
    load=key;localEpoch=own;peerEpoch=other;peerId=peer;state.armed=true;state.reason="prepared_input_closed";
    std::memset(observed,0,sizeof(observed));for(auto& b:known)b={};apply={};revoked.store(false,std::memory_order_release);return true;
}
bool ToolNativeOpen(){Execution e;if(!e.section)return false;const bool okay=state.armed&&!state.failed&&!revoked.load(std::memory_order_acquire)&&LocalCurrent(false);
    if(okay){state.open=true;state.reason="ready";}return okay;}
ToolNativeSnapshot ToolNativeRead(){Execution e;if(!e.section){ToolNativeSnapshot s;s.installed=installed;s.reason="native_manager_unavailable";return s;}
    auto s=state;s.installed=installed;return s;}
bool ToolNativeSubmit(const tool_wire::Packet& p,bool checkSource,bool remoteSource,uint32_t remaining,const char** why){
    const char* unused=nullptr;const char*& reason=why?*why:unused;reason="the tools' native side is not ready";
    Execution e;if(!e.section||!state.armed||!state.open||state.failed||revoked.load(std::memory_order_acquire)||!LocalCurrent(false)||
       !tool_wire::Valid(p)||!(p.load==load)||!(p.source==(remoteSource?peerEpoch:localEpoch))||!(p.target==(remoteSource?localEpoch:peerEpoch)))return false;
    reason="another hack is being applied";
    if(state.pending||state.applied)return tool_wire::Same(state.commit,p);
    if(state.dropped)return false;   // the channel answers the dropped commit first
    Binding b;const int index=tool_catalog::Index(p.path,tool_catalog::Node::MechanismLock);
    reason="the station or its door cannot be read now (the door moves, or its zone is not loaded)";
    if(index<0||!Observe(unsigned(index),b)||(checkSource&&(!remaining||remaining>session_timeouts::kOrderedEventMaxAgeMs||!SourceCurrent(remoteSource,b))))return false;
    FullPlayerNativeContext remoteOwner;if(checkSource&&remoteSource&&!FullPlayerCopyContext(remoteOwner))return false;
    state.commit=p;state.commit.kind=tool_wire::Kind::Commit;state.pending=true;state.applied=false;state.reason="queued_native_world_switch";
    apply={};apply.binding=b;apply.remoteOwner=remoteOwner;apply.check=checkSource;apply.remote=remoteSource;
    apply.dispatchUntil=GetTickCount()+remaining;apply.until=GetTickCount()+session_timeouts::kNativeApplicationMs;return true;
}
bool ToolNativeFinish(const tool_wire::Packet& p){Execution e;if(!e.section||state.failed||!state.applied||!tool_wire::Same(state.commit,p))return false;
    state.pending=state.applied=false;state.commit={};apply={};if(state.request&&tool_wire::Same(state.local,p)){state.request=false;state.local={};}
    state.reason="ready";return true;}
bool ToolNativeReject(const tool_wire::Packet& p,bool* recovered){if(recovered)*recovered=false;
    Execution e;if(!e.section||!state.request||!tool_wire::Same(state.local,p))return false;
    // A native success was already consumed and the world stayed locked on both machines (the client
    // refused its own write; the host never queued it). Recoverable: that one hack is lost, as if the
    // player had been interrupted; the station can be hacked again (LogicAll_1 keeps both pins, a new
    // win re-syncs). The reject matched our exact transaction (load, both epochs, id, source time,
    // path): no lifetime or identity question remains open. Off: the historic hard fail.
    if(recoverRefusals.load(std::memory_order_relaxed)&&!state.failed){
        state.request=false;state.local={};++state.refused;state.lastRefusal="host_refused_completion";
        state.reason=state.pending?"queued_native_world_switch":"ready";if(recovered)*recovered=true;return true;}
    Fail("tool_completed_action_rejected_by_host");return true;}
bool ToolNativeDropAnswered(const tool_wire::Packet& p){Execution e;if(!e.section||!state.dropped||!tool_wire::Same(state.droppedCommit,p))return false;
    state.dropped=false;state.droppedCommit={};if(!state.failed&&!state.pending&&!state.applied)state.reason="ready";return true;}
void ToolNativeConfigure(bool recover){recoverRefusals.store(recover,std::memory_order_relaxed);}
void ToolNativeClear(){revoked.store(true,std::memory_order_release);Execution e;if(!e.section)return;
    state.open=false;state.armed=false;state.request=false;state.pending=false;state.applied=false;state.dropped=false;state.droppedCommit={};
    // Reference destructors remain phase-owned even when network input closes.
    for(const auto& source:sources)if(source.message)state.retiring=true;
    if(!state.retiring)state.failed=false;   // nothing of the failed one is left: the next arm starts clean
    if(!state.failed)state.reason=state.retiring?"retiring":"idle";
}
void ToolNativeForget(){Execution e;if(!e.section||state.armed)return;   // the messages stay with the engine
    for(auto& source:sources)source={};apply={};state={};state.installed=installed;}
bool ToolNativeRetireReady(){Execution e;if(!e.section)return !installed;
    if(state.retiring)return false;for(const auto& source:sources)if(source.message)return false;return !state.pending;}
bool ToolNativeCloseIdleSource(){Execution e;if(!e.section||state.failed||state.request||state.pending||state.applied||state.retiring||!LocalCurrent(false))return false;
    for(const auto& source:sources)if(source.message)return false;
    state.open=state.armed=false;revoked.store(true,std::memory_order_release);state.reason="source_closed";return true;}
void ToolNativePhase(uintptr_t image,void* manager,unsigned mode){if(!installed||image!=base||mode==1||mode==2)return;Execution e;
    if(!e.section||Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    TwinPhase(manager);
    if(!state.armed&&state.generation&&!WorldCurrent()){
        // References into a pool that is gone are never given back through the new one; unarmed, they are only forgotten.
        for(auto& source:sources)source={};state={};state.installed=installed;return;}
    if(state.generation&&!WorldCurrent()){bool references=false;for(const auto& source:sources)references|=source.message!=0;
        if(references){state.retiring=true;Fail("tool_old_generation_reference_quarantined");}else if(state.armed)Fail("tool_world_lifetime_changed");return;}
    RetireSources(revoked.load(std::memory_order_acquire)||!state.armed);
    if(!state.armed&&!state.retiring){state.failed=false;state.reason="idle";}
    if(revoked.load(std::memory_order_acquire)||!state.armed||!state.open||state.failed)return;
    for(unsigned i=0;i<tool_catalog::Count();++i){Binding b;Observe(i,b);}
    if(!state.pending)return;Binding current;const int index=tool_catalog::Index(state.commit.path,tool_catalog::Node::MechanismLock);
    if(index<0||!LocalCurrent(false)){Fail("tool_native_owner_changed");return;}
    // Another entity than the queued one is an identity hazard. Not resolvable in this pass is not: the switch itself
    // moves the door (its state flags leave the readable set while it works), so wait for
    // the readback below, bounded by apply.until.
    const bool bound=Bind(unsigned(index),current);
    if(!bound&&!apply.unread){apply.unread=true;AIMP_INFO("tool: station %d cannot be read in this pass (dispatched=%d); waiting for it",index,int(apply.dispatched));}
    if(bound&&!Equal(current,apply.binding)){Fail("tool_native_binding_changed");return;}
    if(GetTickCount()-apply.until<0x80000000u){Fail("tool_world_readback_timeout");return;}
    if(!apply.dispatched){
        if(apply.check&&int32_t(apply.dispatchUntil-GetTickCount())<=0){
            // Nothing native ran yet (no callback, no switch write): the queued commit is simply refused.
            if(recoverRefusals.load(std::memory_order_relaxed)){
                state.droppedCommit=state.commit;state.dropped=true;state.pending=false;state.commit={};apply={};
                ++state.refused;state.lastRefusal="host_source_expired_before_dispatch";state.reason="refused_awaiting_reject";return;}
            Fail("tool_source_expired_before_dispatch");return;}
        if(!bound){state.reason="waiting_native_binding";return;}   // nothing native runs on an unread station
        // A stale presented frame waits for a later phase within the dispatch
        // lease; SourceCurrent (identity, reach, input) still gates dispatch.
        if(apply.check&&!SourceCurrent(apply.remote,current,apply.remote?&apply.remoteOwner:nullptr))return;
        // Unlocked meanwhile (the partner hacked it too): nothing to switch, and the win counts.
        if(Unlocked(current)){apply.dispatched=true;state.pending=false;state.applied=true;state.reason="native_world_applied";return;}
        unsigned handle=0,message=0,empty=0;state.retiring=true;
        assignHandle(&handle,&current.mechanism.allocation);
        makeCallback(manager,&message,&handle,0x4000000,0,nullptr);
        if(!message){assignHandle(&handle,&empty);state.retiring=false;Fail("tool_native_callback_creation_failed");return;}
        const bool result=originalFalse(reinterpret_cast<void*>(current.mechanism.entity+0x14),&handle,&message);
        assignTrigger(&message,&empty);assignHandle(&handle,&empty);state.retiring=false;
        if(message||handle||!result){Fail("tool_native_switch_dispatch_failed");return;}
        apply.dispatched=true;state.reason="awaiting_authored_world_readback";
    }
    if(Bind(unsigned(index),current)&&Equal(current,apply.binding)&&Unlocked(current)){state.pending=false;state.applied=true;state.reason="native_world_applied";}
}
const char* ToolTwinCommand(const std::string& command){
    if(!installed)return "tool_unavailable";
    if(command.rfind("twin-tool-hack:",0)==0){unsigned station=0;
        if(sscanf_s(command.c_str()+15,"%u",&station)!=1||station>=tool_catalog::Count())return "tool_bad_station";
        int expected=-1;return leverRequest.compare_exchange_strong(expected,int(station))?"tool_hack_queued":"tool_busy";}
    if(command.rfind("twin-tool-watch:",0)==0){
        // <hex id>.<hex id>.... (the full authored path of a LogicOnce; the mailbox parser allows no '/');
        // "twin-tool-watch:clear" forgets all.
        const char* at=command.c_str()+16;Execution e;
        if(!std::strcmp(at,"clear")){for(auto& w:watches)w={};return "tool_watch_cleared";}
        entity_path::Path path;while(*at&&path.count<entity_path::Path::Capacity){char* end=nullptr;const auto id=std::strtoul(at,&end,16);
            if(end==at||!id)return "tool_bad_watch";path.ids[path.count++]=uint32_t(id);at=end;if(*at=='.'||*at=='/')++at;else if(*at)return "tool_bad_watch";}
        if(*at||path.count<2)return "tool_bad_watch";
        for(auto& w:watches)if(w.used&&w.path.count==path.count&&w.path.ids==path.ids)return "tool_watch_queued";
        for(auto& w:watches)if(!w.used){w={};w.path=path;w.used=true;return "tool_watch_queued";}
        return "tool_watch_full";}
    return "unknown_twin_command";
}
std::string ToolNativeStationsJson(){
    censusWanted.store(std::max<uint32_t>(GetTickCount(),1),std::memory_order_relaxed);
    Execution e;if(!e.section)return "\"stations\":[],\"lever\":null,\"watch\":[]";
    std::string out="\"stations\":[";char row[400];
    for(unsigned i=0;i<censusCount&&i<tool_catalog::Count();++i){const auto& s=census[i];
        snprintf(row,sizeof(row),"%s{\"i\":%u,\"kind\":\"%s\",\"resolved\":%s,\"mechanismLocked\":%d,\"packageLocked\":%d,\"door\":%d,\"doorFlags\":%u,"
            "\"pos\":[%.3f,%.3f,%.3f],\"posValid\":%s,\"package\":\"",i?",":"",i,KindName(s.kind),s.resolved?"true":"false",s.mechanism,s.package,
            s.door,s.doorFlags,s.pos[0],s.pos[1],s.pos[2],s.posValid?"true":"false");
        out+=row;out+=PathText(active_level::Current().tools[i].package);out+="\"}";}
    snprintf(row,sizeof(row),"],\"lever\":{\"serial\":%u,\"station\":%u,\"step\":%d,\"kind\":\"%s\",\"pin1\":%s,\"trigger\":%s,\"movie\":%s,\"event\":%s,\"reason\":\"%s\"},"
        "\"wins\":%u,\"syncs\":%u,\"refused\":%u,\"lastRefusal\":\"%s\",\"watch\":[",
        lever.serial,lever.station,lever.step,KindName(lever.kind),lever.pin?"true":"false",lever.trigger?"true":"false",lever.movie?"true":"false",
        lever.event?"true":"false",lever.reason,wins,syncs,state.refused,state.lastRefusal);
    out+=row;bool comma=false;
    for(const auto& w:watches){if(!w.used)continue;
        snprintf(row,sizeof(row),"%s{\"path\":\"%s\",\"resolved\":%s,\"fired\":%d}",comma?",":"",PathText(w.path).c_str(),w.resolved?"true":"false",w.fired);
        out+=row;comma=true;}
    return out+"]";
}
}
