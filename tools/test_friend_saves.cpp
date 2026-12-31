// game/friend_saves.h: the friend's things of a save, whose they are, when they come back, and the text they are kept in.
#include "game/friend_saves.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace aimp;
namespace fs=aimp::friend_saves;
namespace {
FullPlayerEquipmentState Bag(uint32_t flares,uint32_t rounds){
    FullPlayerEquipmentState s;s.revision=40;s.capturedMs=5;s.afterTransitionRevision=9;s.presentMask=0x06;s.selected=9;s.enabled=1;s.ammo[1]=4;s.ammoKind[1]=1;
    s.reserveCount=2;s.reserves[0]={10,100,0,rounds};s.reserves[1]={11,100,1,0};
    s.materialCount=1;s.materials[0]={20,7};
    s.held.count=2;s.held.items[0].key=30;s.held.items[0].count=flares;s.held.items[1].key=31;s.held.items[1].count=1;s.held.itemKey=31;
    s.gatingToolMask=1;s.gatingToolLevel[0]=2;assert(FullPlayerEquipmentValid(s));return s;}
std::vector<uint8_t> Image(uint32_t used,uint8_t fill){
    std::vector<uint8_t> v(0x200000);std::memcpy(v.data(),"IAAC",4);const uint32_t at=fs::BodyAt;std::memcpy(v.data()+0x18,&at,4);std::memcpy(v.data()+0x1C,&used,4);
    for(uint32_t i=0;i<used;++i)v[at+i]=uint8_t(i*31+fill);return v;}
}
int main(){
    unsigned cases=0;
    fs::Key a,b;
    {   ++cases; // A save is its body: the header (time, slot, hash) and what lies behind it say nothing, one byte of the body does.
        auto v=Image(5003,1);a=fs::KeyOf(v.data(),v.size());assert(a&&a.used==5003);
        v[8]=77;v[0x290]=1;v[fs::BodyAt+5003]=9;v[0x100000]=3;assert(fs::KeyOf(v.data(),v.size())==a&&fs::KeyOf(v.data(),0x100000)==a);
        v[fs::BodyAt+5002]^=1;b=fs::KeyOf(v.data(),v.size());assert(b&&!(b==a));
        v[0]='X';assert(!fs::KeyOf(v.data(),v.size()));
        v=Image(5003,1);assert(!fs::KeyOf(v.data(),fs::BodyAt+100)&&!fs::KeyOf(nullptr,0));
        const uint32_t much=0xFFFFFFF0u;std::memcpy(v.data()+0x1C,&much,4);assert(!fs::KeyOf(v.data(),v.size()));
    }
    {   ++cases; // The text and back; what is in the hand is not kept; anything half is nothing.
        fs::Entry e;e.key=a;auto& f=e.Put(76561190000000001ULL);f.bag=fs::Kept(Bag(3,12));f.health=640;f.maximum=1000;e.Put(76561190000000002ULL).bag=fs::Kept(Bag(0,0));
        const auto text=fs::Write(e);fs::Entry back;assert(fs::Read(text,back)&&back.key==a&&back.count==2);
        const auto* g=back.Find(76561190000000001ULL);assert(g&&g->health==640&&g->maximum==1000&&g->bag.ammo[1]==4&&g->bag.ammoKind[1]==1&&g->bag.presentMask==6);
        assert(g->bag.reserves[0].count==12&&g->bag.materials[0].count==7&&g->bag.held.count==2&&g->bag.held.items[0].count==3&&!g->bag.held.itemKey&&g->bag.selected==10&&!g->bag.enabled);
        assert(g->bag.gatingToolMask==1&&g->bag.gatingToolLevel[0]==2&&!back.Find(76561190000000002ULL)->maximum&&!back.Find(5));
        for(size_t n=0;n+5<text.size();++n)assert(!fs::Read(text.substr(0,n),back)&&!back.count);
        assert(!fs::Read("",back)&&!fs::Read("aimp friend items 2\n",back));
        auto newer=text;newer.insert(newer.find("friend 76561190000000002"),"mood 7 7\n");assert(fs::Read(newer,back)&&back.count==2);
        auto wrong=text;wrong.replace(wrong.find("item 30 3"),9,"item 30 99");assert(!fs::Read(wrong,back));
    }
    {   ++cases; // The drain: saved with 3 flares, one left at the death; the load gives 3 back, twice in a row.
        fs::Timeline t;fs::Entry out;fs::Friend f;
        t.Note(7,Bag(3,12),1,100);assert(!t.Health(7,640,1000,1,101,out));
        assert(t.Save(a,out)&&out.count==1&&out.key==a&&out.Find(7)->health==640);
        const fs::Entry kept=out;uint32_t gen=1;
        for(int round=0;round<2;++round){
            t.Note(7,Bag(1,2),gen,200);t.Health(7,90,1000,gen,200,out);assert(t.For(7,f)==fs::Source::Newest&&f.bag.held.items[0].count==1);
            t.Load(a,&kept,gen,300);
            t.Note(7,Bag(0,0),gen,310);t.Health(7,10,1000,gen,310,out);              // the last words of the world that ends
            assert(t.For(7,f)==fs::Source::Save&&f.bag.held.items[0].count==3&&f.bag.reserves[0].count==12&&f.health==640);
            ++gen;assert(t.For(7,f)==fs::Source::Save);
            t.Note(7,Bag(3,12),gen,400);assert(t.For(7,f)==fs::Source::Newest);      // it plays again: a crash or a level change takes the newest
        }
        assert(t.For(8,f)==fs::Source::None);                                       // a stranger
    }
    {   ++cases; // A save that knows nothing of the friend: the host's things, and what it had when it came in is kept with that save.
        fs::Timeline t;fs::Entry out;fs::Friend f;
        t.Load(b,nullptr,0,10);assert(t.For(7,f)==fs::Source::None);
        t.Note(7,Bag(2,5),1,1000);assert(!t.Health(7,800,1000,1,1500,out));t.Note(7,Bag(2,6),1,2000);
        assert(t.Health(7,800,1000,1,1000+fs::JoinSettleMs,out)&&out.key==b&&out.Find(7)->bag.reserves[0].count==6&&out.Find(7)->health==800);
        assert(!t.Health(7,500,1000,1,9000,out));                                   // once
        t.Load(b,&out,1,9500);assert(t.For(7,f)==fs::Source::Save&&f.health==800);
        // Saved before that: the save has its own entry, and the older one none.
        t.Load(b,nullptr,2,9600);t.Note(7,Bag(1,1),3,9700);assert(t.Save(a,out)&&!t.Health(7,500,1000,3,20000,out));
        // The host plays alone after a load and saves: the friend's things of the last time go along.
        t.Load(a,&out,3,30000);t.Open(4,30001);fs::Entry alone;assert(t.Save(b,alone)&&alone.Find(7)&&alone.key==b);
    }
    {   ++cases; // A load that never comes about does not silence the friend for good; nobody known: nothing to write; no save known: nothing kept.
        fs::Timeline t;fs::Entry out;fs::Friend f;t.Load(a,nullptr,5,100);assert(!t.Save(b,out));
        t.Load(a,nullptr,5,100);t.Note(7,Bag(1,1),5,200);assert(t.For(7,f)==fs::Source::None);
        t.Note(7,Bag(1,1),5,101+fs::LoadGuardMs);assert(t.For(7,f)==fs::Source::Newest);
        fs::Timeline u;u.Note(7,Bag(1,1),1,1);assert(!u.Health(7,100,1000,1,60000,out));
        // Five friends: the first one goes.
        for(uint64_t p=1;p<=5;++p)u.Note(p+10,Bag(1,1),1,1);assert(u.here.count==fs::MostFriends&&u.For(15,f)==fs::Source::Newest&&u.For(11,f)==fs::Source::None);
    }
    {   ++cases; assert(fs::HealthOf(640,1000,1000)==640&&fs::HealthOf(640,1000,500)==320&&fs::HealthOf(0,1000,1000)==500&&fs::HealthOf(1,1000,100)==1&&!fs::HealthOf(5,0,1000)&&!fs::HealthOf(5,10,0));}
    std::printf("friend_saves: %u cases passed\n",cases);
}
