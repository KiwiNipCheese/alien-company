#include "net/npc_paired_wire.h"
#include "net/npc_paired_window.h"
#include <cassert>
#include <cstdio>
int main(){
    using namespace aimp;using namespace npc_paired;
    Packet source;source.epoch={0x123456789ABCDEF0ULL,0xFEDCBA9876543210ULL,12,13};
    auto& e=source.event;e.path.count=3;e.path.ids={0x4AF05BFE,0xA2345678,0xFEDCBA98};
    e.eventSequence=27;e.actionRevision=0xFEDCBA9876543210ULL;e.incarnation=19;e.sampleTimeMs=99;
    e.descriptorIndex=24;e.descriptorKey=0xABCDEF0123456789ULL;e.kindMask=8;e.victim=Victim::ClientPlayer;
    uint8_t bytes[MaxBytes];const auto n=Encode(source,bytes,sizeof(bytes));assert(n==HeaderBytes+12);
    Packet read;assert(Decode(bytes,n,read)&&read.epoch==source.epoch&&SameAction(read.event,e));
    for(size_t i=0;i<n;++i)assert(!Decode(bytes,i,read));
    bytes[76]=1;assert(!Decode(bytes,n,read));bytes[76]=0;
    bytes[67]=64;assert(!Decode(bytes,n,read));bytes[67]=3;
    source.kind=Kind::Mash;assert(!Encode(source,bytes,sizeof(bytes)));
    source.mashRevision=1;assert(Encode(source,bytes,sizeof(bytes))==n);
    source.event.victim=Victim::HostPlayer;assert(!Encode(source,bytes,sizeof(bytes)));
    source.event.victim=Victim::ClientPlayer;source.event.phase=Phase::Ended;assert(!Encode(source,bytes,sizeof(bytes)));
    source.kind=Kind::State;source.mashRevision=0;source.event.end=End::NativeBreak;
    assert(Encode(source,bytes,sizeof(bytes))==n&&Decode(bytes,n,read)&&read.event.end==End::NativeBreak);
    source.event.end=End::NativeComplete;
    assert(Encode(source,bytes,sizeof(bytes))==n&&Decode(bytes,n,read)&&read.event.end==End::NativeComplete);
    source.event.end=End(4);assert(!Encode(source,bytes,sizeof(bytes)));source.event.end=End::NativeBreak;
    source.event.descriptorIndex=25;assert(!Encode(source,bytes,sizeof(bytes)));
    source.event.descriptorIndex=24;source.event.kindMask=16;assert(!Encode(source,bytes,sizeof(bytes)));
    source.event.kindMask=1;source.epoch.clientGeneration=0;assert(!Encode(source,bytes,sizeof(bytes)));
    source.epoch.clientGeneration=13;source.kind=Kind::Abort;
    assert(Encode(source,bytes,sizeof(bytes))==n&&Decode(bytes,n,read)&&read.kind==Kind::Abort);
    // The host's Joe strangles: a message of its own, only while the pair holds. A State carries nothing of it, so an older friend reads every State as ever
    // and refuses this one alone (its kinds end at 5).
    Packet w;w.epoch={1,2,3,4};w.event=e;w.event.phase=Phase::Active;w.event.end=End::Unknown;w.event.descriptorIndex=2;w.event.kindMask=4;
    uint8_t plain[MaxBytes],told[MaxBytes];const auto size=Encode(w,plain,sizeof(plain));w.event.window=true;
    assert(size&&Encode(w,told,sizeof(told))==size&&!memcmp(plain,told,size)&&Decode(told,size,read)&&!read.event.window);
    w.kind=Kind::Window;assert(Encode(w,told,sizeof(told))==size&&Decode(told,size,read)&&read.kind==Kind::Window&&told[5]==6);
    w.event.phase=Phase::Begin;assert(!Encode(w,told,sizeof(told)));w.event.phase=Phase::Ended;assert(!Encode(w,told,sizeof(told)));
    told[5]=7;assert(!Decode(told,size,read));
    const npc_position::Epoch now{1,2,3,4},before{9,2,3,4};
    Window window;assert(!window.Opens(now,5,true,false));                 // never told: this game's own animations decide
    window.Told(now,5);window.Told(now,5);assert(window.Opens(now,5,true,false));
    assert(!window.Opens(now,5,true,true)&&!window.Opens(now,5,false,false)); // open already; the victim is out of it
    assert(!window.Opens(now,6,true,false));                               // the next grab waits for its own word
    window.Told(now,6);window.Told(now,5);assert(window.Opens(now,6,true,false)&&!window.Opens(now,5,true,false)); // a late one of the last grab
    Window old;old.Told(before,5);assert(!old.Opens(now,5,true,false));old.Told(now,2);assert(old.Opens(now,2,true,false)&&!old.Opens(before,5,true,false)); // another host's numbers
    old.Told({},9);old.Told(now,0);assert(old.Opens(now,2,true,false)&&!old.Opens(now,0,true,false));
    std::puts("NPC paired wire bounds, full identity and lifecycle validation passed");
}
