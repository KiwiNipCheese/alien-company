#include "game/recorded_checkpoint.h"
#include <cassert>
#include <cstdio>
using namespace aimp;
load_wire::Identity Build(){load_wire::Identity id;for(auto* d:{&id.executable,&id.module,&id.archive,&id.checkpoint})d->fill(7);return id;}
std::vector<uint8_t> Save(){std::vector<uint8_t> data(2097152);std::memcpy(data.data(),"IAAC",4);load_wire::Put(data.data()+4,18,4);
    std::memcpy(data.data()+32,"Production\\Tech_Comms",22);data.back()=91;return data;}
recorded_checkpoint::Snapshot Sealed(){recorded_checkpoint::Snapshot s;auto original=Save();assert(s.Capture(Build(),original,42,3));
    original.back()=0;assert(s.bytes.back()==91);assert(s.Bind(1000,3)&&s.Seal(1000));return s;}
int main(){
    auto s=Sealed();load_wire::Identity actual;auto build=Build();build.checkpoint.fill(88);
    assert(s.Identity(42,3,build,actual)&&actual.checkpoint==Build().checkpoint);
    assert(!s.Identity(43,3,build,actual)&&!s.Identity(42,5,build,actual));build.module[0]^=1;assert(!s.Identity(42,3,build,actual));
    assert(!s.Arm(42,3,1001,4,2000)&&!s.Arm(42,3,1000,5,2000));assert(s.Arm(42,3,1000,4,2000));
    assert(!s.Capture(Build(),Save(),42,3)&&!s.Ready(42,4,1000)&&!s.Finish(42,4,1000,2001));
    auto output=Save();output.back()=0;const auto size=int(output.size());int result=0;
    assert(!s.Read(false,true,42,3,2002,output.data(),size,size,result)&&result==size&&output.back()==0&&!s.reads);
    assert(!s.Read(true,false,42,3,2002,output.data(),size,size,result)&&output.back()==0&&!s.reads);
    assert(s.Read(true,true,42,3,2003,output.data(),size,size,result)&&result==size&&output.back()==91&&s.delivered&&!s.finished);
    assert(!s.Finish(42,3,1000,2004)&&!s.Finish(43,4,1000,2004)&&!s.Finish(42,4,1001,2004));
    assert(s.Finish(42,4,1000,2004)&&s.Ready(42,4,1000)&&!s.Ready(42,5,1000));
    output.back()=0;assert(!s.Read(true,true,42,4,2005,output.data(),size,size,result)&&output.back()==0);
    for(unsigned fault=0;fault<7;++fault){s=Sealed();assert(s.Arm(42,3,1000,4,2000));output=Save();output.back()=0;
        const auto pid=fault==0?43:42,gen=fault==1?5:3,now=fault==2?67001:2001;
        assert(s.Read(true,true,pid,gen,now,fault==3?nullptr:output.data(),fault==4?size-1:size,fault==5?0:size,result));
        if(fault==6){assert(result==size);output.back()=0;assert(s.Read(true,true,42,3,2002,output.data(),size,size,result));}
        assert(result==-1&&s.failed&&output.back()==0&&!s.Finish(42,4,1000,2003));}
    s=Sealed();assert(s.Arm(42,3,1000,4,2000));s.CancelBeforeDispatch();assert(!s.requested&&s.Arm(42,3,1000,4,2100));
    assert(s.Read(true,true,42,4,2101,output.data(),size,size,result));s.CancelBeforeDispatch();assert(s.requested);
    assert(!s.Finish(42,4,1000,67101)&&s.failed);
    for(bool consumed:{false,true}){s=Sealed();assert(s.Arm(42,3,1000,4,2000));
        if(consumed)assert(s.Read(true,true,42,3,2001,output.data(),size,size,result));
        s.Abandon();assert(s.failed&&!s.requested&&!s.Ready(42,4,1000)&&s.delivered==consumed);
        output.back()=0;assert(!s.Read(true,true,42,4,2002,output.data(),size,size,result)&&output.back()==0);}
    std::puts("Recorded checkpoint: immutable native read, exact lease, original byte count, and independent WorldReady proof.");
}
