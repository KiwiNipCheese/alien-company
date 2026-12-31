// Pure persistent codec checks. No native world operation is simulated or
// claimed by this fixture; the connected receiver has its own lifecycle test.
#include "net/world_record.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace aimp;
namespace wr=world_record;
wr::Row Tool(){wr::Row r;r.kind=wr::Kind::Tool;r.nativeExecuted=true;r.at=200;
    r.tool.kind=tool_wire::Kind::Commit;r.tool.load={11,12,13,14};r.tool.source={21,7};r.tool.target={22,7};
    r.tool.transaction=31;r.tool.sourceMs=105;r.tool.path=tool_catalog::Path(0,tool_catalog::Node::MechanismLock);return r;}
wr::Row Pickup(){wr::Row r;r.kind=wr::Kind::Pickup;r.nativeExecuted=true;r.at=60;r.initial=4;r.before=2;r.after=5;
    r.completedAt=30;r.equipmentAt=50;r.equipmentRevision=17;r.equipmentCount=5;
    r.pickup.kind=pickup_wire::Kind::Result;r.pickup.load={11,12,13,14};r.pickup.source={21,7};r.pickup.target={22,7};
    r.pickup.transaction=32;r.pickup.sourceMs=110;r.pickup.itemKey=41;r.pickup.requested=4;r.pickup.granted=3;r.pickup.remaining=1;
    for(const auto& entry:pickup_catalog::Entries())if(!entry.spawner){r.pickup.path=entry.path;break;}return r;}
std::vector<uint8_t> Encode(const wr::Row& row){std::vector<uint8_t> bytes(wr::MaxBytes);const auto size=wr::EncodeRow(row,bytes.data(),unsigned(bytes.size()));assert(size);bytes.resize(size);return bytes;}
void Header(){
    wr::Header h{123,7,0xfffffff0u,60000,2,0x1122334455667788ull};uint8_t b[wr::HeaderBytes]{};wr::Header decoded;
    assert(wr::EncodeHeader(h,b,true)==wr::HeaderBytes&&wr::DecodeHeader(b,decoded));
    assert(b[0]=='W'&&b[1]=='I'&&b[2]=='R'&&b[3]=='1'&&b[4]==1&&b[8]==123&&b[12]==7);
    assert(b[32]==0x88&&b[39]==0x11&&decoded.cookie==h.cookie&&decoded.start==h.start&&decoded.duration==h.duration&&decoded.rows==2);
    for(unsigned n=0;n<wr::HeaderBytes;++n)assert(!wr::DecodeHeader(b,n,decoded));assert(!wr::DecodeHeader(b,wr::HeaderBytes+1,decoded));
    for(unsigned at:{0u,4u,5u,6u,7u,20u}){b[at]^=1;assert(!wr::DecodeHeader(b,decoded));b[at]^=1;}
    assert(wr::EncodeHeader(h,b,false)&&!wr::DecodeHeader(b,decoded));
    h.rows=0;assert(wr::EncodeHeader(h,b,true)&&wr::DecodeHeader(b,decoded)&&!decoded.rows); // Empty sealed stream is valid, not activity coverage.
    h.duration=0;assert(!wr::EncodeHeader(h,b,true)&&wr::EncodeHeader(h,b,false));
    h.duration=wr::LimitMs;h.rows=wr::MaxRows;assert(wr::EncodeHeader(h,b,true));
    h.rows++;assert(!wr::EncodeHeader(h,b,true));h.rows=0;h.duration++;assert(!wr::EncodeHeader(h,b,true));
    h.duration=1;h.cookie=0;assert(!wr::EncodeHeader(h,b,true));h.cookie=1;h.process=0;assert(!wr::EncodeHeader(h,b,true));
    h.process=1;h.generation=0;assert(!wr::EncodeHeader(h,b,true));
}
void RowBytes(){
    for(auto row:{Tool(),Pickup()}){assert(wr::ValidRow(row,100,7));auto bytes=Encode(row);wr::Row decoded;
        assert(wr::DecodeRow(bytes.data(),unsigned(bytes.size()),decoded)&&wr::ValidRow(decoded,100,7));
        assert(decoded.at==row.at&&decoded.kind==row.kind&&decoded.nativeExecuted==row.nativeExecuted&&decoded.equipmentRevision==row.equipmentRevision);
        if(row.kind==wr::Kind::Tool)assert(tool_wire::Same(decoded.tool,row.tool));else assert(pickup_wire::SameRequest(decoded.pickup,row.pickup)&&decoded.pickup.granted==row.pickup.granted);
        for(unsigned n=0;n<bytes.size();++n)assert(!wr::DecodeRow(bytes.data(),n,decoded));
        bytes.push_back(0);assert(!wr::DecodeRow(bytes.data(),unsigned(bytes.size()),decoded));bytes.pop_back();
        for(unsigned at:{4u,5u,6u,36u,37u,38u,39u,wr::PrefixBytes+4,wr::PrefixBytes+7}){auto malformed=bytes;
            if(at==4||at==5)malformed[at]=255;else malformed[at]^=1;
            assert(!wr::DecodeRow(malformed.data(),unsigned(malformed.size()),decoded));}
        uint8_t small[wr::MaxBytes]{};for(unsigned capacity=0;capacity<bytes.size();++capacity)assert(!wr::EncodeRow(row,small,capacity));
        assert(!wr::ValidRow(row,100,6)&&!wr::ValidRow(row,100,0));
    }
    auto t=Tool();for(unsigned i=0;i<tool_catalog::Count();++i){t.tool.path=tool_catalog::Path(i,tool_catalog::Node::MechanismLock);assert(wr::ValidRow(t,100,7));}
    auto p=Pickup();for(const auto& entry:pickup_catalog::Entries()){p.pickup.path=entry.path;assert(wr::ValidRow(p,100,7));}
    p.pickup.path.ids[1]^=1;assert(!wr::ValidRow(p,100,7));
}
void ClocksAndProofs(){
    auto t=Tool();t.tool.sourceMs=100;t.at=5000;assert(wr::ValidRow(t,100,7));t.at=5001;assert(!wr::ValidRow(t,100,7));
    t=Tool();t.tool.sourceMs=99;assert(!wr::ValidRow(t,100,7));t.tool.sourceMs=301;assert(!wr::ValidRow(t,100,7));
    t=Tool();t.nativeExecuted=false;assert(!wr::ValidRow(t,100,7));t=Tool();t.tool.kind=tool_wire::Kind::Request;assert(!wr::ValidRow(t,100,7));
    for(unsigned field=0;field<7;++field){t=Tool();uint32_t* fields[]={&t.initial,&t.before,&t.after,&t.completedAt,&t.equipmentRevision,&t.equipmentCount,&t.equipmentAt};
        *fields[field]=1;assert(!wr::ValidRow(t,100,7));}
    auto p=Pickup();p.completedAt=9;assert(!wr::ValidRow(p,100,7));p=Pickup();p.equipmentAt=29;assert(!wr::ValidRow(p,100,7));
    p=Pickup();p.equipmentAt=61;assert(!wr::ValidRow(p,100,7));p=Pickup();p.completedAt=p.equipmentAt=p.at=5010;assert(wr::ValidRow(p,100,7));
    p.completedAt=p.equipmentAt=p.at=5011;assert(!wr::ValidRow(p,100,7));
    p=Pickup();p.pickup.source.generation=8;assert(!wr::ValidRow(p,100,7));p=Pickup();p.pickup.target.generation=8;assert(!wr::ValidRow(p,100,7));
    p=Pickup();p.equipmentRevision=0;assert(!wr::ValidRow(p,100,7));p=Pickup();p.equipmentCount=100001;assert(!wr::ValidRow(p,100,7));
    p=Pickup();p.initial=3;assert(!wr::ValidRow(p,100,7));p.initial=32768;assert(!wr::ValidRow(p,100,7));p=Pickup();p.before=6;assert(!wr::ValidRow(p,100,7));
    p=Pickup();++p.after;assert(!wr::ValidRow(p,100,7));p=Pickup();p.pickup.remaining=0;assert(!wr::ValidRow(p,100,7));
    p=Pickup();p.pickup.kind=pickup_wire::Kind::Permit;assert(!wr::ValidRow(p,100,7));
    p=Pickup();p.nativeExecuted=false;assert(!wr::ValidRow(p,100,7));
    p.pickup.granted=0;p.pickup.remaining=p.pickup.requested;p.before=p.after=0;assert(wr::ValidRow(p,100,7)); // Explicit refusal: no native Add claim.
    p.before=p.after=2;assert(!wr::ValidRow(p,100,7));p.nativeExecuted=true;assert(wr::ValidRow(p,100,7)); // Real zero-capacity call.
    p=Pickup();p.equipmentCount=0;assert(wr::ValidRow(p,100,7)); // Later captured count may follow real native consumption.
    t=Tool();p=Pickup();constexpr uint32_t start=0xfffffff0u;t.tool.sourceMs=start+5;t.at=20;p.pickup.sourceMs=start+10;
    assert(wr::ValidRow(t,start,7)&&wr::ValidRow(p,start,7));p.pickup.sourceMs=start-1;assert(!wr::ValidRow(p,start,7));
    p=Pickup();p.at=wr::LimitMs+1;assert(!wr::ValidRow(p,100,7));
}
int main(){Header();RowBytes();ClocksAndProofs();std::puts("world_record: WIR1 header, exact native proof shape, source clocks, catalogue paths and malformed record guards PASS");}
