// Pure protocol fixture. Does not execute the native authored animation path.
#include "net/hiding_kill_wire.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace aimp;
namespace wire=aimp::hiding_kill_wire;
namespace kill=aimp::hiding_kill;
namespace {
wire::Packet Begin(){
    wire::Packet p;p.load={11,12,13,14};p.source={15,16};p.target={17,18};p.age=23;
    auto& e=p.event;e.revision=9;e.sequence=1;e.sourceMs=100;e.hidingRevision=20;e.alienIncarnation=21;e.variant=1;
    e.alienPath=authored_alien::Candidate().path;e.hiding.revision=e.hidingRevision;
    // A peer-owned HID clock is independent of the authority's HKL clock.
    e.hiding.sourceMs=0xfffffff0;e.hiding.afterTransitionRevision=22;e.hiding.alienVariant=e.variant;
    e.hiding.phase=PlayerHidingPhase::Idle;e.hiding.path=player_hiding_catalog::Paths()[0];
    e.hiding.matrix[0]=e.hiding.matrix[5]=e.hiding.matrix[10]=1;
    e.hiding.matrix[3]=12;e.hiding.matrix[7]=-3;e.hiding.matrix[11]=24;
    e.hiding.invisible=e.hiding.nearestValid=true;e.hiding.nearest[0]=15;
    e.hiding.flags=player_hiding_catalog::FlagMask;return p;
}
kill::Event Active(const kill::Event& begin){auto e=begin;e.phase=kill::Phase::Active;e.sequence=2;e.sourceMs+=10;return e;}
kill::Event End(const kill::Event& previous,kill::End end){auto e=previous;e.phase=kill::Phase::Ended;e.end=end;++e.sequence;e.sourceMs+=10;return e;}
}
int main(){
    auto p=Begin();uint8_t bytes[wire::MaxBytes+1]{};wire::Packet decoded;
    assert(wire::Valid(p)&&wire::Follows({},p.event));
    auto source=p.event;source.alienIncarnation=0;
    assert(kill::Valid(source,true)&&!kill::Valid(source)); // source incarnation is assigned by the admitted Alien channel.
    for(const auto& path:player_hiding_catalog::Paths())for(uint8_t variant=1;variant<=4;++variant)
      for(auto victim:{npc_paired::Victim::HostPlayer,npc_paired::Victim::ClientPlayer}){
        p.event.hiding.path=path;p.event.variant=p.event.hiding.alienVariant=variant;p.event.victim=victim;
        for(auto kind:{wire::Kind::Event,wire::Kind::Applied,wire::Kind::Abort}){
            p.kind=kind;const auto n=wire::Encode(p,bytes,sizeof(bytes));assert(n==wire::Header+hiding_wire::Header+4*path.count);
            assert(wire::Decode(bytes,n,decoded)&&wire::Same(p,decoded)&&decoded.kind==p.kind&&decoded.age==p.age);
            assert(!wire::Encode(p,bytes,n-1));
            for(unsigned length=0;length<n;++length)assert(!wire::Decode(bytes,length,decoded));
            assert(!wire::Decode(bytes,n+1,decoded));
        }
    }
    p=Begin();const auto n=wire::Encode(p,bytes,sizeof(bytes));
    for(unsigned offset:{6u,7u,32u,33u,34u,35u,43u,46u,47u,72u,73u,74u,75u,76u,77u,78u,79u}){
        wire::Encode(p,bytes,sizeof(bytes));bytes[offset]=1;assert(!wire::Decode(bytes,n,decoded));
    }
    for(unsigned offset:{4u,38u,39u,40u,41u,42u}){
        wire::Encode(p,bytes,sizeof(bytes));bytes[offset]=0xff;assert(!wire::Decode(bytes,n,decoded));
    }
    wire::Encode(p,bytes,sizeof(bytes));bytes[44]^=1;assert(!wire::Decode(bytes,n,decoded));
    // Another attacker's path is another action; whether this machine has such an attacker is the receiver's question (NpcPositionChannelReplica).
    wire::Encode(p,bytes,sizeof(bytes));bytes[48]^=1;assert(wire::Decode(bytes,n,decoded)&&!wire::Same(p,decoded));
    // The frozen HID payload is canonical state, never a second message or heartbeat.
    for(unsigned offset:{wire::Header+5,wire::Header+72,wire::Header+76}){
        wire::Encode(p,bytes,sizeof(bytes));bytes[offset]=offset==wire::Header+5?2:1;assert(!wire::Decode(bytes,n,decoded));
    }
    wire::Encode(p,bytes,sizeof(bytes));bytes[wire::Header+85]=2;assert(!wire::Decode(bytes,n,decoded));
    for(unsigned offset:{wire::Header+8,wire::Header+16,wire::Header+24,wire::Header+32,wire::Header+36,wire::Header+44,wire::Header+48,wire::Header+56}){
        wire::Encode(p,bytes,sizeof(bytes));bytes[offset]^=0x40;
        assert(wire::Decode(bytes,n,decoded)&&!wire::Same(p,decoded));
    }
    auto bad=p;bad.event.hiding.alienVariant=0;assert(!wire::Valid(bad));
    bad=p;bad.event.hiding.alienVariant=2;assert(!wire::Valid(bad));
    bad=p;++bad.event.hidingRevision;assert(!wire::Valid(bad));
    bad=p;bad.event.hiding.matrix[0]=-1;assert(!wire::Valid(bad));
    bad=p;bad.event.hiding.nearest[0]=std::numeric_limits<float>::quiet_NaN();assert(!wire::Valid(bad));
    bad=p;bad.event.hiding.phase=PlayerHidingPhase::Outside;assert(!wire::Valid(bad));
    bad=p;bad.event.sequence=2;assert(!wire::Valid(bad));
    bad=p;bad.age=65535;assert(wire::Same(p,bad)); // delivery age never changes immutable action identity.
    bad=p;++bad.event.sourceMs;assert(!wire::Same(p,bad));
    const auto begin=p.event,active=Active(begin);assert(wire::Follows(begin,active));
    assert(!wire::Follows(begin,begin)&&!wire::Follows({},active)&&!wire::Follows(active,begin));
    for(auto reason:{kill::End::NativeComplete,kill::End::Dead,kill::End::Cancelled}){
        const auto early=End(begin,reason),ended=End(active,reason);
        assert(wire::Follows(begin,early)&&wire::Follows(active,ended));
        assert(!wire::Follows(begin,ended)&&!wire::Follows(active,early)&&!wire::Follows(ended,ended));
        auto next=begin;++next.revision;next.sourceMs=ended.sourceMs;
        assert(wire::Follows(ended,next)&&!wire::Follows(active,next));
        --next.sourceMs;assert(!wire::Follows(ended,next));
        auto invalid=ended;invalid.end=kill::End::None;next.sourceMs=ended.sourceMs;assert(!wire::Follows(invalid,next));
    }
    auto changed=active;changed.variant=changed.hiding.alienVariant=2;assert(!wire::Follows(begin,changed));
    changed=active;changed.victim=npc_paired::Victim::ClientPlayer;assert(!wire::Follows(begin,changed));
    changed=active;++changed.alienIncarnation;assert(!wire::Follows(begin,changed));
    changed=active;++changed.hiding.afterTransitionRevision;assert(!wire::Follows(begin,changed));
    changed=active;++changed.hiding.sourceMs;assert(!wire::Follows(begin,changed));
    changed=active;changed.hiding.matrix[3]+=1;assert(!wire::Follows(begin,changed));
    changed=active;changed.sourceMs=begin.sourceMs-1;assert(!wire::Follows(begin,changed));
    auto wrapped=begin;wrapped.sourceMs=0xfffffff8;auto wrappedActive=Active(wrapped);assert(wire::Follows(wrapped,wrappedActive));
    // An Android's pull-out (variant 5): any streamed NPC path of 1..8 ids, no Alien variant needed.
    auto pull=Begin();pull.event.variant=kill::PulloutVariant;pull.event.hiding.alienVariant=0;
    pull.event.alienPath={};pull.event.alienPath.count=5;for(unsigned i=0;i<5;++i)pull.event.alienPath.ids[i]=0x4AF05BFEu+i;
    assert(wire::Valid(pull)&&wire::Follows({},pull.event));
    for(uint8_t alienVariant=0;alienVariant<=4;++alienVariant)for(unsigned count=1;count<=kill::MaxAttackerPath;++count){
        auto q=pull;q.event.hiding.alienVariant=alienVariant;q.event.alienPath={};q.event.alienPath.count=count;
        for(unsigned i=0;i<count;++i)q.event.alienPath.ids[i]=0x1000u+i;
        const auto m=wire::Encode(q,bytes,sizeof(bytes));assert(m&&wire::Decode(bytes,m,decoded)&&wire::Same(q,decoded)&&kill::Pullout(decoded.event.variant));}
    auto wrong=pull;wrong.event.alienPath.count=0;assert(!wire::Valid(wrong));
    wrong=pull;wrong.event.alienPath.count=kill::MaxAttackerPath+1;assert(!wire::Valid(wrong)&&!wire::Encode(wrong,bytes,sizeof(bytes)));
    wrong=pull;wrong.event.variant=kill::PulloutVariant+1;assert(!wire::Valid(wrong));
    {const auto m=wire::Encode(pull,bytes,sizeof(bytes));assert(m);bytes[42]=uint8_t(kill::MaxAttackerPath+1);assert(!wire::Decode(bytes,m,decoded));
     wire::Encode(pull,bytes,sizeof(bytes));bytes[42]=0;assert(!wire::Decode(bytes,m,decoded));}
    // An Alien's kill names whichever Alien the host streams: the story's own (TECH_COMMS 7.1, BackstagePlayerDetection_1, pair 137AE874) is
    // not the one the level's manifest names for the mod's spawn, and a level without such a one has Aliens too.
    {auto story=Begin();const uint32_t ids[]={0x4AF05BFE,0x7560F209,0x6B437243,0x1AC0FA34,0x4DBDB068,0xDD350CAA,0xB360341C};
     story.event.alienPath={};for(uint32_t id:ids)story.event.alienPath.ids[story.event.alienPath.count++]=id;
     assert(!player_hiding_catalog::Same(story.event.alienPath,authored_alien::Candidate().path));
     for(uint8_t variant=1;variant<=4;++variant){story.event.variant=story.event.hiding.alienVariant=variant;
         const auto m=wire::Encode(story,bytes,sizeof(bytes));assert(m&&wire::Decode(bytes,m,decoded)&&wire::Same(story,decoded)&&!kill::Pullout(decoded.event.variant));}
     const auto active_=Active(story.event);assert(wire::Follows(story.event,active_)&&wire::Follows(active_,End(active_,kill::End::Dead)));
     // Another Alien in the middle of a kill is another action.
     auto other=active_;other.alienPath=authored_alien::Candidate().path;assert(!wire::Follows(story.event,other));
     const auto m=wire::Encode(story,bytes,sizeof(bytes));assert(m);bytes[42]=0;assert(!wire::Decode(bytes,m,decoded));
     wire::Encode(story,bytes,sizeof(bytes));bytes[42]=uint8_t(kill::MaxAttackerPath+1);assert(!wire::Decode(bytes,m,decoded));}
    wrong=Begin();wrong.event.alienPath={};assert(!wire::Valid(wrong));
    wrong=Begin();wrong.event.alienPath.count=kill::MaxAttackerPath+1;assert(!wire::Valid(wrong));
    const auto pullActive=Active(pull.event);assert(wire::Follows(pull.event,pullActive)&&wire::Follows(pullActive,End(pullActive,kill::End::NativeComplete)));
    std::puts("hiding kill wire: exact frozen variant, independent source clocks, authored identity, immutable phase order and malformed ingress checks PASS");
}
