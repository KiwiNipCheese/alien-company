// Host fresh checkpoint image (game/fresh_checkpoint.h).
#include "game/fresh_checkpoint.h"
#include "game/fresh_checkpoint_image.h"
#include "game/checkpoint_identity.h"
#include "game/beat_relay.h"
#include "game/story_triggers.h"
#include "game/character_spawn.h"
#include "game/level_registry.h"
#include "game/rejoin_inventory.h"
#include "game/friend_saves.h"
#include "game/join_arrival.h"
#include "game/movie_relay.h"
#include "game/private_hiding_graph.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace aimp { namespace {
namespace fci=fresh_checkpoint_image;
uintptr_t image=0;bool installed=false;
SRWLOCK lock=SRWLOCK_INIT;
// Shared between the session thread and the frame pass, under `lock`.
struct Request {uint64_t key=0;uint32_t generation=0,requestedAt=0;bool pending=false,friendInventory=false,fromSave=false;FullPlayerEquipmentState inventory{};FreshCheckpointFromSave save{};} request;
struct Result {uint64_t key=0;uint32_t generation=0;std::vector<uint8_t> bytes;const char* reason="idle";bool ready=false,failed=false;} result;
FreshCheckpointSnapshot status;
constexpr uint32_t GateWaitMs=30000;
bool Copy(uintptr_t p,void* o,size_t n){if(!p)return false;__try{std::memcpy(o,reinterpret_cast<void*>(p),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t p){uint32_t v=0;Copy(p,&v,4);return v;}
bool Put(uintptr_t p,const void* v,size_t n){if(!p)return false;__try{std::memcpy(reinterpret_cast<void*>(p),v,n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint64_t NowUs(){static LARGE_INTEGER f{};if(!f.QuadPart)QueryPerformanceFrequency(&f);LARGE_INTEGER n;QueryPerformanceCounter(&n);
    return uint64_t(n.QuadPart)*1000000ULL/uint64_t(f.QuadPart);}
using Serialize=void(__thiscall*)(void*,uint32_t*);
using Stamp=void(__cdecl*)();
using Verify=uint64_t(__cdecl*)(uintptr_t);
using Valid=bool(__cdecl*)();
using Gate=bool(__cdecl*)();
// Native calls only (no C++ unwinding in this frame). 0 = returned.
int CallGate(uintptr_t gate,bool& open){__try{open=reinterpret_cast<Gate>(gate)();return 0;}__except(EXCEPTION_EXECUTE_HANDLER){return 1;}}
// The live level's Checkpoint entities: level controller (= snapshot manager) list +0x3C of strong
// handles (handle +0xC = the entity, debug_checkpoint.cpp); each one's token is 8C3360(entity, out),
// the reference Checkpoint.trigger (1D8C10) hands the setter 51E1F0. Names through 922220 for the log.
using TokenOf=uint32_t*(__thiscall*)(void*,uint32_t*);
using NameOf=const char*(__thiscall*)(void*,uint32_t);
int CallTokenOf(uintptr_t entity,uint32_t* out){__try{reinterpret_cast<TokenOf>(image+0x4C3360)(reinterpret_cast<void*>(entity),out);return 0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return 1;}}
int CallNameOf(uintptr_t manager,uint32_t index,char* out,size_t cap){out[0]=0;
    __try{const char* n=reinterpret_cast<NameOf>(image+0x522220)(reinterpret_cast<void*>(manager),index);
        if(n)strncpy_s(out,cap,n,_TRUNCATE);return 0;}
    __except(EXCEPTION_EXECUTE_HANDLER){out[0]=0;return 1;}}
std::vector<fci::TokenPair> LevelCheckpoints(uintptr_t mgr){
    std::vector<fci::TokenPair> out;const auto list=Word(mgr+0x3C);const auto count=list?Word(list+8):0,array=list?Word(list+0xC):0;
    if(!list||!array||!count||count>256)return out;
    for(unsigned i=0;i<count;++i){const auto handle=Word(array+4*i),entity=handle?Word(handle+0xC):0;fci::TokenPair t;
        if(!entity||CallTokenOf(entity,t.v)){out.clear();return out;} // one unreadable entry: keep the restored token
        out.push_back(t);}
    return out;
}
// The friend's place beside the host, written into the image between its making and its stamp (fresh_checkpoint_image.h FindPlace).
struct Placement {bool want=false,done=false;uint8_t key[fci::PlaceBytes]{};float point[3]{};unsigned matches=0;uint32_t at=0;};
int CallSerialize(uintptr_t manager,uint32_t* token,uintptr_t header,const uint32_t* restoredToken,Placement& place,uint64_t& serializeUs,uint64_t& stampUs){
    __try{
        const auto t0=NowUs();reinterpret_cast<Serialize>(image+0x530A50)(reinterpret_cast<void*>(manager),token);
        // The image keeps the token of the checkpoint the host's world was
        // restored from: the loader resolves it (message 0x59, the player's
        // restore point). A token that names no entity leaves the restoring
        // client on the loading screen.
        std::memcpy(reinterpret_cast<void*>(header+fresh_checkpoint_image::TokenOffset),restoredToken,8);
        if(place.want){
            const auto bytes=reinterpret_cast<uint8_t*>(header);
            place.matches=fci::FindPlace(bytes,fci::ImageBytes,*reinterpret_cast<const uint32_t*>(bytes+fci::UsedOffset),place.key,place.at);
            if(place.matches==1){std::memcpy(bytes+place.at,place.point,12);place.done=true;}
        }
        const auto t1=NowUs();reinterpret_cast<Stamp>(image+0x534230)();
        serializeUs=t1-t0;stampUs=NowUs()-t1;return 0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return 1;}
}
int CallVerify(uintptr_t header,uint64_t& hash,bool& valid){
    __try{hash=reinterpret_cast<Verify>(image+0x533C10)(header);valid=reinterpret_cast<Valid>(image+0x533A10)();return 0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return 1;}
}
// An image that does not verify with the friend's place in it: the host's own place back, stamped again.
int CallUnplace(uintptr_t header,const Placement& place){
    __try{std::memcpy(reinterpret_cast<uint8_t*>(header)+place.at,place.key,12);reinterpret_cast<Stamp>(image+0x534230)();return 0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return 1;}
}
// [net] rejoin_inventory (game/rejoin_inventory.h): the joining friend's own rows and gating tools stand in
// the host's inventory ([[12F0C88]+0x44]) for the one serializer call; the host's bytes are put back at once.
namespace ri=rejoin_inventory;
static_assert(sizeof(ri::Row)==ri::RowStride,"inventory row layout");
struct InventorySwap {uintptr_t inventory=0;uint8_t rows[ri::RowsBytes]{},gating[ri::GatingBytes]{};bool active=false;
    // Single words beside the inventory (a weapon's clip and staged rounds, the player's health), from a save only.
    struct Of {uintptr_t at=0;uint32_t own=0,put=0;} words[16]{};unsigned count=0;uint32_t health=0;ri::Clips clips{};
    bool Set(uintptr_t at,uint32_t put){uint32_t own=0;if(count==16||!Copy(at,&own,4)||!Put(at,&put,4))return false;words[count++]={at,own,put};return true;}
    // What the game itself has changed meanwhile is the game's.
    void WordsBack(){while(count){const auto& w=words[--count];if(Word(w.at)==w.put)Put(w.at,&w.own,4);}}};
// The host catalog ([[12F0C88]+0x40], vtable EF3EA4: +4 node list, node+0 item, node+8 next) entry of a key
// (item+0x14), as the restore 3C2DC0 finds it.
uint32_t CatalogDef(uintptr_t catalog,uint32_t key){
    if(!catalog||!key||Word(catalog)!=image+0xEF3EA4)return 0;
    uintptr_t node=Word(catalog+4);
    for(unsigned n=0;node&&n<4096;++n,node=Word(node+8)){const auto item=Word(node);if(item&&Word(item+0x14)==key)return item;}
    return 0;
}
// Rounds the host's own weapons stage for an Ammo item (vtable EF40B0: +0x50 weapon, +0x54 kind; a weapon
// in controller slot s matches by +0x44/+0xD0, staged at +0xDC; full_player_equipment.cpp StagedRounds).
uint32_t HostStaged(uintptr_t player,uintptr_t catalog,uint32_t key){
    const auto item=CatalogDef(catalog,key);if(!item||Word(item)!=image+0xEF40B0)return 0;
    const auto weapon=Word(item+0x50),kind=Word(item+0x54),controller=Word(player+0x1100);
    if(!weapon||!controller||Word(controller+0x1528)!=player)return 0;
    uint32_t staged=0;
    for(unsigned slot=0;slot<7;++slot){if(!FullPlayerEquipmentUsesAmmo(slot))continue;const auto w=Word(controller+4*slot);
        if(w&&Word(w+0x44)==weapon&&Word(w+0xD0)==kind){const auto n=Word(w+0xDC);if(n<=100000)staged+=n;}}
    return staged;
}
// The game's weapon object of this player's slot, or 0.
uintptr_t WeaponOf(uintptr_t player,unsigned slot){const auto controller=Word(player+0x1100);return controller&&Word(controller+0x1528)==player?Word(controller+4*slot):0;}
uint32_t AmmoKeyOf(uintptr_t catalog,uintptr_t weapon,uint32_t kind){
    if(!catalog||!weapon||Word(catalog)!=image+0xEF3EA4)return 0;
    const auto type=Word(weapon+0x44);uintptr_t node=Word(catalog+4);
    for(unsigned n=0;type&&node&&n<4096;++n,node=Word(node+8)){const auto item=Word(node);
        if(item&&Word(item)==image+0xEF40B0&&Word(item+0x50)==type&&Word(item+0x54)==kind)return Word(item+0x14);}
    return 0;
}
const char* SwapInFriendInventory(FullPlayerEquipmentState s,const FreshCheckpointFromSave* save,uintptr_t world,uintptr_t player,InventorySwap& swap,
    unsigned& rowsChanged,unsigned& gatingChanged){
    rowsChanged=gatingChanged=0;
    const auto inventory=world?Word(world+0x44):0,catalog=world?Word(world+0x40):0;
    if(!inventory||!player||Word(inventory+0x3BC0)!=player||Word(player)!=image+0xEF5D80)return "host_inventory_unreadable";
    ri::Plan plan;
    if(save){
        ri::Weapon weapons[7]{};
        for(unsigned slot=0;slot<7;++slot)if(const auto w=WeaponOf(player,slot))weapons[slot]={true,Word(w+0xD0),Word(w+0xE0)};
        ri::Load(s,weapons,[&](unsigned slot,uint32_t kind){return AmmoKeyOf(catalog,WeaponOf(player,slot),kind);},swap.clips);
    }
    // From a save nothing is staged in the image's weapons (below), so the reserves are whole.
    if(const char* why=ri::Build(s,[&](uint32_t key){return save?0u:HostStaged(player,catalog,key);},plan))return why;
    if(!Copy(inventory+ri::RowsOffset,swap.rows,sizeof(swap.rows))||!Copy(inventory+ri::GatingOffset,swap.gating,sizeof(swap.gating)))
        return "host_inventory_unreadable";
    ri::Row rows[ri::Rows];std::memcpy(rows,swap.rows,sizeof(rows));
    if(const char* why=ri::Apply(rows,plan,[&](uint32_t def){return Word(def+0x14);},[&](uint32_t key){return CatalogDef(catalog,key);},rowsChanged))
        return why;
    uint8_t gating[ri::GatingBytes];std::memcpy(gating,swap.gating,sizeof(gating));if(save)ri::KeepHostTools(plan,swap.gating);gatingChanged=ri::ApplyGating(gating,plan);
    swap.inventory=inventory;
    if(!Put(inventory+ri::RowsOffset,rows,sizeof(rows))||!Put(inventory+ri::GatingOffset,gating,sizeof(gating))){
        Put(inventory+ri::RowsOffset,swap.rows,sizeof(swap.rows));Put(inventory+ri::GatingOffset,swap.gating,sizeof(swap.gating));
        return "host_inventory_write_failed";}
    swap.active=true;
    if(save){
        for(unsigned slot=0;slot<7;++slot){const auto w=FullPlayerEquipmentUsesAmmo(slot)?WeaponOf(player,slot):0;if(!w)continue;
            if(Word(w+0xDC))swap.Set(w+0xDC,0);
            // The chambers go with the clip (124160 saves +E0, +DC and +E4): the friend had its own clip in a gun with the host's count of
            // chambers, spent cases that its copy here did not have. Its first reload then emptied the clip where the copy's topped it up,
            // and from the second on the copy was stuck with rounds left out (full_player_equipment.h FullPlayerLeftoverRounds).
            // Five guns with three words each and the health: `words` is just enough.
            if(swap.clips.mask&(1u<<slot)){swap.Set(w+0xE0,swap.clips.rounds[slot]);swap.Set(w+0xE4,swap.clips.rounds[slot]);}}
        // Body +33C: health, and the most of it in the high half (NativePlayerHealthCapture).
        const auto packed=Word(player+0x33C);const auto health=friend_saves::HealthOf(save->health,save->maximum,packed>>16);
        if(health&&swap.Set(player+0x33C,(packed&0xFFFF0000u)|health))swap.health=health;
    }
    return nullptr;
}
void SwapBack(InventorySwap& swap){
    if(!swap.active)return;
    swap.WordsBack();
    Put(swap.inventory+ri::RowsOffset,swap.rows,sizeof(swap.rows));Put(swap.inventory+ri::GatingOffset,swap.gating,sizeof(swap.gating));
    swap.active=false;
}
void Fail(const char* why){
    AcquireSRWLockExclusive(&lock);
    request.pending=false;result={};result.key=request.key;result.generation=request.generation;result.failed=true;result.reason=why;
    ReleaseSRWLockExclusive(&lock);
    status.pending=false;status.failed=true;status.ready=false;status.state=why;++status.failures;
    AIMP_WARN("fresh checkpoint: %s (generation %u)",why,request.generation);
}
}
void FreshCheckpointInstall(uintptr_t base){
    if(installed)return;image=base;
    // 530A50 prologue (push ebp; mov ebp,esp; push -1) and 534230 / 533C10
    // entry bytes of the retail build; a different exe never serializes.
    uint8_t a[5]{},b[3]{},c[3]{};
    installed=Copy(base+0x530A50,a,5)&&a[0]==0x55&&a[1]==0x8B&&a[2]==0xEC&&a[3]==0x6A&&a[4]==0xFF&&
        Copy(base+0x534230,b,3)&&b[0]==0x55&&b[1]==0x8B&&b[2]==0xEC&&Copy(base+0x533C10,c,3)&&c[0]==0x55&&c[1]==0x8B&&c[2]==0xEC;
    status.installed=installed;
    if(!installed)AIMP_WARN("fresh checkpoint: serializer signatures differ (530A50 %02X %02X %02X %02X %02X); fresh images unavailable",a[0],a[1],a[2],a[3],a[4]);
}
bool FreshCheckpointWorldToken(uint32_t (&out)[2]){
    out[0]=out[1]=0;if(!image)return false;
    const auto header=Word(image+0x134EF84);char magic[4]{};
    return header&&Copy(header,magic,4)&&!std::memcmp(magic,"IAAC",4)&&Copy(header+fci::TokenOffset,out,8)&&(out[0]||out[1]);
}
const char* FreshCheckpointWorldLevelActivate(){
    const auto header=image?Word(image+0x134EF84):0;char magic[4]{};
    if(!header||!Copy(header,magic,4)||std::memcmp(magic,"IAAC",4))return "host_world_image_unreadable";
    std::vector<uint8_t> bytes(fci::ImageBytes);
    if(!Copy(header,bytes.data(),bytes.size()))return "host_world_image_unreadable";
    return CheckpointServedLevelActivate(bytes.data(),unsigned(bytes.size()));
}
bool FreshCheckpointRequest(uint32_t generation,uint64_t key,const FullPlayerEquipmentState* friendInventory,const FreshCheckpointFromSave* fromSave){
    if(!installed||!generation||!key)return false;
    AcquireSRWLockExclusive(&lock);
    request={};request.key=key;request.generation=generation;request.requestedAt=GetTickCount();request.pending=true;
    if(friendInventory){request.friendInventory=true;request.inventory=*friendInventory;if(fromSave){request.fromSave=true;request.save=*fromSave;}}
    result={};result.key=key;result.generation=generation;result.reason="pending";
    ReleaseSRWLockExclusive(&lock);
    status.friendState=friendInventory?"requested":"none";status.friendRevision=friendInventory?friendInventory->revision:0;
    status.friendRows=status.friendGating=status.friendClips=status.friendHealth=0;
    status.pending=true;status.ready=status.failed=false;status.state="requested";status.key=key;status.generation=generation;
    status.requestedAt=request.requestedAt;status.waits=0;++status.requests;
    return true;
}
const char* FreshCheckpointTake(uint64_t key,std::vector<uint8_t>& out){
    out.clear();AcquireSRWLockExclusive(&lock);
    const char* state="pending";
    if(result.key!=key)state="no_request";
    else if(result.ready){out=std::move(result.bytes);result={};state="ready";}
    else if(result.failed){state=result.reason;result={};}
    ReleaseSRWLockExclusive(&lock);return state;
}
void FreshCheckpointCancel(){AcquireSRWLockExclusive(&lock);request={};result={};ReleaseSRWLockExclusive(&lock);status.pending=false;}
void FreshCheckpointPhase(uintptr_t base,void* manager,unsigned){
    if(!installed||base!=image)return;
    AcquireSRWLockShared(&lock);const auto want=request;ReleaseSRWLockShared(&lock);
    if(!want.pending||MovieRelayHoldsImage())return;   // a movie that began after the request: movie_relay.h
    const auto generation=CharacterSpawnGeneration();
    if(generation!=want.generation){Fail("generation_changed_before_serialization");return;}
    const auto mgr=Word(image+0x134EF40);
    if(!mgr||reinterpret_cast<uintptr_t>(manager)!=mgr)return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(section);
    struct Leave{CRITICAL_SECTION* s;~Leave(){LeaveCriticalSection(s);}} leave{section};
    fci::ManagerState m;m.mode=Word(mgr+0xA4);m.world=Word(mgr+0xB8);m.token[0]=Word(mgr+0x80);m.token[1]=Word(mgr+0x84);
    const auto gate=Word(mgr+0xC0);
    if(gate&&CallGate(gate,m.gate)){Fail("save_gate_faulted");return;}
    status.saveGate=m.gate; // diagnostic only (fresh_checkpoint_image.h Blocked)
    if(const char* blocked=fci::Blocked(m)){
        ++status.waits;status.state=blocked;
        if(GetTickCount()-want.requestedAt>GateWaitMs)Fail(blocked);
        return;
    }
    const auto header=Word(image+0x134EF84),buffer=Word(image+0x134EF80);
    char magic[4]{};
    if(!header||header!=buffer||!Copy(header,magic,4)||std::memcmp(magic,"IAAC",4)){Fail("image_buffer_unreadable");return;}
    // The host's own image: restored after the copy.
    std::vector<uint8_t> original(fci::ImageBytes);
    if(!Copy(header,original.data(),original.size())){Fail("image_backup_failed");return;}
    // The temporary-entity list without the mod's private temporaries.
    const auto list=Word(mgr+0x28);
    const auto count=list?Word(list+8):0,array=list?Word(list+0xC):0;
    std::vector<fci::Entry> entries;std::vector<uint32_t> keep;unsigned excluded=0;
    if(list&&count){
        if(count>4096||!array){Fail("temporary_list_unreadable");return;}
        entries.resize(count);
        for(unsigned i=0;i<count;++i){entries[i].handle=Word(array+4*i);entries[i].object=entries[i].handle?Word(entries[i].handle+0xC):0;}
        const uint32_t ours[3]={uint32_t(FullPlayerIdentityTemporary()),uint32_t(PlayerHidingPrivateTemporary()),uint32_t(PlayerHidingKillPrivateTemporary())};
        uint32_t left[64]{};const unsigned leftCount=private_hiding_graph::AbandonedTemporaries(left,64);
        uint32_t exclude[6+2*64]{};unsigned n=0;
        for(unsigned i=0;i<leftCount;++i){exclude[n++]=left[i];if(const auto object=Word(left[i]+0xC))exclude[n++]=object;}
        for(auto h:ours)if(h){exclude[n++]=h;if(const auto object=Word(h+0xC))exclude[n++]=object;}
        fci::Keep(entries.data(),count,exclude,n,keep,excluded);
        if(excluded){
            const uint32_t kept=uint32_t(keep.size());
            if(!Put(array,keep.data(),keep.size()*4)||!Put(list+8,&kept,4)){
                // Put the list back exactly as it was.
                std::vector<uint32_t> handles(count);for(unsigned i=0;i<count;++i)handles[i]=entries[i].handle;
                Put(array,handles.data(),handles.size()*4);Put(list+8,&count,4);Fail("temporary_list_exclusion_failed");return;}
        }
    }
    uint32_t token[2]={fci::Token[0],fci::Token[1]};uint64_t serializeUs=0,stampUs=0,hash=0;bool valid=false;
    uint32_t restored[2]{},chosen[2]{};std::memcpy(restored,original.data()+fci::TokenOffset,8);
    // The restored token must name a Checkpoint of the live level (fresh_checkpoint_image.h ChooseToken).
    const auto checkpoints=LevelCheckpoints(mgr);
    const int pick=fci::ChooseToken(restored,checkpoints,chosen);
    if(pick==-2){Fail(restored[0]||restored[1]?"no_checkpoint_of_the_live_level_for_the_token":"host_image_has_no_checkpoint_token");return;}
    status.checkpoints=uint32_t(checkpoints.size());status.tokenIndex=pick;
    status.restoredToken[0]=restored[0];status.restoredToken[1]=restored[1];
    if(pick>=0){char name[96];CallNameOf(mgr,uint32_t(pick),name,sizeof(name));strncpy_s(status.tokenName,name,_TRUNCATE);
        if(status.loggedPick!=pick||std::strcmp(status.loggedName,name)){status.loggedPick=pick;strncpy_s(status.loggedName,name,_TRUNCATE);
            AIMP_INFO("fresh checkpoint: the host's world came from %08X:%08X (a mission's own checkpoint, whose opening would play again, or one of "
                "another level); the image carries Checkpoint [%d] '%s' (%08X:%08X) of the live level's %u instead",
                restored[0],restored[1],pick,name,chosen[0],chosen[1],unsigned(checkpoints.size()));
            for(unsigned i=0;i<checkpoints.size();++i){CallNameOf(mgr,i,name,sizeof(name));
                AIMP_INFO("fresh checkpoint:   live Checkpoint [%u] %08X:%08X '%s'",i,checkpoints[i].v[0],checkpoints[i].v[1],name);}}}
    else{status.tokenName[0]=0;
        if(!checkpoints.empty()&&status.loggedPick!=-1){status.loggedPick=-1;
            AIMP_INFO("fresh checkpoint: the restored token %08X:%08X is one of the live level's %u Checkpoint entities; kept",
                restored[0],restored[1],unsigned(checkpoints.size()));}}
    // A host hidden in a cupboard: its concealment (Character body+423C bits 13/14/21/31,
    // invisible +2D9) is part of the player record the serializer writes, so a joining
    // client loaded its own player concealed with no hiding command to ever end it,
    // its hiding source never published a baseline and admission timed out (twin
    // rejoin_host_hidden: client flags 80002000, invisible 1,
    // commands 0). The image carries a visible player; the host's own bytes come back.
    const auto playerWorld=Word(image+0x12F0C88),playerInventory=playerWorld?Word(playerWorld+0x44):0;
    const auto player=playerInventory?Word(playerInventory+0x3BC0):0;
    static const unsigned concealOffsets[]={0x423C+13,0x423C+14,0x423C+21,0x423C+31,0x2D9};
    uint8_t concealed[5]{};bool unconcealed=false;
    if(player&&Word(player)==image+0xEF5D80){bool any=false;
        for(unsigned i=0;i<5;++i){if(!Copy(player+concealOffsets[i],&concealed[i],1)){any=false;break;}any=any||concealed[i];}
        if(any){const uint8_t zero=0;unconcealed=true;for(auto offset:concealOffsets)Put(player+offset,&zero,1);}}
    // A friend joining again keeps its own inventory (game/rejoin_inventory.h): its rows and gating tools
    // stand in the host's inventory for this call only. A refusal serves the host's, as before.
    InventorySwap swap;unsigned friendRows=0,friendGating=0;const char* friendWhy=nullptr;
    if(want.friendInventory){
        friendWhy=SwapInFriendInventory(want.inventory,want.fromSave?&want.save:nullptr,playerWorld,player,swap,friendRows,friendGating);
        if(friendWhy)AIMP_WARN("fresh checkpoint: the joining friend's own inventory (revision %u) is not in this image: %s; "
            "it carries the host's",want.inventory.revision,friendWhy);
    }
    // Chosen now, in this frame, from the very position the serializer is about to write.
    Placement place;
    if(Config::Get().arrivalInImage&&player&&Word(player)==image+0xEF5D80&&JoinArrivalImagePoint(image,place.point)&&
       Copy(player+0x70,place.key,12)&&Copy(player+0x174,place.key+12,4)){place.want=true;place.point[1]+=fci::PlaceLiftM;}
    const int fault=CallSerialize(mgr,token,header,chosen,place,serializeUs,stampUs);
    SwapBack(swap);
    if(want.friendInventory){
        status.friendState=friendWhy?friendWhy:"applied";status.friendRevision=want.inventory.revision;
        status.friendRows=friendRows;status.friendGating=friendGating;status.friendClips=swap.clips.mask;status.friendHealth=swap.health;
        if(friendWhy)++status.friendRefused;else{++status.friendApplied;
            AIMP_INFO("fresh checkpoint: the image carries the joining friend's own inventory (equipment revision %u: %u rows, "
                "%u gating tools differ from the host's); the host's inventory put back",want.inventory.revision,friendRows,friendGating);
            if(want.fromSave)AIMP_INFO("fresh checkpoint: that is what the friend had at this save; its loaded rounds (weapons %02X, %u of another kind put back, "
                "%u lost) and its health (%u; 0 = the host's) go with it",swap.clips.mask,swap.clips.moved,swap.clips.lost,swap.health);}
    }
    if(unconcealed){for(unsigned i=0;i<5;++i)Put(player+concealOffsets[i],&concealed[i],1);
        AIMP_INFO("fresh checkpoint: the host hides; its concealment (%02X%02X%02X%02X invisible %u) is left out of the image",
            concealed[0],concealed[1],concealed[2],concealed[3],unsigned(concealed[4]));}
    int verifyFault=fault?1:CallVerify(header,hash,valid);
    if(!fault&&place.done&&(verifyFault||!valid||uint32_t(hash)!=Word(header+8)||uint32_t(hash>>32)!=Word(header+0xC))){
        AIMP_WARN("fresh checkpoint: the image does not verify with the friend's place in it; made without it");
        place.done=false;verifyFault=CallUnplace(header,place)?1:CallVerify(header,hash,valid);}
    if(excluded){std::vector<uint32_t> handles(count);for(unsigned i=0;i<count;++i)handles[i]=entries[i].handle;
        Put(array,handles.data(),handles.size()*4);Put(list+8,&count,4);}
    std::vector<uint8_t> bytes(fci::ImageBytes);
    const bool copied=!fault&&Copy(header,bytes.data(),bytes.size());
    const uint32_t stored[2]={Word(header+8),Word(header+0xC)},used=Word(header+0x1C);
    // The host's next native save, death re-save or restore sees its own image.
    Put(header,original.data(),original.size());
    if(fault){Fail("serializer_faulted");return;}
    if(verifyFault){Fail("verifier_faulted");return;}
    if(!copied){Fail("image_copy_failed");return;}
    if(uint32_t(hash)!=stored[0]||uint32_t(hash>>32)!=stored[1]){Fail("header_hash_mismatch_533C10");return;}
    if(!valid){Fail("image_invalid_533A10");return;}
    // A CHSV header naming a registered session level. Not necessarily the active level: a host that went
    // into another level alone before it opened the session still has its checkpoint file's level active;
    // the session thread makes the image's level active (CheckpointServedLevelActivate, verified) before it
    // composes and offers it. (This was SupportedCheckpoint, the active level only: such a host refused its
    // own world on every Hello.)
    {char level[load_wire::CheckpointLevelBytes]{};const level_manifest::Manifest* m=nullptr;
     if(!load_wire::CheckpointLevel(bytes.data(),unsigned(bytes.size()),level)||!(m=level_registry::FindByNativeName(level))||!m->session){
        Fail("image_level_not_a_session_level");return;}}
    status.serializeUs=uint32_t(serializeUs);status.stampUs=uint32_t(stampUs);status.imageUsed=used;
    status.temporaries=count;status.excluded=excluded;status.hash[0]=stored[0];status.hash[1]=stored[1];
    status.token[0]=chosen[0];status.token[1]=chosen[1];
    status.builtAt=GetTickCount();++status.built;status.pending=false;status.ready=true;status.failed=false;status.state="ready";
    // Before the session thread can take the image: its barrier names the same point.
    place.point[1]-=fci::PlaceLiftM;JoinArrivalImagePlaced(generation,place.done?place.point:nullptr);
    status.placed=place.done;status.placeMatches=place.matches;if(place.done)++status.placedImages;
    if(place.done)AIMP_INFO("fresh checkpoint: the image puts the friend at %.2f,%.2f,%.2f beside this player (its record at +%X)",place.point[0],place.point[1],place.point[2],place.at);
    else if(Config::Get().arrivalInImage)AIMP_INFO("fresh checkpoint: the friend's place is not in this image (%s, %u matches); it is placed after its load",place.want?"record not found once":"no point",place.matches);
    AcquireSRWLockExclusive(&lock);
    if(request.pending&&request.key==want.key&&request.generation==want.generation){
        request.pending=false;result={};result.key=want.key;result.generation=want.generation;result.bytes=std::move(bytes);
        result.ready=true;result.reason="ready";
    }
    ReleaseSRWLockExclusive(&lock);
    StoryTriggersImageTaken();
    BeatRelayImageTaken();   // the joining friend holds every story beat so far (beat_relay.h)
    AIMP_INFO("fresh checkpoint: serialized the live world (generation %u) in %.1f ms + hash %.1f ms; image %u bytes used, hash %08X:%08X "
        "verified by 533C10/533A10; %u temporaries, %u private excluded; host image restored, nothing written",
        generation,serializeUs/1000.0,stampUs/1000.0,used,stored[0],stored[1],count,excluded);
}
FreshCheckpointSnapshot FreshCheckpointRead(){return status;}
std::string FreshCheckpointJson(){const auto s=status;std::ostringstream o;char hash[24];std::snprintf(hash,sizeof(hash),"%08X:%08X",s.hash[0],s.hash[1]);
    o<<"{\"installed\":"<<(s.installed?"true":"false")<<",\"state\":\""<<s.state<<"\",\"pending\":"<<(s.pending?"true":"false")
     <<",\"ready\":"<<(s.ready?"true":"false")<<",\"failed\":"<<(s.failed?"true":"false")<<",\"generation\":"<<s.generation
     <<",\"requests\":"<<s.requests<<",\"built\":"<<s.built<<",\"failures\":"<<s.failures<<",\"waits\":"<<s.waits
     <<",\"serializeUs\":"<<s.serializeUs<<",\"stampUs\":"<<s.stampUs<<",\"imageUsed\":"<<s.imageUsed
     <<",\"saveGate\":"<<(s.saveGate?"true":"false")<<",\"temporaries\":"<<s.temporaries<<",\"excluded\":"<<s.excluded<<",\"hash\":\""<<hash<<"\",\"token\":\""<<std::hex<<s.token[0]<<":"<<s.token[1]
     <<"\",\"restoredToken\":\""<<s.restoredToken[0]<<":"<<s.restoredToken[1]<<std::dec<<"\",\"tokenSource\":\""
     <<(s.tokenIndex==-1?"restored":s.tokenIndex>=0?"live_checkpoint":"none")<<"\",\"tokenIndex\":"<<s.tokenIndex
     <<",\"tokenName\":\""<<s.tokenName<<"\",\"checkpoints\":"<<s.checkpoints
     <<",\"placed\":"<<(s.placed?"true":"false")<<",\"placeMatches\":"<<s.placeMatches<<",\"placedImages\":"<<s.placedImages
     <<",\"friendInventory\":{\"state\":\""<<s.friendState<<"\",\"revision\":"<<s.friendRevision<<",\"rows\":"<<s.friendRows
     <<",\"gating\":"<<s.friendGating<<",\"clips\":"<<s.friendClips<<",\"health\":"<<s.friendHealth<<",\"applied\":"<<s.friendApplied<<",\"refused\":"<<s.friendRefused<<"}}";return o.str();}
}
