// Pure protocol fixture for HKS1 (net/hiding_search_wire.h), the locker-search QTE relay.
#include "net/hiding_search_wire.h"
#include <cassert>
#include <cstdio>
namespace sw=aimp::hiding_search_wire;
namespace {
sw::Packet Search(){sw::Packet p;p.kind=sw::Kind::Search;p.load={11,12,13,14};p.source={15,16};p.target={17,18};
    p.serial=3;p.hidingRevision=40;p.sourceMs=0xfffffff0;p.alienIncarnation=9;p.resolved=2;p.phase=uint8_t(sw::Phase::Searching);
    p.alienPath.count=4;p.alienPath.ids[0]=0x4AF05BFE;p.alienPath.ids[1]=2;p.alienPath.ids[2]=3;p.alienPath.ids[3]=4;return p;}
sw::Packet Verdict(sw::Verdict v){auto p=Search();p.kind=sw::Kind::Verdict;p.phase=uint8_t(v);p.alienPath={};p.alienIncarnation=0;p.resolved=0;p.hidingRevision=0;return p;}
bool Same(const sw::Packet& a,const sw::Packet& b){return a.kind==b.kind&&a.load==b.load&&a.source==b.source&&a.target==b.target&&a.serial==b.serial&&
    a.hidingRevision==b.hidingRevision&&a.sourceMs==b.sourceMs&&a.alienIncarnation==b.alienIncarnation&&a.resolved==b.resolved&&a.phase==b.phase&&
    a.alienPath.count==b.alienPath.count&&a.alienPath.ids==b.alienPath.ids;}
void RoundTrip(const sw::Packet& p){uint8_t bytes[sw::MaxBytes+1]{};sw::Packet out;const auto n=sw::Encode(p,bytes,sizeof(bytes));
    assert(n==sw::Header+4*p.alienPath.count);assert(sw::Decode(bytes,n,out)&&Same(p,out));
    assert(!sw::Encode(p,bytes,n-1));for(unsigned length=0;length<n;++length)assert(!sw::Decode(bytes,length,out));
    assert(!sw::Decode(bytes,n+1,out));bytes[4]=2;assert(!sw::Decode(bytes,n,out));bytes[4]=1;bytes[80]=1;assert(!sw::Decode(bytes,n,out));}
}
int main(){
    auto p=Search();RoundTrip(p);p.phase=uint8_t(sw::Phase::Ended);p.resolved=p.serial;RoundTrip(p);
    for(auto v:{sw::Verdict::Started,sw::Verdict::Won,sw::Verdict::Failed,sw::Verdict::Refused})RoundTrip(Verdict(v));
    assert(sw::Final(sw::Verdict::Won)&&sw::Final(sw::Verdict::Failed)&&sw::Final(sw::Verdict::Refused)&&!sw::Final(sw::Verdict::Started)&&!sw::Final(sw::Verdict::None));
    uint8_t bytes[sw::MaxBytes]{};
    // A search names its searcher and the hide; it never settles a later serial.
    p=Search();p.alienPath.count=0;p.alienPath.ids[0]=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.alienIncarnation=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.hidingRevision=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.resolved=p.serial+1;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.phase=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));p.phase=3;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.serial=0;p.resolved=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.alienPath.count=sw::MaxPath+1;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Search();p.alienPath.ids[10]=7;assert(!sw::Encode(p,bytes,sizeof(bytes)));   // stray id past the count
    p=Search();p.load.host=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    // A verdict carries only the serial and what the hider's own graph decided.
    p=Verdict(sw::Verdict::Won);p.phase=0;assert(!sw::Encode(p,bytes,sizeof(bytes)));p.phase=5;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Verdict(sw::Verdict::Failed);p.resolved=1;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Verdict(sw::Verdict::Failed);p.alienIncarnation=1;assert(!sw::Encode(p,bytes,sizeof(bytes)));
    p=Verdict(sw::Verdict::Failed);p.kind=sw::Kind(3);assert(!sw::Encode(p,bytes,sizeof(bytes)));
    std::puts("hiding search wire: ok");return 0;
}
