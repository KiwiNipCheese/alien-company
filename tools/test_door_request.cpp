#include "net/door_request.h"
#include "game/door_catalog.h"
#include <cassert>
#include <cstdio>
using namespace aimp::door_request;
int main(){
    Packet request;request.epoch.session=11;request.epoch.load=22;request.epoch.manifest[0]=33;
    request.id=4;request.expectedRevision=5;request.playerEpoch=66;request.hostLoadNonce=77;
    request.clientLoadNonce=88;request.loadSequence=9;request.sourceGeneration=10;request.capturedMs=11000;request.ageMs=100;
    for(const auto& path:aimp::door_catalog::Paths()){
        request.path=path;uint8_t bytes[MaxBytes+1]{};
        const auto size=Encode(request,bytes,sizeof(bytes));assert(size==HeaderBytes+4*path.count);
        Packet decoded;assert(Decode(bytes,size,decoded)&&SameIntent(request,decoded));
        for(unsigned truncated=0;truncated<size;++truncated)assert(!Decode(bytes,truncated,decoded));
        assert(!Decode(bytes,size+1,decoded));assert(!Encode(request,bytes,size-1));
        for(unsigned reserved:{120u,121u,122u,123u,124u,125u,126u,127u}){
            assert(Encode(request,bytes,sizeof(bytes))==size);bytes[reserved]=1;assert(!Decode(bytes,size,decoded));
        }
        assert(Encode(request,bytes,sizeof(bytes))==size);bytes[6]=1;assert(!Decode(bytes,size,decoded)); // No close/tool/unlock RPC.
        assert(Encode(request,bytes,sizeof(bytes))==size);bytes[4]=2;assert(!Decode(bytes,size,decoded));
        assert(Encode(request,bytes,sizeof(bytes))==size);bytes[78]=65;assert(!Decode(bytes,size,decoded));
        // Byte 79 is the forced-open flag (a friend's brace/floor vent): 0 or 1 only.
        assert(Encode(request,bytes,sizeof(bytes))==size);bytes[79]=2;assert(!Decode(bytes,size,decoded));
        {auto forced=request;forced.force=true;assert(Encode(forced,bytes,sizeof(bytes))==size&&bytes[79]==1);
         assert(Decode(bytes,size,decoded)&&decoded.force&&SameIntent(forced,decoded)&&!SameIntent(request,decoded));}
        for(const auto outcome:{Result::Applied,Result::Denied,Result::Stale,Result::Expired,Result::Fault}){
            auto p=request;p.kind=Kind::Outcome;p.result=outcome;p.resultRevision=outcome==Result::Applied?6:0;
            assert(Encode(p,bytes,sizeof(bytes))==size&&Decode(bytes,size,decoded)&&SameIntent(request,decoded));
            assert(decoded.result==outcome&&decoded.resultRevision==p.resultRevision&&decoded.reason==Reason::None);
            // The host says why; a reason nobody knows is no packet.
            p.reason=Reason::Locked;assert(Encode(p,bytes,sizeof(bytes))==size&&bytes[120]==1&&Decode(bytes,size,decoded)&&decoded.reason==Reason::Locked&&SameIntent(request,decoded));
            bytes[120]=uint8_t(Reason::Count);assert(!Decode(bytes,size,decoded));p.reason=Reason::Count;assert(!Valid(p));
        }
    }
    auto altered=request;altered.ageMs=250;assert(Valid(altered)&&SameIntent(request,altered));
    altered.ageMs=251;assert(!Valid(altered));
    altered=request;altered.close=true;assert(!Valid(altered));
    altered=request;altered.kind=Kind::Outcome;assert(!Valid(altered));
    altered.result=Result::Applied;assert(!Valid(altered));altered.resultRevision=6;assert(Valid(altered));
    altered=request;++altered.id;assert(!SameIntent(request,altered));
    altered=request;++altered.expectedRevision;assert(!SameIntent(request,altered));
    altered=request;++altered.playerEpoch;assert(!SameIntent(request,altered));
    altered=request;++altered.hostLoadNonce;assert(!SameIntent(request,altered));
    altered=request;++altered.clientLoadNonce;assert(!SameIntent(request,altered));
    altered=request;++altered.sourceGeneration;assert(!SameIntent(request,altered));
    altered=request;++altered.capturedMs;assert(!SameIntent(request,altered));
    altered=request;++altered.epoch.manifest[31];assert(!SameIntent(request,altered));
    assert(SettledUnlocked(0x20)&&SettledUnlocked(0x40));
    assert(Matches(false,0x20)&&!Matches(false,0x40));
    for(uint32_t forbidden:{0u,0x60u,0x220u,0x20020u,0x10040u})assert(!SettledUnlocked(forbidden));
    // A forced open is done once settled open, locked or not; a plain open needs it unlocked.
    {auto forced=request;forced.force=true;assert(MatchesOutcome(forced,0x220)&&MatchesOutcome(forced,0x20)&&!MatchesOutcome(forced,0x10020)&&!MatchesOutcome(forced,0x40));
     assert(!MatchesOutcome(request,0x220)&&MatchesOutcome(request,0x20));}
    std::puts("door intent codec: exact authored paths/load/player epochs, native outcomes, stale/conflicting requests PASS");
}
