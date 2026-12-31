#include "game/remote_equipment.h"
#include <cassert>
#include <map>
using namespace aimp::remote_equipment;
struct Fixture {
    std::map<uintptr_t,uint32_t> m;
    Context c{0x400000,7,0x30000000,1,0x31000000};
    Actor a{0x30010000,10,0x31001000,0xabc,0xdef,7};
    Weapon w{0x32000000,0x32001000,0x32002000,0x345,0x678};
    uint32_t ctrl=0x33000000,local=0x33010000;
    unsigned calls=0;
    Fixture(){
        m[c.player]=m[a.body]=c.base+0xEF5D80;
        m[c.player+0x50]=c.playerId;m[c.player+0x7C8]=c.playerLink;
        m[a.body+0x50]=a.id;m[a.body+0x7C8]=a.link;
        m[a.body+0x54]=a.leaf;m[a.body+0x58]=a.parent;
        m[a.body+0x64]=0x34000000;m[0x34000004]=3;m[0x3400001C]=0x01000000;
        m[a.body+0x33C]=1000;m[a.body+0x294]=0;
        m[a.body+0x1100]=ctrl;m[ctrl+0x1528]=a.body;m[ctrl+0x152C]=0x34010000;
        m[ctrl+0x1500]=c.base+0xEF7228;m[local+0x1528]=c.player;m[local+0x152C]=0x34040000;
        m[c.player+0x1100]=local;m[c.player+0x31C]=0x34020000;m[c.player+0x3AD0]=0x34030000;
        for(unsigned i=0;i<18;++i)m[c.base+0x1307A48+i*0xB0]=i==0?c.player:i==17?a.body:0;
        m[w.allocation+12]=w.entity;m[w.allocation+4]=2;m[w.entity]=c.base+0xE23DD8;
        m[w.entity+0x14]=c.base+0xE23A40;m[w.entity+0x20]=w.native;
        m[w.entity+12]=w.leaf;m[w.entity+16]=0xAE3E939C;
        m[w.entity+8]=0x32003000;m[0x3200300C]=0x32004000;m[0x3200400C]=w.parent;m[0x32004008]=0;
        m[w.native+0x28]=0;m[w.native+0x48]=0;
        m[ctrl]=0;m[ctrl+0x1510]=0;m[ctrl+0xA0]=0;m[ctrl+0xA4]=0;
        m[c.base+0x12F0C88]=0x35000000;m[0x35000044]=0x35010000;
        m[0x35013BC0]=c.player;m[c.base+0x1359B44]=0x35020000;
    }
    bool read(uintptr_t at,uint32_t* out){auto it=m.find(at);if(it==m.end())return false;*out=it->second;return true;}
    Result run(bool attach=true,bool corruptLocal=false){return Apply(c,a,w,[&](auto at,auto* out){return read(at,out);},
        [&](uint32_t body,const uint32_t* pair,bool holstered){
            ++calls;assert(body==a.body&&pair[0]==w.leaf&&pair[1]==w.parent&&holstered);
            // Explicit adapter double; NOT evidence of native equipment.
            if(attach){m[ctrl]=w.native;m[w.native+0x28]=a.body;m[w.native+0x2C]=a.id;}
            if(corruptLocal)m[0x35013BC0]=a.body;
        });}
};
int main(){
    assert(Combine(0x4af05bfe,0x12345678)==0x72e69262);
    assert(Combine(0x4af05bfe,Combine(0x12345678,0x87654321))==0xa8529cca);
    {Fixture f;assert(f.run()==Result::Applied&&f.calls==1);assert(f.run()==Result::AlreadyOwned&&f.calls==1);}
    {Fixture f;assert(f.run(false)==Result::SubmittedNotApplied&&f.calls==1);}
    {Fixture f;assert(f.run(true,true)==Result::LocalStateChanged&&f.calls==1);}
    {Fixture f;f.m[f.ctrl+0x1510]=0xffffff00;assert(f.run()==Result::Applied);}
    for(unsigned fault=0;fault<15;++fault){Fixture f;
        switch(fault){
        case 0:++f.a.generation;break;
        case 1:++f.m[f.a.body+0x7C8];break;
        case 2:f.m[f.a.body+0x1100]=0;break;
        case 3:f.m[f.c.player+0x1100]=f.ctrl;break;
        case 4:f.m[f.w.native+0x28]=f.c.player;break;
        case 5:f.m[f.w.native+0x48]=11;break;
        case 6:f.m[f.ctrl]=f.w.native;break;
        case 7:f.m[f.ctrl+0x1510]=1;break;
        case 8:f.m[0x3400001C]|=1;break;
        case 9:f.m[f.c.base+0x1307A48+3*0xB0]=f.a.body;break;
        case 10:++f.m[f.w.allocation+12];break;
        case 11:f.m.erase(f.w.native+0x28);break;
        case 12:f.m[f.local+0x152C]=f.m[f.ctrl+0x152C];break;
        case 13:f.m[0x32004008]=0x32003000;break; // parent cycle
        case 14:++f.w.parent;break;
        }
        assert(f.run()!=Result::Applied&&f.calls==0);
    }
}
