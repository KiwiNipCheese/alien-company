#pragma once
// A rejoining friend keeps its own inventory ([net] rejoin_inventory, host).
//
// The fresh image a host serves (game/fresh_checkpoint.h) is its own world, so its player record is the
// HOST's player: a friend who died or crashed and joins again took the host's items and lost its own
//. The host already holds the friend's newest complete inventory: every equipment
// state the client's source publishes (FullPlayerEquipmentState, player_wire Equipment) that the host
// accepted for its copy. RejoinInventoryNote keeps the newest one per peer across the copy's retirement
// (SuspendPeer, a client process restart); RejoinInventoryFor hands it to the next fresh image for that peer.
//
// What the serializer writes (AI.exe retail, preferred base 00400000):
//   1A3F80 (the player-state save entity, vtable E54544) -> 38DF40(inventory = [[12F0C88]+0x44]):
//     34 rows at inventory+0x68, stride 0x14: {+0 item definition, +4 runtime (weapons), +8 count, +C, +10 byte};
//     a row whose definition is null or whose vt+0x34 says so (class-1 weapon rows, AA70F0) is written empty;
//     otherwise key = definition+0x14, count, +C, byte +10. Then 0x14 dwords +0x310, the 8 gating tools
//     +0x374 (level dword, has byte +0x378, 8 bytes each), 0x1E pairs +0x3B4, arrays, the held item +0x3BC8,
//     the objectives +0x2DB4 (0xD94), the weapon loadout +0x3BF8 (0x124 bytes).
//   3C2DC0 (the restore, from 1A44C0): clears the 34 rows, then per row finds the key in the catalog
//     [[12F0C88]+0x40] (+4 node list: node+0 item, +8 next; item+0x14 key) and restores count/+C/+10;
//     +0x310/+0x374/+0x3B4 raw.
// So the image's inventory is exactly these rows and gating bytes, read while 530A50 runs. The host puts the
// friend's rows and gating there for the one serializer call (under the CATHODE section, as the hidden
// host's concealment, fresh_checkpoint.cpp) and puts its own bytes back at once. 530A50 writes nothing into
// the inventory (emulated: 0 writes), the image verifies (533C10/533A10) and carries the friend's keys and
// counts, a removed item's row is gone.
//
// Not carried (stay the host's, documented in TWIN-SCENARIOS "Rejoin"; after a load of a save clips and health are the friend's, Load below): weapons (the player's weapon graphs
// are temporary entities of the world, class-1 rows are written empty), their clip and staged rounds, the
// held (drawn) item, mission items (keycard, motion tracker, radio scanner, ...), health.
#include "game/full_player_equipment.h"
#include <cstdint>
#include <string>

namespace aimp::rejoin_inventory {
constexpr unsigned Rows=34,RowStride=0x14,RowsOffset=0x68,RowsBytes=Rows*RowStride;
constexpr unsigned GatingOffset=0x374,GatingTools=8,GatingStride=8,GatingBytes=GatingTools*GatingStride;
constexpr unsigned MaxWants=FullPlayerEquipmentReserveKinds+FullPlayerEquipmentMaterialKinds+FullPlayerHeldKinds;
// One inventory row as 38DF40/3C2DC0 see it (+10: only its low byte is saved).
struct Row {uint32_t def=0,runtime=0,count=0,extra=0,flags=0;};
// A managed item (ammo, crafting material, held item) and the friend's count of it; 0 = none.
struct Want {uint32_t key=0,count=0;};
struct Plan {
    Want wants[MaxWants]{};unsigned count=0;
    uint8_t gatingMask=0;uint32_t gatingLevel[GatingTools]{};
    uint32_t revision=0;
};
// The friend's equipment state as image rows. Ammo counts include the rounds the friend's weapons had staged
// (full_player_equipment.cpp StagedRounds); the image's weapons are the host's, so `staged(itemKey)` (the
// rounds the HOST's weapons stage for that ammo) is taken off: the row plus the host weapon's staged rounds
// the friend loads equal the friend's total. Every catalog ammo, material and held item is listed (counts
// may be 0: the host's own row of it goes). nullptr = planned, else the refusal.
template<class Staged> const char* Build(const FullPlayerEquipmentState& s,Staged staged,Plan& out){
    out=Plan{};
    if(!FullPlayerEquipmentValid(s))return "friend_state_invalid";
    auto add=[&](uint32_t key,uint32_t count)->bool{
        if(!key||out.count>=MaxWants)return false;
        for(unsigned i=0;i<out.count;++i)if(out.wants[i].key==key)return false;
        out.wants[out.count++]={key,count};return true;};
    for(unsigned i=0;i<s.reserveCount;++i){const auto& r=s.reserves[i];const uint32_t hold=staged(r.itemKey);
        if(!add(r.itemKey,r.count>hold?r.count-hold:0))return "friend_state_duplicate_item";}
    for(unsigned i=0;i<s.materialCount;++i)if(!add(s.materials[i].itemKey,s.materials[i].count))return "friend_state_duplicate_item";
    for(unsigned i=0;i<s.held.count;++i)if(!add(s.held.items[i].key,s.held.items[i].count))return "friend_state_duplicate_item";
    if(!out.count)return "friend_state_empty";
    out.gatingMask=s.gatingToolMask;
    for(unsigned t=0;t<GatingTools;++t)out.gatingLevel[t]=s.gatingToolLevel[t];
    out.revision=s.revision;return nullptr;
}
// Rewrites `rows` to the plan, all or nothing. keyOf(def) is the definition's key (+0x14; 0 = unreadable),
// defOf(key) the host catalog's definition of a key (0 = none). A managed item keeps its row (count set) or
// loses it (count 0, no runtime); a managed item the host lacks takes the first empty row. Every other row
// (weapons, mission items) stays as it is. `changed` counts the rows written.
template<class KeyOf,class DefOf> const char* Apply(Row (&rows)[Rows],const Plan& plan,KeyOf keyOf,DefOf defOf,unsigned& changed){
    changed=0;if(!plan.count||plan.count>MaxWants)return "friend_plan_empty";
    Row next[Rows];for(unsigned i=0;i<Rows;++i)next[i]=rows[i];
    bool placed[MaxWants]{};
    for(unsigned i=0;i<Rows;++i){auto& r=next[i];if(!r.def)continue;
        const uint32_t key=keyOf(r.def);if(!key)return "host_row_unreadable";
        int want=-1;for(unsigned w=0;w<plan.count;++w)if(plan.wants[w].key==key){want=int(w);break;}
        if(want<0)continue;
        if(placed[want])return "host_rows_repeat_an_item";
        placed[want]=true;const uint32_t count=plan.wants[want].count;
        if(count==r.count)continue;
        if(!count&&!r.runtime)r=Row{};else r.count=count;
        ++changed;
    }
    for(unsigned w=0;w<plan.count;++w){
        if(placed[w]||!plan.wants[w].count)continue;
        const uint32_t def=defOf(plan.wants[w].key);if(!def)return "friend_item_not_in_host_catalog";
        if(keyOf(def)!=plan.wants[w].key)return "host_catalog_key_mismatch";
        unsigned i=0;while(i<Rows&&next[i].def)++i;
        if(i==Rows)return "host_inventory_rows_full";
        next[i]=Row{def,0,plan.wants[w].count,0,0};++changed;
    }
    for(unsigned i=0;i<Rows;++i)rows[i]=next[i];
    return nullptr;
}
// The 8 gating tools as the save writes them (+0x374 + 8*t: level dword, has byte at +4; the other
// three bytes stay). Bytes are the GatingBytes block at inventory+GatingOffset.
// From a save (game/friend_saves.h) the tools of the one progression are the image's: none is lost by it, whatever the friend's state of
// then said.
inline void KeepHostTools(Plan& plan,const uint8_t (&bytes)[GatingBytes]){
    for(unsigned t=0;t<GatingTools;++t){const uint8_t* at=bytes+t*GatingStride;
        uint32_t level=0;for(unsigned b=0;b<4;++b)level|=uint32_t(at[b])<<(8*b);
        if(at[4])plan.gatingMask|=uint8_t(1u<<t);
        if(level>plan.gatingLevel[t])plan.gatingLevel[t]=level;}
}
// The rounds in the weapons, from a save. The image's weapons are the host's (124160 writes a weapon's clip +E0 and its staged rounds +DC),
// and until 0.10.32 the friend came back with the host's clips: rounds given or taken. Now each weapon has the friend's own clip. One that
// holds another kind of ammunition here than in the friend's hands is empty and its rounds go to the friend's reserve of their kind; one
// the friend did not have yet stays as it is. What was staged is part of the reserve (FullPlayerEquipmentState) and of nothing else.
struct Weapon {bool has=false;uint32_t kind=0,clip=0;};
struct Clips {uint8_t mask=0;uint32_t rounds[7]{};unsigned moved=0,lost=0;};
template<class AmmoKey> void Load(FullPlayerEquipmentState& s,const Weapon (&weapons)[7],AmmoKey ammoKey,Clips& out){
    out=Clips{};
    for(unsigned slot=0;slot<7;++slot){
        if(!FullPlayerEquipmentUsesAmmo(slot)||!(s.presentMask&(1u<<slot))||!weapons[slot].has)continue;
        out.mask|=uint8_t(1u<<slot);const uint32_t loaded=s.ammo[slot];
        if(weapons[slot].kind==s.ammoKind[slot]){out.rounds[slot]=loaded;continue;}
        if(!loaded)continue;
        const uint32_t key=ammoKey(slot,s.ammoKind[slot]);bool found=false;
        for(unsigned i=0;key&&i<s.reserveCount;++i)if(s.reserves[i].itemKey==key){s.reserves[i].count+=loaded;found=true;break;}
        ++(found?out.moved:out.lost);
    }
}
inline unsigned ApplyGating(uint8_t (&bytes)[GatingBytes],const Plan& plan){
    unsigned changed=0;
    for(unsigned t=0;t<GatingTools;++t){uint8_t* at=bytes+t*GatingStride;
        uint32_t level=0;for(unsigned b=0;b<4;++b)level|=uint32_t(at[b])<<(8*b);
        const uint8_t has=(plan.gatingMask>>t)&1;
        if(level==plan.gatingLevel[t]&&at[4]==has)continue;
        for(unsigned b=0;b<4;++b)at[b]=uint8_t(plan.gatingLevel[t]>>(8*b));
        at[4]=has;++changed;
    }
    return changed;
}
}

namespace aimp {
// Host: the client's accepted equipment state (player_channel.cpp after FullPlayerEquipmentSubmit). The
// newest per peer is kept until another peer's replaces it; never cleared by a copy's retirement.
void RejoinInventoryNote(uint64_t peer,const FullPlayerEquipmentState& state);
// Host: the newest state kept for `peer` (false: none).
bool RejoinInventoryFor(uint64_t peer,FullPlayerEquipmentState& out);
// Status (loadSync.rejoin.inventory): the kept peer/revision/age.
std::string RejoinInventoryJson();
}
