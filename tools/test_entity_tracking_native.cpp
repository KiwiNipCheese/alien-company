#include "game/entity_tracking_native.h"
#include <cassert>
#include <cstdio>
#include <unordered_map>
using namespace aimp::entity_tracking_native;
struct Fixture {
    static constexpr uintptr_t base=0x400000,local=0x10000,remote=0x20000;
    std::unordered_map<uintptr_t,uint32_t> words;
    uint32_t generation=2;unsigned reads=0;
    Fixture(){
        words[base+0x12F0C88]=0x5000;words[0x5008]=0x6000;
        words[0x6084]=1;words[0x6080]=0x7000;words[0x7000]=local;
        for(unsigned i=0;i<Capacity;++i)words[base+RegistryRva+i*RegistryStride]=0;
        Body(local,10,0);Body(remote,19,0);
        words[base+RegistryRva]=local;words[base+RegistryRva+RegistryStride]=remote;
    }
    void Body(uintptr_t body,uint32_t id,uint32_t kind){
        words[body]=base+CharacterVtableRva;words[body+0x50]=id;
        words[body+0x64]=uint32_t(body+0x1000);words[body+0x1004]=kind;
        words[body+0x7C8]=uint32_t(body+0x2000);
    }
    bool Read(uintptr_t at,uint32_t* out){++reads;const auto it=words.find(at);if(it==words.end())return false;*out=it->second;return true;}
    bool CaptureNow(Snapshot& out){return Capture(base,[&](uintptr_t at,uint32_t* p){return Read(at,p);},[&](){return generation;},out);}
    bool CurrentNow(const Identity& actor){return Current(base,actor,[&](uintptr_t at,uint32_t* p){return Read(at,p);},[&](){return generation;});}
};
int main(){
    unsigned cases=0;
    {Fixture f;Snapshot s;assert(f.CaptureNow(s));assert(s.generation==2&&s.player==f.local&&s.count==2);
        assert(s.actors[1].id==19&&s.actors[1].body==f.remote&&f.CurrentNow(s.actors[1]));
        // A nearby second THE_PLAYER stays remote; there is no position-based
        // local-player selection and no heap or registry-capacity fallback.
        assert(s.actors[0].body==s.player&&s.actors[1].body!=s.player);assert(f.reads<200);++cases;}
    {Fixture f;Snapshot s;assert(f.CaptureNow(s));f.generation=3;assert(!f.CurrentNow(s.actors[1]));
        assert(f.CaptureNow(s)&&s.generation==3);++cases;}
    {Fixture f;Snapshot s;f.generation=0;assert(!f.CaptureNow(s)&&!s.count&&!s.player);++cases;}
    {Fixture f;Snapshot s;unsigned generationReads=0;
        assert(!Capture(f.base,[&](uintptr_t at,uint32_t* p){return f.Read(at,p);},[&](){return ++generationReads==1?2u:3u;},s));
        assert(!s.count);++cases;}
    {Fixture f;Snapshot s;assert(f.CaptureNow(s));f.words[f.base+RegistryRva+RegistryStride]=0x30000;
        f.Body(0x30000,20,2);assert(!f.CurrentNow(s.actors[1]));assert(f.CaptureNow(s)&&s.actors[1].id==20);++cases;}
    for(uintptr_t offset:{uintptr_t(0),uintptr_t(0x50),uintptr_t(0x64),uintptr_t(0x7C8),uintptr_t(0x1004)}){
        Fixture f;Snapshot s;assert(f.CaptureNow(s));++f.words[f.remote+offset];
        assert(!f.CurrentNow(s.actors[1]));++cases;
    }
    {Fixture f;Snapshot s;f.words[f.base+RegistryRva+2*RegistryStride]=f.remote;
        assert(!f.CaptureNow(s)&&!s.count);++cases;}
    {Fixture f;Snapshot s;f.Body(0x30000,19,2);f.words[f.base+RegistryRva+2*RegistryStride]=0x30000;
        assert(!f.CaptureNow(s));++cases;}
    {Fixture f;Snapshot s;f.words[f.local]=0;assert(!f.CaptureNow(s)&&!s.player);++cases;}
    {Fixture f;Snapshot s;f.words[0x6084]=0;assert(!f.CaptureNow(s)&&!s.player);++cases;}
    {Fixture f;Snapshot s;f.words[f.remote]=f.base+0x1234;assert(!f.CaptureNow(s));++cases;}
    {Fixture f;Snapshot s;f.words.erase(f.base+RegistryRva+17*RegistryStride);assert(!f.CaptureNow(s));++cases;}
    {Fixture f;Snapshot s;unsigned idReads=0;
        assert(!Capture(f.base,[&](uintptr_t at,uint32_t* p){if(!f.Read(at,p))return false;
            if(at==f.remote+0x50&&++idReads==2)*p=20;return true;},[&](){return f.generation;},s));
        assert(!s.count);++cases;}
    {Fixture f;Snapshot s;unsigned localReads=0;
        assert(!Capture(f.base,[&](uintptr_t at,uint32_t* p){if(!f.Read(at,p))return false;
            if(at==0x7000&&++localReads==2)*p=f.remote;return true;},[&](){return f.generation;},s));++cases;}
    {Fixture f;Snapshot s;f.words[f.base+RegistryRva+Capacity*RegistryStride]=0xBAD;
        assert(f.CaptureNow(s)&&s.count==2&&f.reads<160);++cases;}
    {Fixture f;Snapshot s;for(unsigned i=2;i<Capacity;++i){const auto body=uintptr_t(0x30000+i*0x3000);
            f.Body(body,20+i,i%4);f.words[f.base+RegistryRva+i*RegistryStride]=uint32_t(body);}
        assert(f.CaptureNow(s)&&s.count==Capacity&&f.reads<400);++cases;}
    {uintptr_t begin=0,end=0;
        assert(ScanIntersection(0x2000,0x4000,0x1000,0x10000000,begin,end)&&begin==0x2000&&end==0x4000);
        assert(ScanIntersection(0x2001,0x2800,0x2000,0x1000,begin,end)&&begin==0x2004&&end==0x2800);
        assert(ScanIntersection(0x2000,0x4000,0x3000,0x500,begin,end)&&begin==0x3000&&end==0x3500);
        assert(!ScanIntersection(0x2000,0x4000,0x4000,0x1000,begin,end)&&!begin&&!end);
        assert(!ScanIntersection(0x2001,0x2006,0x2000,0x1000,begin,end));
        assert(!ScanIntersection(1,100,std::numeric_limits<uintptr_t>::max()-1,8,begin,end));
        ++cases;}
    std::printf("Entity marker registry: %u bounded identity/generation/window cases; no native execution.\n",cases);
}
