// game/rejoin_inventory.h: the joining friend's own inventory as the image's rows and gating tools.
#include "game/rejoin_inventory.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>

using namespace aimp;
namespace ri=aimp::rejoin_inventory;
namespace {
// A catalog: definition "pointers" 0x1000+n whose key is 0xA000+n.
uint32_t Key(uint32_t def){return def>=0x1000&&def<0x1100?0xA000+(def-0x1000):0;}
uint32_t Def(uint32_t key){return key>=0xA000&&key<0xA100?0x1000+(key-0xA000):0;}
FullPlayerEquipmentState Friend(){
    FullPlayerEquipmentState s;s.revision=7;
    // Ammo (sorted keys, distinct weapon/kind): 9mm 12, shells 0.
    s.reserveCount=2;s.reserves[0]={0xA010,0xB001,0,12};s.reserves[1]={0xA011,0xB002,1,0};
    // Materials: scrap 20, gel 0.
    s.materialCount=2;s.materials[0]={0xA020,20};s.materials[1]={0xA021,0};
    // Held: flare 0, noisemaker 2.
    s.held.count=2;s.held.items[0]={0xA030,0};s.held.items[1]={0xA031,2};
    s.gatingToolMask=0x21;s.gatingToolLevel[0]=1;s.gatingToolLevel[5]=2;
    assert(FullPlayerEquipmentValid(s));return s;
}
}
int main(){
    unsigned cases=0;
    {   ++cases; // Build: every listed item, ammo less the host weapons' staged rounds, gating as is.
        ri::Plan p;std::map<uint32_t,uint32_t> staged{{0xA010,5}};
        assert(!ri::Build(Friend(),[&](uint32_t k){return staged.count(k)?staged[k]:0u;},p));
        assert(p.count==6&&p.revision==7&&p.gatingMask==0x21&&p.gatingLevel[5]==2);
        assert(p.wants[0].key==0xA010&&p.wants[0].count==7&&p.wants[1].count==0&&p.wants[2].count==20&&p.wants[5].count==2);
        staged[0xA010]=40;assert(!ri::Build(Friend(),[&](uint32_t k){return staged.count(k)?staged[k]:0u;},p)&&p.wants[0].count==0);
        FullPlayerEquipmentState bad;assert(!std::strcmp(ri::Build(bad,[](uint32_t){return 0u;},p),"friend_state_invalid"));
        // A held item that is also a material is refused (Valid only cross-checks materials vs reserves).
        auto dup=Friend();dup.held.items[1].key=0xA040;dup.held.items[0].key=0xA020;dup.held.items[0].count=0;
        assert(FullPlayerEquipmentValid(dup));assert(!std::strcmp(ri::Build(dup,[](uint32_t){return 0u;},p),"friend_state_duplicate_item"));
    }
    ri::Plan plan;assert(!ri::Build(Friend(),[](uint32_t){return 0u;},plan));
    {   ++cases; // Apply: managed rows take the friend's counts, the host's own of a managed item go, the friend's
        // missing ones take empty rows; weapons and mission items stay; all or nothing.
        ri::Row rows[ri::Rows]{};
        rows[0]={Def(0xA020),0,75,0,0};        // scrap 75 -> 20
        rows[1]={Def(0xA050),0x7777,1,0,0};    // a weapon row (unmanaged): kept
        rows[2]={Def(0xA030),0,4,0,1};         // flares 4 -> gone
        rows[3]={Def(0xA060),0,1,0,0};         // keycard (unmanaged): kept
        rows[4]={Def(0xA010),0,12,3,0};        // 9mm already 12: untouched
        unsigned changed=0;
        assert(!ri::Apply(rows,plan,Key,Def,changed));
        assert(changed==3);
        assert(rows[0].def==Def(0xA020)&&rows[0].count==20);
        assert(rows[1].def==Def(0xA050)&&rows[1].runtime==0x7777&&rows[1].count==1);
        assert(rows[3].def==Def(0xA060)&&rows[3].count==1&&rows[4].count==12&&rows[4].extra==3);
        // The flare row was emptied and the noisemaker took the first empty row (that one).
        assert(rows[2].def==Def(0xA031)&&rows[2].count==2&&!rows[2].runtime&&!rows[2].flags);
        for(unsigned i=5;i<ri::Rows;++i)assert(!rows[i].def&&!rows[i].count);
        // Idempotent.
        assert(!ri::Apply(rows,plan,Key,Def,changed)&&changed==0);
    }
    {   ++cases; // A managed row with a runtime object keeps it (count 0), never orphaned.
        ri::Row rows[ri::Rows]{};rows[0]={Def(0xA030),0x9999,3,0,1};unsigned changed=0;
        assert(!ri::Apply(rows,plan,Key,Def,changed)&&rows[0].def==Def(0xA030)&&rows[0].runtime==0x9999&&rows[0].count==0);
    }
    {   ++cases; // Refusals leave the rows unchanged.
        ri::Row rows[ri::Rows]{};unsigned changed=0;
        for(unsigned i=0;i<ri::Rows;++i)rows[i]={Def(0xA070+i),0,1,0,0}; // full of unmanaged items
        ri::Row before[ri::Rows];std::memcpy(before,rows,sizeof(rows));
        assert(!std::strcmp(ri::Apply(rows,plan,Key,Def,changed),"host_inventory_rows_full")&&!std::memcmp(before,rows,sizeof(rows)));
        ri::Row twice[ri::Rows]{};twice[0]={Def(0xA020),0,1,0,0};twice[1]={Def(0xA020),0,2,0,0};
        assert(!std::strcmp(ri::Apply(twice,plan,Key,Def,changed),"host_rows_repeat_an_item")&&twice[0].count==1);
        ri::Row empty[ri::Rows]{};
        assert(!std::strcmp(ri::Apply(empty,plan,Key,[](uint32_t){return 0u;},changed),"friend_item_not_in_host_catalog"));
        assert(!std::strcmp(ri::Apply(empty,plan,Key,[](uint32_t){return 0x1005u;},changed),"host_catalog_key_mismatch"));
        ri::Row unreadable[ri::Rows]{};unreadable[0]={0x55,0,1,0,0};
        assert(!std::strcmp(ri::Apply(unreadable,plan,Key,Def,changed),"host_row_unreadable"));
        ri::Plan none;assert(!std::strcmp(ri::Apply(empty,none,Key,Def,changed),"friend_plan_empty"));
    }
    {   ++cases; // Gating: level dword + has byte per tool; the other three bytes stay.
        uint8_t g[ri::GatingBytes];std::memset(g,0xCC,sizeof(g));
        for(unsigned t=0;t<ri::GatingTools;++t){std::memset(g+t*8,0,5);}
        g[5*8]=1;g[5*8+4]=1; // the host has tool 5 at level 1
        const unsigned changed=ri::ApplyGating(g,plan);
        assert(changed==2);
        assert(g[0]==1&&g[4]==1&&g[5*8]==2&&g[5*8+4]==1&&g[1*8]==0&&g[1*8+4]==0&&g[5]==0xCC&&g[7]==0xCC);
        assert(ri::ApplyGating(g,plan)==0);
    }
    {   ++cases; // From a save: the image's own tools stay, the friend's higher ones too; each weapon gets the friend's clip.
        uint8_t g[ri::GatingBytes]{};g[2*8]=1;g[2*8+4]=1;g[5*8]=3;g[5*8+4]=1;auto p=plan;ri::KeepHostTools(p,g);
        assert(p.gatingMask==0x25&&p.gatingLevel[0]==1&&p.gatingLevel[2]==1&&p.gatingLevel[5]==3);
        auto s=Friend();s.presentMask=0x1B;s.ammo[0]=3;s.ammoKind[0]=1;s.ammo[1]=5;s.ammoKind[1]=0;s.ammo[3]=2;s.ammoKind[3]=29;s.ammo[4]=50;s.ammoKind[4]=6;assert(FullPlayerEquipmentValid(s));
        ri::Weapon w[7]{};w[0]={true,4,6};w[1]={true,0,1};w[3]={true,30,2};w[5]={true,27,9};ri::Clips c;    // shotgun with other shells, revolver, baton of an unknown kind, no flamethrower; the bolt gun is the host's alone
        ri::Load(s,w,[](unsigned slot,uint32_t kind){return slot==0&&kind==1?0xA011u:0u;},c);
        assert(c.mask==0x0B&&c.rounds[0]==0&&c.rounds[1]==5&&c.rounds[3]==0&&c.moved==1&&c.lost==1);
        assert(s.reserves[1].count==3&&s.reserves[0].count==12);
    }
    std::printf("rejoin inventory: %u cases PASS (friend rows, staged ammo, kept weapons/mission items, gating, refusals)\n",cases);
    return 0;
}
