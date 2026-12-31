#include "net/load_wire.h"
#include <cassert>
#include <cstdio>
#include <limits>
#include <vector>
using namespace aimp::load_wire;
int main(){
    Message m;m.clientNonce=5;
    m.identity.executable[0]=1;m.identity.module[0]=2;m.identity.archive[0]=3;m.identity.checkpoint[0]=4;
    uint8_t bytes[Bytes];assert(Encode(m,bytes,sizeof(bytes)));Message copy;
    assert(Decode(bytes,sizeof(bytes),copy)&&copy.clientNonce==5&&copy.identity==m.identity&&!copy.lootSeed);
    for(unsigned i=0;i<Bytes;++i)assert(!Decode(bytes,i,copy));
    // Byte 7 stays reserved; 36..39 carry cycle flags, never in Hello, only known bits.
    for(unsigned reserved:{7u,36u,39u}){bytes[reserved]=1;assert(!Decode(bytes,sizeof(bytes),copy));bytes[reserved]=0;}
    // Hello carries no loot seed (bytes 32..35).
    for(unsigned seedByte:{32u,35u}){bytes[seedByte]=1;assert(!Decode(bytes,sizeof(bytes),copy));bytes[seedByte]=0;}
    Message seeded=m;seeded.lootSeed=7;assert(!Encode(seeded,bytes,sizeof(bytes)));
    m.kind=Kind::Commit;assert(!Encode(m,bytes,sizeof(bytes)));m.hostNonce=6;m.sequence=1;
    // Every barrier message after Hello but Abort carries the host's nonzero seed.
    assert(!Encode(m,bytes,sizeof(bytes)));m.lootSeed=0xA1B2C3D4u;
    assert(Encode(m,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.lootSeed==0xA1B2C3D4u&&Get(bytes+32,4)==0xA1B2C3D4u);
    for(auto kind:{Kind::Prepare,Kind::Ready,Kind::Loaded,Kind::Resume,Kind::Active}){
        Message other=m;other.kind=kind;assert(Encode(other,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.lootSeed==m.lootSeed);
        other.lootSeed=0;assert(!Encode(other,bytes,sizeof(bytes)));}
    {Message stays=m;stays.kind=Kind::Prepare;stays.flags=HostStays;
        assert(Encode(stays,bytes,sizeof(bytes))&&Get(bytes+36,4)==HostStays&&Decode(bytes,sizeof(bytes),copy)&&copy.flags==HostStays);
        bytes[36]=2;assert(!Decode(bytes,sizeof(bytes),copy));bytes[36]=1;bytes[39]=1;assert(!Decode(bytes,sizeof(bytes),copy));
        stays.flags=8;assert(!Encode(stays,bytes,sizeof(bytes)));
        // Spread ([net] arrival_spread): host barrier frames of a barrier where both load, never with HostStays.
        stays.flags=HostStays|Spread;assert(!Encode(stays,bytes,sizeof(bytes)));
        stays.flags=Spread;assert(Encode(stays,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.flags==Spread);
        Message ready=stays;ready.kind=Kind::Ready;assert(!Encode(ready,bytes,sizeof(bytes)));}
    {   // JoinArrival: a host-stays host frame (Prepare/Commit/Resume) with the joining client's point,
        // 16 bytes after the identity; the length always matches the flag.
        uint8_t wide[MaxBytes]{};Message join=m;join.kind=Kind::Commit;join.flags=HostStays|JoinArrival;
        join.arrival[0]=4.5f;join.arrival[1]=13.75f;join.arrival[2]=-21.25f;
        assert(Size(join)==ArrivalBytes&&ArrivalBytes==Bytes+16&&!Encode(join,bytes,sizeof(bytes)));
        assert(Encode(join,wide,sizeof(wide))&&Decode(wide,ArrivalBytes,copy)&&copy.flags==join.flags&&
               copy.arrival[0]==4.5f&&copy.arrival[1]==13.75f&&copy.arrival[2]==-21.25f&&Get(wide+36,4)==3);
        assert(!Decode(wide,Bytes,copy)&&!Decode(wide,ArrivalBytes-1,copy));
        wide[Bytes+12]=1;assert(!Decode(wide,ArrivalBytes,copy));wide[Bytes+12]=0;  // padding
        wide[36]=1;assert(!Decode(wide,ArrivalBytes,copy));wide[36]=3;               // no flag, long frame
        for(auto kind:{Kind::Prepare,Kind::Resume}){Message k=join;k.kind=kind;assert(Encode(k,wide,sizeof(wide))&&Decode(wide,ArrivalBytes,copy));}
        for(auto kind:{Kind::Ready,Kind::Loaded,Kind::Active,Kind::Abort,Kind::Conclude}){Message k=join;k.kind=kind;assert(!Encode(k,wide,sizeof(wide)));}
        {Message k=join;k.flags=JoinArrival;assert(!Encode(k,wide,sizeof(wide)));}           // only with HostStays
        {Message k=join;k.arrival[1]=std::numeric_limits<float>::quiet_NaN();assert(!Encode(k,wide,sizeof(wide)));}
        {Message k=join;k.arrival[0]=1e6f;assert(!Encode(k,wide,sizeof(wide)));}
        {Message k=join;assert(Encode(k,wide,sizeof(wide)));const float nan=std::numeric_limits<float>::quiet_NaN();
            std::memcpy(wide+Bytes+4,&nan,4);assert(!Decode(wide,ArrivalBytes,copy));}
    }
    Message abort=m;abort.kind=Kind::Abort;abort.lootSeed=0;
    assert(Encode(abort,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.kind==Kind::Abort&&!copy.lootSeed);
    assert(Encode(m,bytes,sizeof(bytes)));bytes[6]=255;assert(!Decode(bytes,sizeof(bytes),copy));
    // Only a client's Hello may say "no supported local checkpoint" (zero digest).
    Message hello;hello.clientNonce=5;hello.identity=m.identity;hello.identity.checkpoint={};
    assert(!HasCheckpoint(hello.identity)&&HasCheckpoint(m.identity)&&SameBuild(hello.identity,m.identity));
    assert(Encode(hello,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.identity==hello.identity);
    for(auto kind:{Kind::Prepare,Kind::Ready,Kind::Commit,Kind::Loaded,Kind::Resume,Kind::Active,Kind::Abort,Kind::Conclude}){
        Message other=hello;other.kind=kind;other.hostNonce=6;other.sequence=1;other.lootSeed=9;assert(!Encode(other,bytes,sizeof(bytes)));}
    // Conclude (a deliberate end at a level exit) is an ordinary epoch frame;
    // like Abort it carries whatever loot seed its sender had adopted, also none.
    // The next kind number is still refused.
    {Message conclude=m;conclude.kind=Kind::Conclude;
        assert(Encode(conclude,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.kind==Kind::Conclude&&copy.lootSeed==m.lootSeed);
        conclude.lootSeed=0;assert(Encode(conclude,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.kind==Kind::Conclude&&!copy.lootSeed);
        assert(Terminal(Kind::Abort)&&Terminal(Kind::Conclude)&&!Terminal(Kind::Active)&&!Terminal(Kind::Hello));
        bytes[6]=uint8_t(Kind::Busy)+1;assert(!Decode(bytes,sizeof(bytes),copy));}
    // Busy (the host still removes the last partner's copy): no seed, no flags, sequence 0 wait or 1 for good.
    {Message busy=m;busy.kind=Kind::Busy;busy.lootSeed=0;busy.flags=0;busy.sequence=0;assert(Encode(busy,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.kind==Kind::Busy);
        busy.sequence=1;assert(Encode(busy,bytes,sizeof(bytes))&&!Terminal(Kind::Busy));busy.sequence=BusyOpening;assert(Encode(busy,bytes,sizeof(bytes)));busy.sequence=BusyElsewhere;assert(Encode(busy,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.sequence==BusyElsewhere);busy.sequence=BusyVersion;assert(Encode(busy,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.sequence==BusyVersion);for(const uint32_t why:{BusySaveQuestion,BusyDown}){busy.sequence=why;assert(Encode(busy,bytes,sizeof(bytes))&&Decode(bytes,sizeof(bytes),copy)&&copy.sequence==why);}
        busy.sequence=BusyDown+1;assert(!Encode(busy,bytes,sizeof(bytes)));
        busy.sequence=0;busy.lootSeed=3;assert(!Encode(busy,bytes,sizeof(bytes)));busy.lootSeed=0;busy.hostNonce=0;assert(!Encode(busy,bytes,sizeof(bytes)));}
    {Message flagged=hello;flagged.flags=HostStays;assert(!Encode(flagged,bytes,sizeof(bytes)));}
    // Another level's archive: the same runtime, another build (the host's offer decides, not the Hello).
    {Identity other=hello.identity;other.archive[5]^=0x11;
        assert(SameRuntime(other,m.identity)&&!SameBuild(other,m.identity));
        other.executable[0]^=1;assert(!SameRuntime(other,m.identity));}
    hello.identity.module={};assert(!Encode(hello,bytes,sizeof(bytes))&&!SameBuild(hello.identity,m.identity)&&!SameRuntime(hello.identity,m.identity));
    std::vector<uint8_t> save(648);std::memcpy(save.data(),"IAAC",4);Put(save.data()+4,18,4);
    std::memcpy(save.data()+32,"Production\\Tech_Comms",22);
    assert(SupportedCheckpoint(save.data(),unsigned(save.size())));
    save[32]='x';assert(!SupportedCheckpoint(save.data(),unsigned(save.size())));
    std::puts("load wire: exact frame, reserved bytes, host-stays flag, join arrival point, loot seed (host kinds and echoes, none in Hello), epoch, Hello-only absent checkpoint and supported save header PASS");
}
