#include "game/npc_position_native.h"
#include "game/npc_position_roster.h"
#include <cassert>
#include <cstring>
#include <limits>
#include <unordered_map>
#include <cstdio>
using namespace aimp;
using namespace aimp::npc_position_native;
struct Fixture {
    static constexpr uint32_t base=0x400000,body=0x10000,entry=base+0x1307A48+0xB0;
    std::unordered_map<uintptr_t,uint32_t> memory;
    Authored authored{0xB360341C,0x8065D711,{6,{0x4AF05BFE,0x7560F209,0x6B437243,0x03B98110,0x1571CE30,0xB360341C}}};
    Fixture(){
        auto put=[&](uintptr_t a,uint32_t b){memory[a]=b;};
        put(base+0x1354678,0x1000);put(0x1000,0x2000);put(0x2008,3);put(0x200C,0x3000);
        for(unsigned i=0;i<3;++i){put(0x3000+i*8,0x4000+i*0x100);put(0x3004+i*8,i==0?100:(i==1?authored.parent:0xffffffff));}
        put(0x410C,0x5000);put(base+0xFE1D2C+12,base+0x561EF0);
        put(0x502C,0x6000);put(0x6008,1);put(0x600C,0x6100);put(0x6100,0x6200);put(0x620C,0x7000);
        const uint32_t nodes[]={0x7000,0x5000,0x8000,0x9000,0xA000,0xB000};
        for(unsigned i=0;i<6;++i){put(nodes[i],base+(i?0xFE1D2C:0xDD08D8));put(nodes[i]+12,authored.path.ids[5-i]);
            const uint32_t ref=i==5?0:0xC000+i*0x20;put(nodes[i]+8,ref);if(ref)put(ref+12,nodes[i+1]);}
        for(unsigned i=0;i<18;++i)put(base+0x1307A48+i*0xB0,0);
        put(entry,body);put(body,base+0xEF5D80);put(body+0x50,12);put(body+0x54,authored.leaf);put(body+0x58,authored.parent);
        put(body+0x64,0x20000);put(0x20004,2);put(body+0x7C8,0x22000);
        put(entry+12,0x23000);put(0x23010,0x24000);put(0x24000,base+0x1013974);
        put(body+0x34D8,0x25000);put(0x25000,base+0xEEDF24);put(0x2500C,body);put(0x25010,12);
        put(body+0x33C,6400);put(body+0x294,0);
        for(unsigned i=0;i<3;++i){PointWord(body+0x70+i*4,float(i+1));PointWord(0x24120+i*4,float(i+1));}
    }
    void PointWord(uintptr_t at,float value){uint32_t bits=0;std::memcpy(&bits,&value,4);memory[at]=bits;}
    bool Read(uintptr_t at,uint32_t* out){auto i=memory.find(at);if(i==memory.end())return false;*out=i->second;return true;}
    bool BindPath(entity_path::Path& out){return Bind(base,authored.leaf,authored.parent,&authored,1,[&](uintptr_t at,uint32_t* v){return Read(at,v);},out);}
    bool Capture(NpcPositionActor& out,uint32_t generation=2){return CaptureActor(base,entry,generation,&authored,1,[&](uintptr_t at,uint32_t* v){return Read(at,v);},out);}
};
int main(){
    unsigned cases=0;
    {Fixture f;entity_path::Path p;LogicalBinding b;
        assert(Bind(f.base,f.authored.leaf,f.authored.parent,&f.authored,1,[&](uintptr_t a,uint32_t* v){return f.Read(a,v);},p,&b));
        assert(b.entity==0x7000&&b.allocation==0x6200);
        f.memory[0x7000]=0;assert(!Bind(f.base,f.authored.leaf,f.authored.parent,&f.authored,1,[&](uintptr_t a,uint32_t* v){return f.Read(a,v);},p,&b));
        assert(!b.entity&&!b.allocation&&!p.count);++cases;}
    {Fixture f;NpcPositionActor a;assert(f.Capture(a));assert(a.id==12&&a.generation==2&&a.health==6400);
        assert(SamePath(a.path,f.authored.path)&&a.body==Fixture::body&&a.physics[2]==3&&!a.yawValid);++cases;}
    {Fixture f;entity_path::Path p;Authored ambiguous[]={f.authored,f.authored};
        assert(!Bind(f.base,f.authored.leaf,f.authored.parent,ambiguous,2,[&](uintptr_t a,uint32_t* v){return f.Read(a,v);},p));++cases;}
    {Fixture f;entity_path::Path p;f.memory[0x3014]=f.authored.parent;assert(!f.BindPath(p));++cases;}
    {Fixture f;entity_path::Path p;f.memory[0x6008]=2;f.memory[0x6104]=0x6200;assert(!f.BindPath(p));++cases;}
    {Fixture f;entity_path::Path p;f.memory[0xB008]=0xC000;assert(!f.BindPath(p));++cases;}
    {Fixture f;entity_path::Path p;f.memory[0x800C]=0x12345678;assert(!f.BindPath(p));++cases;}
    {Fixture f;entity_path::Path p;f.memory[0x6008]=513;assert(!f.BindPath(p));++cases;}
    {Fixture f;entity_path::Path p;f.memory[0x7000]=f.base+0xFC8024;assert(!f.BindPath(p));++cases;}
    {Fixture f;entity_path::Path p;unsigned times=0;
        assert(!Bind(f.base,f.authored.leaf,f.authored.parent,&f.authored,1,[&](uintptr_t a,uint32_t* v){if(!f.Read(a,v))return false;if(a==0x410C&&++times==2)*v=0x9999;return true;},p));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[0x20004]=1;assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[f.body+0x58]=123;assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[f.base+0x1307A48+2*0xB0]=f.body;assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[f.base+0x1307A48+2*0xB0]=0x26000;f.memory[0x26050]=12;assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[0x2500C]=0x1234;assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[0x24000]=0x1234;assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.PointWord(f.body+0x70,std::numeric_limits<float>::quiet_NaN());assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;f.PointWord(0x24120,100001);assert(!f.Capture(a));++cases;}
    {Fixture f;NpcPositionActor a;assert(!f.Capture(a,0));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[f.body+0x33C]=0;f.memory[f.body+0x294]=0x01000000;assert(f.Capture(a)&&a.health==0&&a.paired);++cases;}
    {Fixture f;NpcPositionActor a;unsigned times=0;
        assert(!CaptureActor(f.base,f.entry,2,&f.authored,1,[&](uintptr_t at,uint32_t* v){if(!f.Read(at,v))return false;if(at==f.body+0x50&&++times==3)*v=99;return true;},a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[f.body+0x50]=21;f.memory[0x25010]=21;assert(f.Capture(a,3)&&a.id==21&&a.generation==3);++cases;}
    {Fixture f;entity_path::Path p;assert(Bind(f.base,f.authored.leaf,f.authored.parent,Roster().data,Roster().count,[&](uintptr_t a,uint32_t* v){return f.Read(a,v);},p));++cases;}
    {Fixture f;auto read=[&](uintptr_t a,uint32_t* v){return f.Read(a,v);};assert(!NativePlayer(f.base,read));
        f.memory[f.base+0x12F0C88]=0x30000;f.memory[0x30008]=0x31000;f.memory[0x31084]=1;f.memory[0x31080]=0x32000;f.memory[0x32000]=0x33000;
        assert(NativePlayer(f.base,read)==0x33000);f.memory[0x31084]=0;assert(!NativePlayer(f.base,read));++cases;}
    {Fixture f;NpcPositionActor a;f.PointWord(f.body+0x174,1.5f);assert(f.Capture(a)&&a.yawValid&&a.yaw==1.5f);++cases;}
    {Fixture f;NpcPositionActor a;f.PointWord(f.body+0x174,6.283185307f+.5f);assert(f.Capture(a)&&a.yawValid&&std::fabs(a.yaw-.5f)<.000001f);++cases;}
    {Fixture f;NpcPositionActor a;f.PointWord(f.body+0x174,-6.283185307f-.5f);assert(f.Capture(a)&&a.yawValid&&std::fabs(a.yaw+.5f)<.000001f);++cases;}
    for(float yaw:{std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity(),100001.0f}){
        Fixture f;NpcPositionActor a;f.PointWord(f.body+0x174,yaw);assert(f.Capture(a)&&!a.yawValid&&a.yaw==0&&a.physics[2]==3);++cases;
    }
    {Fixture f;NpcPositionActor a;f.PointWord(f.body+0x174,0);assert(f.Capture(a)&&a.yawValid&&a.yaw==0);++cases;}
    {Fixture f;NpcPositionActor a;f.PointWord(f.body+0x174,1.5f);bool yawRead=false;
        assert(!CaptureActor(f.base,f.entry,2,&f.authored,1,[&](uintptr_t at,uint32_t* v){if(!f.Read(at,v))return false;
            if(at==f.body+0x174)yawRead=true;if(yawRead&&at==f.body+0x50)*v=99;return true;},a));++cases;}
    // Roster-free identity: the script pair alone resolves the authored path,
    // for any generic species, the Alien included; players are never captured here.
    {Fixture f;entity_path::Path p;LogicalBinding b;auto read=[&](uintptr_t a,uint32_t* v){return f.Read(a,v);};
        assert(BindPair(f.base,f.authored.leaf,f.authored.parent,read,p,&b)&&SamePath(p,f.authored.path)&&b.entity==0x7000);
        assert(!BindPair(f.base,f.authored.leaf,f.authored.parent+1,read,p));           // unknown composite instance
        assert(!BindPair(f.base,f.authored.leaf+1,f.authored.parent,read,p));           // no such child leaf
        ++cases;}
    for(uint32_t kind:{1u,2u,3u,4u,9u}){Fixture f;f.memory[0x20004]=kind;f.memory[0x2001C]=0;NpcPositionActor a;
        assert(CaptureGeneric(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);},a));
        assert(a.kind==kind&&a.leaf==f.authored.leaf&&a.parent==f.authored.parent&&SamePath(a.path,f.authored.path));++cases;}
    for(uint32_t kind:{0u,10u}){Fixture f;f.memory[0x20004]=kind;f.memory[0x2001C]=0;NpcPositionActor a;
        assert(!CaptureGeneric(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);},a));++cases;}
    {Fixture f;f.memory[0x20004]=3;f.memory[0x2001C]=1;NpcPositionActor a;          // spec+1C: a player body
        assert(!CaptureGeneric(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);},a));
        f.memory[0x2001C]=0x01000000;assert(CaptureGeneric(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);},a)); // spec+1F alone is not a player
        f.memory.erase(0x2001C);assert(!CaptureGeneric(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);},a));++cases;}
    {Fixture f;NpcPositionActor a;f.memory[0x20004]=3;assert(!f.Capture(a));++cases;} // the historic roster capture stays Android-only
    {Fixture f;f.memory[0x2001C]=0;f.memory[f.body+0x7C8]=0;NpcPositionActor a;  // display character (named human): no entity link
        assert(CaptureGeneric(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);},a)&&!f.Capture(a));
        assert(!std::strcmp(CaptureRefusal(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);}),"captured"));
        f.memory[0x20004]=0;assert(!std::strcmp(CaptureRefusal(f.base,f.entry,2,[&](uintptr_t at,uint32_t* v){return f.Read(at,v);}),"kind_not_generic"));++cases;}
    std::printf("NPC native position: %u binder/lifecycle/observation checks passed. No native calls exercised.\n",cases);
    return 0;
}
