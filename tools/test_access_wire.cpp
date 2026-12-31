// Host-owned door access wire and policy (src/net/access_wire.h, src/game/access_catalog.h).
#include "net/access_wire.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
int main(){
    using namespace access_wire;
    // Catalog: four switches per Door_Package door, derived from its Door leaf path.
    unsigned packages=0,resolvable=0;
    for(unsigned d=0;d<door_catalog::Count();++d){if(access_catalog::PackageDoor(d))++packages;
        for(unsigned k=0;k<access_catalog::KindsPerDoor;++k){entity_path::Path p;const bool ok=access_catalog::Path(d*4+k,p);
            assert(ok==access_catalog::PackageDoor(d));if(!ok)continue;++resolvable;
            const auto& door=door_catalog::Paths()[d];
            for(unsigned i=0;i+1<door.count;++i)assert(p.ids[i]==door.ids[i]);     // same package instance
            assert(p.ids[p.count-1]==(k==0?access_catalog::PackageLock:k==1?access_catalog::PackagePower:access_catalog::MechanismLock));
            assert(p.count==door.count+(k>=2?1u:0u));}}
    assert(packages==49&&resolvable==196);
    // Requestable doors: never a lift door; the requestable writes.
    for(unsigned d=0;d<door_catalog::Count();++d)assert(access_catalog::Requestable(d)==(access_catalog::KindOfDoor(d)!=access_catalog::DoorKind::Lift&&
        access_catalog::KindOfDoor(d)!=access_catalog::DoorKind::Other));
    assert(access_catalog::KindOfDoor(4)==access_catalog::DoorKind::LowVent&&access_catalog::KindOfDoor(2)==access_catalog::DoorKind::FloorVent);
    assert(access_catalog::RequestableWrite(13*4+2,false)&&!access_catalog::RequestableWrite(13*4+2,true));
    assert(access_catalog::RequestableWrite(13*4+1,true)&&!access_catalog::RequestableWrite(13*4+1,false));
    assert(!access_catalog::RequestableWrite(13*4+0,false)&&!access_catalog::RequestableWrite(13*4+0,true));
    // Party: union only grows, Missing is what a side lacks.
    Party host,client;host.AddKeycard(1234);host.AddKeycard(100001);host.toolsHas=1<<5;host.levels[5]=1;
    client.AddKeycard(4242);client.AddKeycard(1234);client.toolsHas=1<<4;client.levels[4]=2;client.levels[5]=0;
    assert(!host.AddKeycard(1234)&&!host.AddKeycard(0));
    auto u=host;assert(Merge(u,client)&&!Merge(u,client)&&!Merge(u,host));
    assert(u.keycards==3&&u.HasKeycard(4242)&&u.toolsHas==((1<<4)|(1<<5))&&u.levels[4]==2&&u.levels[5]==1);
    const auto m=Missing(client,u);assert(m.keycards==1&&m.uids[0]==100001&&m.toolsHas==(1<<5)&&m.levels[5]==1&&!m.levels[4]);
    assert(Empty(Missing(u,client))&&Empty(Missing(u,host)));
    {   // Gear: gaining is shared; what the story takes from one is not handed back by the other.
        Gear a,b;a.weapons=b.weapons=2;a.recipes[6]=b.recipes[6]=1;GearParty p;
        assert(p.Observe(0,a)&&!p.Observe(1,b)&&p.gear==a);
        b.weapons|=64;assert(p.Observe(1,b)&&p.gear.weapons==66);             // the friend finds the motion tracker
        GearGrants ga,gb;assert(ga.Missing(a,p.gear).weapons==64&&gb.Missing(b,p.gear).Empty());
        a.weapons|=64;assert(!p.Observe(0,a)&&ga.Missing(a,p.gear).Empty());  // the host got it
        b.weapons|=8;assert(p.Observe(1,b));assert(ga.Missing(a,p.gear).weapons==8);a.weapons|=8;p.Observe(0,a);ga.Missing(a,p.gear);
        a.weapons&=~8;                                                        // the host's story takes it
        assert(ga.Missing(a,p.gear).Empty());                                 // not granted back while the party still lists it
        assert(p.Observe(0,a)&&!(p.gear.weapons&8)&&!p.Observe(1,b)&&!(p.gear.weapons&8));// the friend's is no new gain
        assert(ga.Missing(a,p.gear).Empty()&&gb.Missing(b,p.gear).Empty());
        b.weapons&=~8;p.Observe(1,b);b.weapons|=8;assert(p.Observe(1,b)&&ga.Missing(a,p.gear).weapons==8); // found again
        b.recipes[0]=3;assert(p.Observe(1,b)&&ga.Missing(a,p.gear).recipes[0]==3&&!ga.Missing(a,p.gear).recipes[6]);
        a.recipes[0]=1;assert(ga.Missing(a,p.gear).recipes[0]==3&&!p.Observe(0,a)&&p.gear.recipes[0]==3);
        Gear bad;bad.weapons=128;assert(!bad.Valid()&&!p.Observe(0,bad));bad={};bad.recipes[2]=4;assert(!bad.Valid());
        assert(!p.Observe(2,a));
    }
    // State codec.
    State s;s.load={11,22,3};s.sequence=9;SetBit(s.known,0,true);SetBit(s.known,383,true);SetBit(s.values,383,true);s.party=u;s.gear.weapons=70;s.gear.recipes[4]=2;s.requestId=5;s.outcome=Outcome::Applied;
    uint8_t bytes[StateBytes+1]{};assert(Encode(s,bytes,sizeof(bytes))==StateBytes);
    State d;assert(Decode(bytes,StateBytes,d)&&d.load==s.load&&d.sequence==9&&d.known==s.known&&d.values==s.values&&d.party==u&&d.gear==s.gear&&d.requestId==5&&d.outcome==Outcome::Applied);
    assert(!Decode(bytes,StateBytes-1,d)&&!Decode(bytes,StateBytes+1,d));
    {auto b2=bytes[8+20+4+BitmapBytes];bytes[8+20+4+BitmapBytes]|=2;assert(!Decode(bytes,StateBytes,d));bytes[8+20+4+BitmapBytes]=b2;} // a value where not known
    {State z=s;z.load={};assert(!Encode(z,bytes,sizeof(bytes)));}
    // Client codec.
    Client c;c.load={11,22,3};c.sequence=4;c.party=client;c.gear.weapons=64;c.requestId=7;c.index=54;c.value=0;c.ageMs=120;
    uint8_t cb[ClientBytes]{};assert(Encode(c,cb,sizeof(cb))==ClientBytes);
    Client e;assert(Decode(cb,ClientBytes,e)&&e.requestId==7&&e.index==54&&e.value==0&&e.ageMs==120&&e.party==client&&e.gear==c.gear);
    c.index=Bits;assert(!Encode(c,cb,sizeof(cb)));c.index=54;c.value=2;assert(!Encode(c,cb,sizeof(cb)));
    cb[0]^=1;assert(!Decode(cb,ClientBytes,e));
    // Host decision.
    {   // The own script's echo of a change the host sent is never asked for; a player's own unlock is (the host still says locked).
        Bitmap known{},values{};SetBit(known,54,true);SetBit(known,55,true);SetBit(values,55,true);
        assert(Echo(true,known,values,54,false)&&!Echo(true,known,values,54,true)&&!Echo(true,known,values,55,false)&&Echo(true,known,values,55,true));
        assert(!Echo(false,known,values,54,false)&&!Echo(true,known,values,56,false));}      // not following yet; a switch the host cannot read
    assert(Decide(54,false,true,true,2.0f)==Outcome::Applied);
    assert(Decide(54,false,true,true,6.0f)==Outcome::OutOfReach&&Decide(54,false,true,true,-1)==Outcome::OutOfReach);
    assert(Decide(54,false,true,false,1.0f)==Outcome::AlreadyThere&&Decide(54,false,false,true,1.0f)==Outcome::Unresolved);
    assert(Decide(52,false,true,true,1.0f)==Outcome::NotRequestable&&Decide(53,true,true,false,40.0f)==Outcome::Applied);
    std::puts("access wire: catalog paths, party union, state/client codecs, host decisions PASS");
}
