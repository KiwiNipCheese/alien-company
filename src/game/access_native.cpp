#include "game/access_native.h"
#include "game/access_catalog.h"
#include "game/door_binding.h"
#include "game/npc_position_native.h"
#include "game/door_trace.h"
#include "game/character_spawn.h"
#include "game/active_level.h"
#include "game/copy_overlap.h"
#include "game/level_scripts.h"
#include "game/full_player_equipment.h"
#include "game/tool_native.h"
#include "net/door_channel.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace aimp {namespace {
uintptr_t base=0;bool installed=false;
bool Copy(uintptr_t at,void* out,size_t n){__try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at>=0x10000&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
// The engine's CATHODE lock (the fence tool_native.cpp uses); recursive.
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(base&&Word(base+0x134EF40)){
    section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    if(!Word(base+0x134EF40)){LeaveCriticalSection(section);section=nullptr;}}}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
using SwitchFn=bool(__thiscall*)(void*,void*,void*);
using Assign=void*(__thiscall*)(void*,const void*);
using Callback=void*(__thiscall*)(void*,void*,void*,unsigned,unsigned,void*);
using AddKeycardFn=void(__thiscall*)(void*,uint32_t);
using GrantToolFn=uint8_t(__thiscall*)(void*,uint32_t);
using ToolLevelFn=uint8_t(__thiscall*)(void*,uint32_t,uint32_t);
using RequestFn=unsigned(__thiscall*)(void*,void*,void*);
SwitchFn originalTrue=nullptr;
Assign assignHandle=nullptr,assignTrigger=nullptr;Callback makeCallback=nullptr;
// Shared equipment (access_wire.h Gear): 39C150 is the save restore's own "equip this slot" (a no-op when the slot is
// filled; the weapon arrives ~75 ms later through its queued GIVE), 38F230 makes a blueprint available; its level has no setter (SetBlueprintInfo 115F50 stores it, upwards and at most 3).
using RestoreSlotFn=bool(__thiscall*)(void*,uintptr_t,unsigned,unsigned,const uint32_t*);
using DetachSlotFn=void(__thiscall*)(void*,unsigned,unsigned);
using RecipeFn=void(__thiscall*)(void*,unsigned);
RestoreSlotFn restoreSlot=nullptr;DetachSlotFn detachSlot=nullptr;RecipeFn setRecipe=nullptr;bool gearReady=false;
const char* const GearSlotNames[access_wire::GearSlots]={"shotgun","revolver","melee","cattleprod","flamethrower","boltgun","motion tracker"};
access_wire::GearGrants gearGrants;uint32_t gearGeneration=0,gearTriedAt[access_wire::GearSlots]{};unsigned gearTries[access_wire::GearSlots]{};
std::atomic<unsigned> gearGranted{0},gearRefused{0};
AddKeycardFn addKeycard=nullptr;GrantToolFn grantTool=nullptr;ToolLevelFn setToolLevel=nullptr;
// Switch bindings for the current load: written in the frame pass under CATHODE,
// read by the gate inside trigger processing under the same lock.
struct Binding {uint32_t entity=0,allocation=0;};
Binding bindings[access_catalog::Count]{};uint32_t boundGeneration=0;unsigned resolveCursor=0,resolvedCount=0;
const level_manifest::Manifest* boundLevel=nullptr; // the active level the bindings were resolved for
// Mailbox between the channel (Present thread) and the frame pass.
SRWLOCK mailbox=SRWLOCK_INIT;
bool desiredValid=false;access_wire::Bitmap desiredKnown{},desiredValues{};
bool partyWanted=false;access_wire::Party partyTarget;access_wire::Gear gearTarget,lastGear;
struct Write {unsigned index=0;bool value=false;};Write hostWrites[16];unsigned hostWriteCount=0;
AccessLocalRequest localRequests[8];unsigned localRequestCount=0;
struct TwinOp {unsigned kind=0,a=0,b=0;};TwinOp twinOps[4];unsigned twinOpCount=0;
uint32_t retryAt[access_catalog::Count]{},captureAt[access_catalog::Count]{},refusedLoad[access_catalog::Count]{};
std::atomic<unsigned> echoes{0},applied{0},applyFailed{0},blocked{0},capturedCount{0},grants{0},hostApplied{0},desiredDiff{0};
const char* reason="idle";
// Last frame pass readback (the channel reads it without native calls).
access_wire::Bitmap lastKnown{},lastValues{};access_wire::Party lastParty;bool lastPartyValid=false;
bool Gate(){const auto g=CharacterSpawnGeneration();return g&&!DoorChannelAllowsNativeRequest(g);}
bool LiveSwitch(const Binding& b){return b.entity&&Word(b.allocation+0xC)==b.entity&&Word(b.entity)==base+0xE62C28&&Word(b.entity+0x14)==base+0xE62880;}
bool Resolve(unsigned index,Binding& out){
    out={};entity_path::Path path;if(!access_catalog::Path(index,path))return false;
    const npc_position_native::Authored authored{path.ids[path.count-1],door_binding::ParentHash(path),path};entity_path::Path actual;
    npc_position_native::LogicalBinding binding;
    if(!npc_position_native::Bind(base,authored.leaf,authored.parent,&authored,1,Read,actual,&binding,0xE62C28))return false;
    out={binding.entity,binding.allocation};return LiveSwitch(out);
}
int IndexOfInterface(uintptr_t self){
    if(!self||boundGeneration!=CharacterSpawnGeneration())return -1;const auto entity=uint32_t(self-0x14);
    for(unsigned i=0;i<access_catalog::Count;++i)if(bindings[i].entity==entity)return LiveSwitch(bindings[i])?int(i):-1;
    return -1;
}
bool SwitchValue(const Binding& b,bool& value){uint8_t v=2;if(!LiveSwitch(b)||!Copy(b.entity+0x20,&v,1)||v>1)return false;value=v!=0;return true;}
uint32_t LocalInventory(){const auto world=Word(base+0x12F0C88);return world?Word(world+0x44):0;}
bool ReadParty(access_wire::Party& out){
    out={};const auto inv=LocalInventory();if(!inv)return false;
    for(unsigned i=0;i<access_wire::MaxKeycards;++i){uint32_t uid=0;uint8_t has=0;
        if(!Copy(inv+0x3B4+8*i,&uid,4)||!Copy(inv+0x3B8+8*i,&has,1))return false;if(uid&&has)out.AddKeycard(uid);}
    for(unsigned t=0;t<access_wire::Tools;++t){uint32_t level=0;uint8_t has=0;
        if(!Copy(inv+0x374+8*t,&level,4)||!Copy(inv+0x378+8*t,&has,1))return false;
        if(has)out.toolsHas|=uint8_t(1u<<t);if(level<=16)out.levels[t]=level;}
    return true;
}
uintptr_t Catalog(){const auto world=Word(base+0x12F0C88),catalog=world?Word(world+0x40):0;return catalog&&Word(catalog)==base+0xEF3EA4?catalog:0;}
// The recipe whose id (+0x18) is `id`: incendiary, explosive, EMP, smoke, flashbang, noisemaker, medikit.
uintptr_t Recipe(unsigned id){
    const auto catalog=Catalog();if(!catalog)return 0;uintptr_t node=Word(catalog+0x10);
    for(unsigned i=0;node&&i<16;++i,node=Word(node+8)){const auto recipe=Word(node);if(recipe&&Word(recipe+0x18)==id)return recipe;}
    return 0;
}
// The own player's inventory, its body and weapon controller, all three agreeing on each other.
bool GearOwner(uintptr_t& inv,uintptr_t& body,uintptr_t& controller){
    inv=LocalInventory();body=inv?Word(inv+0x3BC0):0;controller=body?Word(body+0x1100):0;
    return controller&&body==npc_position_native::NativePlayer(base,Read)&&Word(controller+0x1528)==body;
}
bool ReadGear(access_wire::Gear& out){
    out={};uintptr_t inv=0,body=0,controller=0;if(!gearReady||!GearOwner(inv,body,controller))return false;
    for(unsigned s=0;s<access_wire::GearSlots;++s)if(Word(controller+4*s))out.weapons|=uint8_t(1u<<s);
    for(unsigned r=0;r<access_wire::GearRecipes;++r){const auto recipe=Recipe(r);uint8_t has=0;if(!recipe||!Copy(recipe+0xA0,&has,1)||!has)continue;
        const auto level=Word(recipe+0xA4);out.recipes[r]=uint8_t(level<1?1:level>access_wire::GearRecipeLevels?access_wire::GearRecipeLevels:level);}
    return true;
}
void GrantRecipe(unsigned id,unsigned level){
    const auto recipe=Recipe(id);if(!recipe)return;setRecipe(reinterpret_cast<void*>(recipe),1);
    if(level>Word(recipe+0xA4)&&level<=access_wire::GearRecipeLevels)*reinterpret_cast<uint32_t*>(recipe+0xA4)=level;
    ++gearGranted;AIMP_INFO("access: shared blueprint %u level %u",id,level);
}
void GrantGear(const access_wire::Gear& missing){
    uintptr_t inv=0,body=0,controller=0;if(missing.Empty()||!GearOwner(inv,body,controller))return;
    for(unsigned r=0;r<access_wire::GearRecipes;++r)if(missing.recipes[r])GrantRecipe(r,missing.recipes[r]);
    // A grabbed, hiding or otherwise held player is equipped when it is free again.
    if(Word(body+0x294)>>24)return;
    // LV-426 is somebody else's story, without weapons of its own. The charge's detonator sits in a weapon's slot for a moment; the revolver "missing"
    // meanwhile was handed back over it and the friend could not fire the charge.
    if(copy_overlap::Level(level_scripts::Beats().level))return;
    const auto now=GetTickCount();
    for(unsigned s=0;s<access_wire::GearSlots;++s)if(missing.weapons&(1u<<s)){
        if(gearTries[s]>=5||(gearTries[s]&&now-gearTriedAt[s]<3000))continue;
        ++gearTries[s];gearTriedAt[s]=now;
        const bool ok=restoreSlot(reinterpret_cast<void*>(inv),body,s,1,nullptr);++(ok?gearGranted:gearRefused);
        AIMP_INFO("access: shared %s given to the local player (%d, try %u)",GearSlotNames[s],int(ok),gearTries[s]);
        break;  // one graph per pass
    }
}
float Distance(const float* a,const float* b){float s=0;for(unsigned i=0;i<3;++i){if(!std::isfinite(a[i])||!std::isfinite(b[i])||std::fabs(a[i])>100000||std::fabs(b[i])>100000)return -1;
    const float d=a[i]-b[i];s+=d*d;}return std::sqrt(s);}
bool DoorPosition(unsigned door,float* out,uint32_t* flags=nullptr){
    DoorPathSnapshot d;if(door>=door_catalog::Count()||!DoorPathRead(door_catalog::Paths()[door],d))return false;
    const auto proxy=Word(d.entity+0x28);if(flags)*flags=d.flags;return proxy&&Copy(proxy+0x40,out,12);
}
uint32_t LocalBody(){return npc_position_native::NativePlayer(base,Read);}
// One owned native write: the engine's own callback factory (526FF0) makes the
// TriggerInfo, exactly as tool_native.cpp applies its hacking switch.
bool Dispatch(void* manager,const Binding& b,bool value,bool throughHook){
    unsigned handle=0,message=0,empty=0;assignHandle(&handle,&b.allocation);
    makeCallback(manager,&message,&handle,0x4000000,0,nullptr);
    if(!message){assignHandle(&handle,&empty);return false;}
    auto* self=reinterpret_cast<void*>(b.entity+0x14);bool result=false;
    if(throughHook)result=reinterpret_cast<SwitchFn>(base+(value?0x1B4D20:0x1B4D60))(self,&handle,&message);
    else result=value?originalTrue(self,&handle,&message):ToolNativeCallOriginalSetFalse(self,&handle,&message);
    assignTrigger(&message,&empty);assignHandle(&handle,&empty);return result;
}
bool __fastcall SetTrue(void* self,void*,void* handle,void* trigger){
    if(AccessNativeSwitchGate(self,handle,trigger,true))return true;
    return originalTrue(self,handle,trigger);
}
bool Signature(uintptr_t rva,const uint8_t* expected,size_t n){uint8_t bytes[20]{};return n<=sizeof(bytes)&&Copy(base+rva,bytes,n)&&!std::memcmp(bytes,expected,n);}
void Grant(const access_wire::Party& missing){
    const auto inv=LocalInventory();if(!inv)return;auto* self=reinterpret_cast<void*>(inv);
    for(unsigned i=0;i<missing.keycards;++i){addKeycard(self,missing.uids[i]);++grants;
        AIMP_INFO("access: party keycard %u granted to the local player",missing.uids[i]);}
    for(unsigned t=0;t<access_wire::Tools;++t){
        if(missing.toolsHas&(1u<<t)){grantTool(self,t);++grants;AIMP_INFO("access: party gating tool %u granted",t);}
        if(missing.levels[t]){setToolLevel(self,t,missing.levels[t]);++grants;AIMP_INFO("access: party gating tool %u level %u",t,missing.levels[t]);}
    }
}
void RunTwinOp(void* manager,const TwinOp& op){
    const auto inv=LocalInventory();
    if(op.kind==1&&inv){addKeycard(reinterpret_cast<void*>(inv),op.a);AIMP_INFO("access: twin keycard %u added locally",op.a);}
    else if(op.kind==2&&inv&&op.a<access_wire::Tools){grantTool(reinterpret_cast<void*>(inv),op.a);setToolLevel(reinterpret_cast<void*>(inv),op.a,op.b);
        AIMP_INFO("access: twin gating tool %u level %u added locally",op.a,op.b);}
    else if(op.kind==3&&op.a<access_catalog::Count&&LiveSwitch(bindings[op.a])){
        // Through the hooked entry: exactly what a local script or panel write does.
        const bool r=Dispatch(manager,bindings[op.a],op.b!=0,true);
        AIMP_INFO("access: twin local switch write %u=%u through the native entry (%d)",op.a,op.b,int(r));
    }else if(op.kind>=5&&op.kind<=7){
        uintptr_t ownInv=0,body=0,controller=0;if(!gearReady||!GearOwner(ownInv,body,controller))return;
        auto* self=reinterpret_cast<void*>(ownInv);bool ok=false;
        if(op.kind==5)ok=restoreSlot(self,body,op.a,1,nullptr);
        else if(op.kind==6){detachSlot(reinterpret_cast<void*>(controller),op.a,1);ok=!Word(controller+4*op.a);}
        else{GrantRecipe(op.a,op.b);ok=true;}
        AIMP_INFO("access: twin gear op %u:%u:%u (%d)",op.kind,op.a,op.b,int(ok));
    }else if(op.kind==4&&op.a<door_catalog::Count()){
        DoorPathSnapshot d;if(!DoorPathRead(door_catalog::Paths()[op.a],d))return;
        unsigned handle=0,message=0,empty=0;assignHandle(&handle,&d.allocation);makeCallback(manager,&message,&handle,0x4000000,0,nullptr);
        if(message){const auto r=reinterpret_cast<RequestFn>(base+0xE8B00)(reinterpret_cast<void*>(d.entity+0x18),&handle,&message);
            AIMP_INFO("access: twin local request_open door %u through the native entry (%u)",op.a,r&255);assignTrigger(&message,&empty);}
        assignHandle(&handle,&empty);
    }
}
}}
namespace aimp {
bool AccessNativeInstall(uintptr_t image){
    if(installed)return image==base;if(!image)return false;base=image;
    const uint8_t setTrue[]={0x56,0x8B,0xF1,0x80,0x7E,0x0C,0x00,0x57};
    const uint8_t add[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x33,0xC0,0x8D,0x91};
    const uint8_t grant[]={0x8B,0x44,0x24,0x04,0xC6,0x84,0xC1,0x78,0x03,0x00,0x00,0x01};
    const uint8_t level[]={0x8B,0x44,0x24,0x08,0x8B,0x54,0x24,0x04,0x89,0x84,0xD1,0x74,0x03,0x00,0x00};
    if(!Signature(0x1B4D20,setTrue,sizeof(setTrue))||!Signature(0x37FFA0,add,sizeof(add))||!Signature(0x37FF10,grant,sizeof(grant))||
       !Signature(0x37FF30,level,sizeof(level))||Word(base+0xE62880+0x39C)!=base+0x1B4D20){AIMP_WARN("access: native signature mismatch; door access sync off");return false;}
    assignHandle=reinterpret_cast<Assign>(base+0x673C0);assignTrigger=reinterpret_cast<Assign>(base+0xAA130);
    makeCallback=reinterpret_cast<Callback>(base+0x526FF0);addKeycard=reinterpret_cast<AddKeycardFn>(base+0x37FFA0);
    grantTool=reinterpret_cast<GrantToolFn>(base+0x37FF10);setToolLevel=reinterpret_cast<ToolLevelFn>(base+0x37FF30);
    const uint8_t recipe[]={0x80,0xB9,0xA0,0x00,0x00,0x00,0x00,0x75};
    const uint8_t detach[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};const uint8_t restore[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x64,0xA1,0,0,0,0};
    gearReady=Signature(0x38F230,recipe,sizeof(recipe))&&Signature(0x3D26D0,detach,sizeof(detach))&&Signature(0x39C150,restore,sizeof(restore));
    restoreSlot=reinterpret_cast<RestoreSlotFn>(base+0x39C150);detachSlot=reinterpret_cast<DetachSlotFn>(base+0x3D26D0);
    setRecipe=reinterpret_cast<RecipeFn>(base+0x38F230);
    if(!gearReady)AIMP_WARN("access: native signature mismatch; weapons, tracker and blueprints are not shared");
    installed=HookFunction(reinterpret_cast<void*>(base+0x1B4D20),reinterpret_cast<void*>(&SetTrue),reinterpret_cast<void**>(&originalTrue));
    AIMP_INFO("access: installed=%d (switch gate, party grants)",int(installed));return installed;
}
bool AccessNativeSwitchGate(void* self,void*,void*,bool value){
    if(!installed||!Gate())return false;
    const int index=IndexOfInterface(reinterpret_cast<uintptr_t>(self));if(index<0)return false;
    ++blocked;
    AcquireSRWLockShared(&mailbox);const bool echo=access_wire::Echo(desiredValid,desiredKnown,desiredValues,unsigned(index),value);ReleaseSRWLockShared(&mailbox);
    if(echo){++echoes;return true;}
    // The friend's own unlock/power-on near the door becomes a request; the host
    // applies it and its value comes back. Anything else is the friend's script.
    if(access_catalog::RequestableWrite(unsigned(index),value)){
        const unsigned door=access_catalog::DoorOf(unsigned(index));const auto now=GetTickCount();
        const float distance=AccessNativeLocalDoorDistance(door);
        const bool inReach=!access_catalog::Mechanism(unsigned(index))||(distance>=0&&distance<=access_catalog::LocalCaptureReachM);
        if(inReach&&now-captureAt[index]>=250){captureAt[index]=now;
            AcquireSRWLockExclusive(&mailbox);
            if(localRequestCount<_countof(localRequests))localRequests[localRequestCount++]={unsigned(index),value,now};
            ReleaseSRWLockExclusive(&mailbox);++capturedCount;
            AIMP_INFO("access: local %s=%u on door %u refused; sent to the host as a request (distance %.2f m)",
                access_catalog::KindName(access_catalog::KindOf(unsigned(index))),unsigned(value),door,distance);
        }
    }else if(const auto load=CharacterSpawnGeneration();refusedLoad[index]!=load){   // once per switch and load: a device that ends here never reaches the host
        refusedLoad[index]=load;
        AIMP_INFO("access: local %s=%u on door %u left to the host (not a use this game may ask for)",access_catalog::KindName(access_catalog::KindOf(unsigned(index))),unsigned(value),access_catalog::DoorOf(unsigned(index)));
    }
    return true;
}
void AccessNativePhase(uintptr_t image,void* manager,unsigned mode){
    if(!installed||image!=base||mode==1||mode==2)return;Execution e;
    if(!e.section||Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager)||!Word(base+0x134EF3C))return;
    const auto generation=CharacterSpawnGeneration();
    // The catalog is the active level's (door_catalog): a host that went into another level before it opened
    // the session resolved its file's level's switches in this generation; the live level becoming active
    // (CheckpointServedLevelActivate) resolves them again (host resolved 0).
    const auto* level=&active_level::Manifest();
    if(generation!=boundGeneration||level!=boundLevel){std::memset(bindings,0,sizeof(bindings));boundGeneration=generation;boundLevel=level;
        resolveCursor=resolvedCount=0;std::memset(retryAt,0,sizeof(retryAt));lastKnown={};lastValues={};}
    if(!generation){reason="no_load";return;}
    // Resolve progressively (a bounded number of lookups per pass), then keep
    // rechecking each binding's identity on use.
    for(unsigned n=0;n<24&&resolveCursor<access_catalog::Count;++n,++resolveCursor){
        const unsigned i=resolveCursor;if(!access_catalog::PackageDoor(access_catalog::DoorOf(i)))continue;
        if(Resolve(i,bindings[i]))++resolvedCount;
    }
    if(resolveCursor>=access_catalog::Count&&!(GetTickCount()&0x3F)){unsigned n=0;for(auto& b:bindings)n+=LiveSwitch(b);resolvedCount=n;}
    access_wire::Bitmap known{},values{};
    for(unsigned i=0;i<access_catalog::Count;++i){bool v=false;if(SwitchValue(bindings[i],v)){access_wire::SetBit(known,i,true);access_wire::SetBit(values,i,v);}}
    access_wire::Party party;const bool partyOk=ReadParty(party);access_wire::Gear gear;const bool gearOk=ReadGear(gear);
    // Take the mailbox (never held over native calls).
    bool follow=false;access_wire::Bitmap wantKnown{},wantValues{};access_wire::Party wanted;access_wire::Gear wantedGear;bool wantParty=false;
    Write writes[16];unsigned writeCount=0;TwinOp ops[4];unsigned opCount=0;
    AcquireSRWLockExclusive(&mailbox);
    follow=desiredValid;wantKnown=desiredKnown;wantValues=desiredValues;wanted=partyTarget;wantedGear=gearTarget;wantParty=partyWanted;
    writeCount=hostWriteCount;std::memcpy(writes,hostWrites,sizeof(writes));hostWriteCount=0;
    opCount=twinOpCount;std::memcpy(ops,twinOps,sizeof(ops));twinOpCount=0;
    lastKnown=known;lastValues=values;lastParty=party;lastGear=gear;lastPartyValid=partyOk&&(gearOk||!gearReady);
    ReleaseSRWLockExclusive(&mailbox);
    for(unsigned i=0;i<opCount;++i)RunTwinOp(manager,ops[i]);
    // Host: validated client writes, natively (the fan-out runs as for the host's own use).
    for(unsigned i=0;i<writeCount;++i){const auto& w=writes[i];bool v=false;
        if(w.index<access_catalog::Count&&SwitchValue(bindings[w.index],v)&&v!=w.value){
            if(Dispatch(manager,bindings[w.index],w.value,false)){++hostApplied;
                AIMP_INFO("access: host applied the friend's %s=%u on door %u",access_catalog::KindName(access_catalog::KindOf(w.index)),
                    unsigned(w.value),access_catalog::DoorOf(w.index));}
            else ++applyFailed;
        }
    }
    // Client: follow the host's value for every switch both sides resolved.
    unsigned diff=0,dispatched=0;const auto now=GetTickCount();
    if(follow&&Gate()){
        for(unsigned i=0;i<access_catalog::Count;++i){
            if(!access_wire::Bit(wantKnown,i)||!access_wire::Bit(known,i))continue;
            const bool want=access_wire::Bit(wantValues,i);if(access_wire::Bit(values,i)==want)continue;++diff;
            if(dispatched>=8||int32_t(now-retryAt[i])<0)continue;retryAt[i]=now+500;++dispatched;
            bool after=!want;
            if(Dispatch(manager,bindings[i],want,false)&&SwitchValue(bindings[i],after)&&after==want){++applied;
                AIMP_INFO("access: applied the host's %s=%u on door %u",access_catalog::KindName(access_catalog::KindOf(i)),unsigned(want),access_catalog::DoorOf(i));}
            else ++applyFailed;
        }
    }
    desiredDiff=diff;
    if(wantParty&&partyOk){const auto missing=access_wire::Missing(party,wanted);if(!access_wire::Empty(missing))Grant(missing);}
    if(gearGeneration!=generation){gearGeneration=generation;gearGrants={};std::memset(gearTries,0,sizeof(gearTries));}
    if(wantParty&&gearOk)GrantGear(gearGrants.Missing(gear,wantedGear));
    reason=follow?"following_host":(Gate()?"client_gate_waiting_host_state":"local");
}
AccessNativeSnapshot AccessNativeRead(){
    AccessNativeSnapshot s;s.installed=installed;s.gateClosed=Gate();s.generation=boundGeneration;s.resolved=resolvedCount;
    s.applied=applied;s.applyFailed=applyFailed;s.blocked=blocked;s.captured=capturedCount;s.grants=grants;s.desiredDiff=desiredDiff;s.hostWrites=hostApplied;s.echoes=echoes;
    AcquireSRWLockShared(&mailbox);s.known=lastKnown;s.values=lastValues;s.party=lastParty;s.gear=lastGear;s.partyValid=lastPartyValid;ReleaseSRWLockShared(&mailbox);
    s.reason=reason;return s;
}
void AccessNativeSetDesired(const access_wire::Bitmap& known,const access_wire::Bitmap& values){
    AcquireSRWLockExclusive(&mailbox);desiredValid=true;desiredKnown=known;desiredValues=values;ReleaseSRWLockExclusive(&mailbox);}
void AccessNativeClearDesired(){AcquireSRWLockExclusive(&mailbox);desiredValid=false;localRequestCount=0;hostWriteCount=0;ReleaseSRWLockExclusive(&mailbox);}
bool AccessNativeQueueWrite(unsigned index,bool value){
    AcquireSRWLockExclusive(&mailbox);const bool ok=index<access_catalog::Count&&hostWriteCount<_countof(hostWrites);
    if(ok)hostWrites[hostWriteCount++]={index,value};ReleaseSRWLockExclusive(&mailbox);return ok;}
void AccessNativeSetPartyTarget(const access_wire::Party& wanted,const access_wire::Gear& gear){AcquireSRWLockExclusive(&mailbox);partyWanted=true;partyTarget=wanted;gearTarget=gear;ReleaseSRWLockExclusive(&mailbox);}
void AccessNativeClearPartyTarget(){AcquireSRWLockExclusive(&mailbox);partyWanted=false;partyTarget={};gearTarget={};ReleaseSRWLockExclusive(&mailbox);}
bool AccessNativePopRequest(AccessLocalRequest& out){
    AcquireSRWLockExclusive(&mailbox);const bool any=localRequestCount!=0;
    if(any){out=localRequests[0];std::memmove(localRequests,localRequests+1,sizeof(localRequests[0])*(--localRequestCount));}
    ReleaseSRWLockExclusive(&mailbox);return any;}
float AccessNativeDoorDistance(unsigned door,uintptr_t body){
    float d[3]{},p[3]{};if(!body||!DoorPosition(door,d)||!Copy(body+0x70,p,sizeof(p)))return -1;return Distance(d,p);}
float AccessNativeLocalDoorDistance(unsigned door){return AccessNativeDoorDistance(door,LocalBody());}
const char* AccessTwinCommand(const std::string& command){
    if(!installed)return "access_unavailable";
    TwinOp op;const char* args=command.c_str();unsigned a=0,b=0;
    if(command.rfind("twin-access-keycard:",0)==0){if(sscanf_s(args+20,"%u",&a)!=1||!a)return "access_bad_keycard";op={1,a,0};}
    else if(command.rfind("twin-access-tool:",0)==0){if(sscanf_s(args+17,"%u:%u",&a,&b)!=2||a>=access_wire::Tools||b>16)return "access_bad_tool";op={2,a,b};}
    else if(command.rfind("twin-access-switch:",0)==0){if(sscanf_s(args+19,"%u:%u",&a,&b)!=2||a>=access_catalog::Count||b>1)return "access_bad_switch";op={3,a,b};}
    else if(command.rfind("twin-access-use:",0)==0){if(sscanf_s(args+16,"%u",&a)!=1||a>=door_catalog::Count())return "access_bad_door";op={4,a,0};}
    else if(command.rfind("twin-access-weapon:",0)==0){if(sscanf_s(args+19,"%u",&a)!=1||a>=access_wire::GearSlots)return "access_bad_weapon";op={5,a,0};}
    else if(command.rfind("twin-access-unweapon:",0)==0){if(sscanf_s(args+21,"%u",&a)!=1||a>=access_wire::GearSlots)return "access_bad_weapon";op={6,a,0};}
    else if(command.rfind("twin-access-recipe:",0)==0){if(sscanf_s(args+19,"%u:%u",&a,&b)!=2||a>=access_wire::GearRecipes||!b||b>access_wire::GearRecipeLevels)return "access_bad_recipe";op={7,a,b};}
    else return "unknown_twin_command";
    AcquireSRWLockExclusive(&mailbox);const bool ok=twinOpCount<_countof(twinOps);if(ok)twinOps[twinOpCount++]=op;ReleaseSRWLockExclusive(&mailbox);
    return ok?"access_queued":"access_busy";
}
std::string AccessNativeGearJson(){
    AcquireSRWLockShared(&mailbox);const auto own=lastGear,party=gearTarget;ReleaseSRWLockShared(&mailbox);
    auto text=[](const access_wire::Gear& g){char row[120];snprintf(row,sizeof(row),"\"weapons\":%u,\"recipes\":[%u,%u,%u,%u,%u,%u,%u]",g.weapons,
        g.recipes[0],g.recipes[1],g.recipes[2],g.recipes[3],g.recipes[4],g.recipes[5],g.recipes[6]);return std::string(row);};
    return "{\"ready\":"+std::string(gearReady?"true":"false")+","+text(own)+",\"party\":{"+text(party)+"},\"granted\":"+std::to_string(gearGranted.load())+
        ",\"refused\":"+std::to_string(gearRefused.load())+"}";
}
std::string AccessNativeDoorsJson(){
    std::string out="[";char row[200];bool comma=false;
    for(unsigned i=0;i<door_catalog::Count();++i){float p[3]{};uint32_t flags=0;if(!DoorPosition(i,p,&flags))continue;
        snprintf(row,sizeof(row),"%s{\"i\":%u,\"kind\":\"%s\",\"flags\":%u,\"pos\":[%.3f,%.3f,%.3f]}",comma?",":"",i,
            access_catalog::DoorKindName(access_catalog::KindOfDoor(i)),flags,p[0],p[1],p[2]);out+=row;comma=true;}
    return out+"]";
}
}
