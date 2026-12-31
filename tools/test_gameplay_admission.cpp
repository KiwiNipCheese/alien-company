#include "net/gameplay_admission.h"
#include <cassert>
#include <cstdio>
#include <array>
#include <initializer_list>
#include <utility>

int main(){
    using namespace aimp::gameplay_admission;
    const Key load{0x8877665544332211ULL,0x1020304050607080ULL,
                   0xFEDCBA9876543210ULL,17,3};
    const uint64_t playerEpoch=0xFEDC0123456789ABULL;
    std::array<uint8_t,Bytes+1> bytes{};Packet decoded;
    for(auto kind:{Kind::Ready,Kind::Commit,Kind::Ack,Kind::Active}){
        Packet packet{kind,load,playerEpoch};
        assert(Encode(packet,bytes.data(),Bytes));
        assert(Decode(bytes.data(),Bytes,decoded));
        assert(decoded.kind==kind&&decoded.key==load&&decoded.playerEpoch==playerEpoch);
        assert(bytes[0]=='G'&&bytes[1]=='M'&&bytes[2]=='P'&&bytes[3]=='1');
        assert(bytes[8]==0x80&&bytes[15]==0x10&&bytes[32]==0x11&&bytes[39]==0x88);
        for(unsigned size=0;size<Bytes;++size)assert(!Decode(bytes.data(),size,decoded));
        assert(!Decode(bytes.data(),Bytes+1,decoded));
        for(unsigned at:{0u,4u,6u,7u}){
            auto bad=bytes;bad[at]^=0x80;assert(!Decode(bad.data(),Bytes,decoded));
        }
        for(uint8_t unknown:{uint8_t(0),uint8_t(5),uint8_t(255)}){
            auto bad=bytes;bad[5]=unknown;assert(!Decode(bad.data(),Bytes,decoded));
        }
        // Every incarnation field is required independently, including the
        // separately admitted native player epoch. A load nonce alone is not
        // permission to open input for a replacement native player.
        for(auto [at,width]:{std::pair{8u,8u},{16u,8u},{24u,4u},{28u,4u},{32u,8u},{40u,8u}}){
            auto bad=bytes;for(unsigned i=0;i<width;++i)bad[at+i]=0;
            assert(!Decode(bad.data(),Bytes,decoded));
        }
    }
    // Endpoints may have different local generation counters for the same
    // matched save; the session separately checks the peer's known generation.
    auto peer=load;peer.generation=9;assert(SameLoad(load,peer)&&!(load==peer));
    for(unsigned changed=0;changed<4;++changed){
        auto stale=peer;
        if(changed==0)++stale.host;else if(changed==1)++stale.hostNonce;
        else if(changed==2)++stale.clientNonce;else ++stale.sequence;
        assert(!SameLoad(load,stale));
    }
    Packet invalid{Kind::Ready,load,0};assert(!Encode(invalid,bytes.data(),Bytes));
    assert(!Decode(nullptr,Bytes,decoded));
    std::puts("gameplay admission: control framing, exact load/player identities and malformed input PASS");
}
