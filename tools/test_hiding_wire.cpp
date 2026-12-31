#include "net/hiding_wire.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace aimp;
using namespace aimp::hiding_wire;
int main(){
    Packet p;p.load={1,2,3,4};p.source={5,6};p.target={7,8};
    p.state.revision=1;p.state.sourceMs=100;p.observedMs=150;p.age=50;
    uint8_t bytes[MaxBytes+1]{};Packet q;
    assert(Encode(p,bytes,sizeof(bytes))==Header&&Decode(bytes,Header,q)&&Same(p,q));
    auto bad=p;bad.state.matrix[0]=1;assert(!Valid(bad));
    bad=p;bad.state.flags=1u<<13;assert(!Valid(bad));
    bad=p;bad.state.path=player_hiding_catalog::Paths()[0];assert(!Valid(bad));
    p.state.matrix[0]=p.state.matrix[5]=p.state.matrix[10]=1;
    p.state.matrix[3]=12;p.state.matrix[7]=-4;p.state.matrix[11]=30;
    p.state.afterTransitionRevision=9;p.state.nearestValid=true;p.state.nearest[0]=13;
    p.state.alienVariant=4;
    p.state.flags=player_hiding_catalog::FlagMask;p.state.invisible=true;
    for(const auto& path:player_hiding_catalog::Paths()){
        p.state.path=path;
        for(auto phase:{PlayerHidingPhase::Enter,PlayerHidingPhase::Idle,PlayerHidingPhase::Exit}){
            p.state.phase=phase;
            for(auto kind:{Kind::State,Kind::Applied,Kind::Heartbeat,Kind::Abort}){
                p.kind=kind;const auto n=Encode(p,bytes,sizeof(bytes));assert(n==Header+4*path.count);
                assert(Decode(bytes,n,q)&&Same(p,q)&&q.kind==p.kind&&q.observedMs==150&&q.age==50);
                for(unsigned i=0;i<n;++i)assert(!Decode(bytes,i,q));assert(!Decode(bytes,n+1,q));
                for(unsigned offset:{6u,7u,86u,87u}){Encode(p,bytes,sizeof(bytes));bytes[offset]=1;assert(!Decode(bytes,n,q));}
                Encode(p,bytes,sizeof(bytes));bytes[85]=5;assert(!Decode(bytes,n,q));
                Encode(p,bytes,sizeof(bytes));bytes[79]|=16;assert(!Decode(bytes,n,q));
                // The hider's own verdicts (seen hiding, motion tracker) round-trip in bits 2/3.
                for(unsigned verdicts=0;verdicts<4;++verdicts){auto v=p;v.state.seen=verdicts&1;v.state.motionTracker=(verdicts&2)!=0;
                    assert(Encode(v,bytes,sizeof(bytes))==n&&Decode(bytes,n,q)&&Same(v,q)&&q.state.seen==v.state.seen&&q.state.motionTracker==v.state.motionTracker);
                    assert(bool(bytes[79]&4)==v.state.seen&&bool(bytes[79]&8)==v.state.motionTracker);}
                auto seenOnly=p;seenOnly.state.seen=true;assert(!Same(p,seenOnly));
            }
        }
        bad=p;++bad.state.path.ids[1];assert(!Valid(bad));
    }
    bad=p;bad.state.matrix[0]=-1;assert(!Valid(bad)); // reflection
    bad=p;bad.state.matrix[1]=.2f;assert(!Valid(bad)); // shear
    bad=p;bad.state.matrix[5]=2;assert(!Valid(bad)); // scale
    bad=p;bad.state.nearest[1]=std::numeric_limits<float>::quiet_NaN();assert(!Valid(bad));
    bad=p;bad.state.flags|=1;assert(!Valid(bad));
    bad=p;++bad.target.generation;assert(!Same(p,bad));
    bad=p;++bad.source.session;assert(!Same(p,bad));
    bad=p;++bad.load.sequence;assert(!Same(p,bad));
    bad=p;++bad.state.afterTransitionRevision;assert(!Same(p,bad));
    bad=p;bad.age=65535;bad.observedMs+=100;assert(Same(p,bad));
    // Hello: the epoch-bound envelope only; any state, age or observed field is invalid.
    Packet hello;hello.kind=Kind::Hello;hello.load={1,2,3,4};hello.source={5,6};hello.target={7,8};
    assert(Encode(hello,bytes,sizeof(bytes))==Header&&Decode(bytes,Header,q)&&q.kind==Kind::Hello&&q.load==hello.load&&
        q.source==hello.source&&q.target==hello.target&&EmptyState(q.state));
    bad=hello;bad.state.revision=1;assert(!Valid(bad));bad=hello;bad.age=1;assert(!Valid(bad));
    bad=hello;bad.observedMs=1;assert(!Valid(bad));bad=hello;bad.state.sourceMs=1;assert(!Valid(bad));
    bad=hello;bad.state.matrix[3]=1;assert(!Valid(bad));bad=hello;++bad.state.path.count;assert(!Valid(bad));
    bad=hello;bad.target={};assert(!Valid(bad));
    for(const unsigned offset:{60u,64u,72u,76u,88u,136u}){Encode(hello,bytes,sizeof(bytes));bytes[offset]=1;assert(!Decode(bytes,Header,q));}
    // Refused: only ever the canonical baseline (revision 1, Outside).
    Packet refused;refused.kind=Kind::Refused;refused.load={1,2,3,4};refused.source={5,6};refused.target={7,8};
    refused.state.revision=1;refused.state.sourceMs=100;refused.age=3500;
    assert(Encode(refused,bytes,sizeof(bytes))==Header&&Decode(bytes,Header,q)&&q.kind==Kind::Refused&&Same(refused,q));
    bad=refused;bad.state.revision=2;assert(!Valid(bad));
    bad=refused;bad.state.seen=true;assert(!Valid(bad));bad=refused;bad.state.motionTracker=true;assert(!Valid(bad)); // Outside carries no verdict
    bad=hello;bad.state.motionTracker=true;assert(!Valid(bad));
    bad=p;bad.kind=Kind::Refused;assert(!Valid(bad)); // an authored Enter/Idle/Exit is never re-offered
    Encode(refused,bytes,sizeof(bytes));bytes[5]=7;assert(!Decode(bytes,Header,q));
    std::puts("hiding wire: exact authored paths, epoch/dependency identity, rigid transforms, canonical Outside, Hello envelope and baseline-only Refused checks PASS");
}
