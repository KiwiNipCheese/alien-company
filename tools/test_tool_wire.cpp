#include "net/tool_wire.h"
#include <cassert>
#include <cstdio>
using namespace aimp::tool_wire;
int main(){
    Packet p;p.load={1,2,3,4};p.source={5,6};p.target={7,8};p.transaction=9;p.sourceMs=100;
    for(unsigned station=0;station<aimp::tool_catalog::Count();++station){
        p.path=aimp::tool_catalog::Path(station,aimp::tool_catalog::Node::MechanismLock);
        for(auto kind:{Kind::Request,Kind::Commit,Kind::Ack,Kind::Reject}){
            p.kind=kind;uint8_t bytes[MaxBytes+1]{};const auto n=Encode(p,bytes,sizeof(bytes));assert(n);
            Packet decoded;assert(Decode(bytes,n,decoded)&&Same(p,decoded)&&decoded.kind==kind);
            for(unsigned i=0;i<n;++i)assert(!Decode(bytes,i,decoded));assert(!Decode(bytes,n+1,decoded));
            // Byte 74 is why the host gives a hack back: only in a Reject, only a known one.
            {auto why=p;why.refusal=Refusal::NoTime;Encode(why,bytes,sizeof(bytes));assert(bytes[74]==1&&Decode(bytes,n,decoded)==(kind==Kind::Reject));
             if(kind==Kind::Reject)assert(decoded.refusal==Refusal::NoTime&&Same(p,decoded));
             Encode(p,bytes,sizeof(bytes));bytes[74]=uint8_t(Refusal::Count);assert(!Decode(bytes,n,decoded));}
            for(unsigned offset:{7u,75u,76u,77u,78u,79u}){
                Encode(p,bytes,sizeof(bytes));bytes[offset]=1;assert(!Decode(bytes,n,decoded));
            }
        }
        auto changed=p;++changed.target.generation;assert(!Same(p,changed));
        changed=p;++changed.source.session;assert(!Same(p,changed));
        changed=p;++changed.load.clientNonce;assert(!Same(p,changed));
        changed=p;++changed.transaction;assert(!Same(p,changed));
        changed=p;++changed.sourceMs;assert(!Same(p,changed));
        changed=p;changed.age=65535;assert(Same(p,changed));
        changed=p;changed.path=aimp::tool_catalog::Path(station,aimp::tool_catalog::Node::Hacking);assert(!Valid(changed));
        changed=p;++changed.path.ids[1];assert(!Valid(changed));
    }
    std::puts("tool wire: exact authored switches, load/collector identity, retry identity and malformed packet checks PASS");
}
