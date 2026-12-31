#pragma once
#include <cstdint>
namespace aimp { namespace npc_paired_descriptor {
// Wire identity of an Android paired-attack descriptor: selector vtable ECC390,
// count byte +800, table +818 (stride 0x74), forced choice +820, eligibility
// bit1 at +64+i*0x50. Only authored scalars enter the key: kind +8, victims +C,
// variant byte +10, directions BYTE +12 and weight +14. Constructor 2D5A70
// writes +12 as one byte; +13 is padding that the byte-wise copies (2D0BA0,
// 2D1870) carry over from the heap, so it differs between processes.
// Read8/Read32 return 0 for unreadable memory.
//
// The kinds (+8) that hold their victim and are shown on the friend's machine: 1 the grapple, 4 the trap: a Joe that lies on the floor
// (is_corpse_trap_on_start, body+424C; one each in eight levels) grabs who passes and does not look at it (ANDROID_CORPSE_TRAP.XML, 317D90 case 4).
// Both are the same actions EAE1B8 / EAE278 / EAE4B8 with the same strangle, struggle and break; the animations differ (270E50, 27570D, 26E45D).
// Until 0.10.19 only kind 1 was sent: the friend lost 101 health a second and saw nothing (TECH_HUB).
// 2 the finishing move, against a player with less than 80 health: the same actions once more, the victim lies in its last pose until the game loads. Of the
// host's player only: the friend gets a grapple instead (npc_copy_kill.h). Until 0.10.31 the friend saw the host stand there and then lie ([npc] show_finishing_move).
constexpr bool Finishes(uint32_t kind){return kind==2;}
constexpr bool Holds(uint32_t kind){return kind==1||kind==4||Finishes(kind);}
// Friend: when the finishing move shown here is taken away. Nobody breaks out of it, so the ordinary end of a grab would be wrong: the host's Joe leaves its victim
// lying, and so it lies here until the host's own view has moved on (away: its body is hidden here). Not down: the host was let go after all.
constexpr uint32_t kFinishedFreeMs=500,kFinishedMostMs=4000,kFinishedForceMs=500;
constexpr bool FinishOver(bool away,bool down,bool ended,uint32_t sinceEndMs){
    return away||(ended&&(sinceEndMs>=kFinishedMostMs||(!down&&sinceEndMs>=kFinishedFreeMs)));}
// The species with this table: the Android and the heavy one. 2DC310, 317D90, 270E50 treat both alike.
constexpr bool Android(uint32_t species){return species==2||species==7;}
// The Alien's table (selector ECC330, +1C0 -> entries +4, count +8, 84h each, +4 its index). Its attack chooses the variant (+4C of the action) ANEW when it takes
// hold and once more later (262670 from 2638D0 and 263900: by the room behind the victim; the knock-back, kind 0, if the victim holds fire). It is the same
// grab of the same victim: which entry it holds says nothing about that. Until 0.10.19 the host lost its own grab there, never let go of its downed player and
// never told the friend that the grab was over (the friend's copy stayed held for 60 s, and the session ended).
// The index of `entry` in that table; -1: none of it.
template<class Read32>
int AlienEntry(uintptr_t base,uintptr_t selector,uintptr_t entry,Read32 word){
    if(!selector||!entry||word(selector)!=base+0xECC330)return -1;
    const uint32_t table=word(selector+0x1C0),entries=table?word(table+4):0,count=table?word(table+8):0;
    if(!entries||!count||count>25||entry<entries||(entry-entries)%0x84||(entry-entries)/0x84>=count)return -1;
    const int index=int((entry-entries)/0x84);return word(entry+4)==uint32_t(index)?index:-1;
}
template<class Read8,class Read32>
uint64_t AndroidKey(uintptr_t base,uintptr_t selector,unsigned index,uintptr_t& descriptor,bool requireEligible,Read8 byte,Read32 word){
    descriptor=0;
    if(!selector)return 0;
    const uint32_t count=byte(selector+0x800),table=word(selector+0x818),context=word(selector+4);
    if(word(selector)!=base+0xECC390||!context||!table||!count||count>25||index>=count)return 0;
    descriptor=table+index*0x74;
    const uint32_t kind=word(descriptor+8),victims=word(descriptor+12),variant=byte(descriptor+0x10);
    const uint32_t directions=byte(descriptor+0x12),weight=word(descriptor+0x14);
    if(!Holds(kind)||!(victims&1)||!directions||!weight)return 0;
    if(requireEligible&&(word(selector+0x820)!=0xffffffffu||!(byte(selector+0x64+index*0x50)&2)||!(directions&15)))return 0;
    uint64_t hash=14695981039346656037ULL;
    auto add=[&](uint32_t v){for(unsigned j=0;j<4;++j){hash^=uint8_t(v>>(j*8));hash*=1099511628211ULL;}};
    add(1);add(index);add(kind);add(victims);add(variant);add(directions);add(weight);
    return hash;
}
}}
