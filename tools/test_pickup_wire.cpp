#include "net/pickup_wire.h"
#include "game/pickup_catalog.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace aimp::pickup_wire;
int main(){
    Packet request;request.load={11,22,33,4};request.source={55,6};request.target={77,8};
    request.transaction=9;request.sourceMs=0xfffffff0;request.age=40;request.itemKey=0xAABBCCDD;request.requested=12;
    unsigned spawners=0,authored=0;
    for(unsigned index=0;index<aimp::pickup_catalog::Count();++index){
        const auto& entry=aimp::pickup_catalog::Entries()[index];request.path=entry.path;
        spawners+=entry.spawner;authored+=!entry.spawner;
        assert(aimp::pickup_catalog::Index(request.path)==int(index));
        for(const auto kind:{Kind::Request,Kind::Permit,Kind::Deny,Kind::Result,Kind::Ack}){
            auto value=request;value.kind=kind;
            if(kind==Kind::Result||kind==Kind::Ack){value.granted=5;value.remaining=7;}
            uint8_t bytes[MaxBytes+1]{};const auto size=Encode(value,bytes,sizeof(bytes));
            assert(size==Header+4*value.path.count);
            Packet decoded;assert(Decode(bytes,size,decoded)&&SameRequest(value,decoded));
            assert(decoded.kind==kind&&decoded.age==40&&decoded.granted==value.granted&&decoded.remaining==value.remaining);
            for(unsigned truncated=0;truncated<size;++truncated)assert(!Decode(bytes,truncated,decoded));
            assert(!Decode(bytes,size+1,decoded));assert(!Encode(value,bytes,size-1));
            for(unsigned reserved:{7u,74u,75u,92u,93u,94u,95u,96u,97u,98u,99u}){
                assert(Encode(value,bytes,sizeof(bytes))==size);bytes[reserved]=1;assert(!Decode(bytes,size,decoded));
            }
            assert(Encode(value,bytes,sizeof(bytes))==size);bytes[4]=0;assert(!Decode(bytes,size,decoded));
            assert(Encode(value,bytes,sizeof(bytes))==size);bytes[6]=65;assert(!Decode(bytes,size,decoded));
            assert(Encode(value,bytes,sizeof(bytes))==size);bytes[5]=6;assert(!Decode(bytes,size,decoded));
        }
    }
    assert(spawners==62&&authored==1);
    // Collector epochs stay in the same direction on replies; a reversed or
    // changed identity must not become a duplicate request at either endpoint.
    auto changed=request;++changed.target.generation;assert(!SameRequest(request,changed));
    changed=request;++changed.source.session;assert(!SameRequest(request,changed));
    changed=request;++changed.load.sequence;assert(!SameRequest(request,changed));
    changed=request;++changed.path.ids[1];assert(!SameRequest(request,changed));
    changed=request;++changed.itemKey;assert(!SameRequest(request,changed));
    changed=request;++changed.transaction;assert(!SameRequest(request,changed));
    changed=request;++changed.sourceMs;assert(!SameRequest(request,changed));
    changed=request;changed.age=65535;assert(SameRequest(request,changed)); // Retry age is not identity.
    uint8_t bytes[MaxBytes]{};
    changed=request;changed.path.ids[changed.path.count]=1;assert(!Encode(changed,bytes,sizeof(bytes)));
    changed=request;changed.requested=32768;assert(!Valid(changed));
    changed=request;changed.requested=0;assert(!Valid(changed));
    changed=request;changed.kind=Kind::Result;changed.granted=5;changed.remaining=8;assert(!Valid(changed));
    changed=request;changed.granted=1;assert(!Valid(changed));
    changed=request;changed.kind=Kind::Result;changed.remaining=12;assert(Valid(changed)); // Full inventory, no grant.
    changed=request;changed.kind=Kind::Result;changed.granted=12;assert(Valid(changed));
    std::puts("pickup wire: exact authored identities, collector epochs, partial results and malformed packets PASS");
}
