#include "net/door_wire.h"
#include <cassert>
#include <cstdio>
using namespace aimp::door_wire;
int main(){
    State s;s.epoch.session=7;s.epoch.load=8;s.epoch.manifest[0]=1;s.revision=1;
    s.path.count=6;s.path.ids={0x4AF05BFE,0x2A690B1C,0x729B5F5C,0xEFB85693,0xB4A90731,0x11C160BD};s.open=true;
    uint8_t bytes[MaxBytes];const auto n=Encode(s,bytes,sizeof(bytes));assert(n==88);
    State d;assert(Decode(bytes,n,d)&&d.epoch==s.epoch&&d.open&&SamePath(d.path,s.path));
    for(size_t truncated=0;truncated<n;++truncated)assert(!Decode(bytes,truncated,d));
    assert(!Decode(bytes,n+1,d));bytes[6]=2;assert(!Decode(bytes,n,d));bytes[6]=1;
    bytes[7]=2;assert(!Decode(bytes,n,d));bytes[7]=1;
    assert(Decode(bytes,n,d)&&d.locked);bytes[7]=0;
    bytes[4]=1;assert(!Decode(bytes,n,d));bytes[4]=2; // Fail closed for old state-only protocol.
    bytes[5]=65;assert(!Decode(bytes,n,d));bytes[5]=6;
    bytes[64]=0;assert(!Decode(bytes,n,d));assert(Encode(s,bytes,sizeof(bytes))==n);
    assert(Decode(bytes,n,d));Receiver receiver;
    assert(receiver.Accept(9,d)==Result::Inactive);assert(receiver.Begin(9,s.epoch));
    assert(receiver.Accept(10,d)==Result::WrongHost);
    auto changed=d;changed.epoch.load++;assert(receiver.Accept(9,changed)==Result::WrongEpoch);
    changed=d;changed.epoch.manifest[31]=1;assert(receiver.Accept(9,changed)==Result::WrongEpoch);
    assert(receiver.Accept(9,d)==Result::Accepted);assert(receiver.Accept(9,d)==Result::Duplicate);
    changed=d;changed.locked=true;assert(receiver.Accept(9,changed)==Result::Conflict);
    changed=d;changed.open=false;assert(receiver.Accept(9,changed)==Result::Conflict);
    changed.revision=2;assert(receiver.Accept(9,changed)==Result::Accepted);
    assert(receiver.Accept(9,d)==Result::Stale);
    // Same leaf in a different parent is a separate authored door.
    changed.path.ids[3]++;changed.revision=1;assert(receiver.Accept(9,changed)==Result::Accepted);
    for(unsigned i=0;i<126;++i){changed.path.ids[3]++;assert(receiver.Accept(9,changed)==Result::Accepted);}
    changed.path.ids[3]++;assert(receiver.Accept(9,changed)==Result::Full);
    assert(!receiver.Begin(0,s.epoch));assert(receiver.Accept(9,d)==Result::Inactive);
    std::puts("door wire: malformed frames, full paths, host/epoch binding, duplicates and capacity PASS");
}
