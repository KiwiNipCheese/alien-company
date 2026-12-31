#include "game/loot_seed.h"
#include "game/loot_seed_policy.h"
#include "game/pickup_native.h"
#include "game/pickup_catalog.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <vector>

namespace aimp {namespace {
namespace ls=loot_seed;
uintptr_t base=0;bool installed=false;
SRWLOCK lock=SRWLOCK_INIT;
ls::Arm arm; // guarded by lock
using Restore=void(__thiscall*)(void*);
Restore originalRestore=nullptr;
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Store(uintptr_t at,uint32_t value){if(!at)return false;__try{*reinterpret_cast<volatile uint32_t*>(at)=value;return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Signature(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t b[16]{};return n<=sizeof(b)&&Copy(base+rva,b,n)&&!std::memcmp(b,bytes,n);}
uintptr_t Pool(){const auto world=Word(base+ls::WorldGlobal);return world?Word(world+ls::WorldPool):0;}

// 3A4910 is the pool's checkpoint restore (thiscall, no arguments): reset
// 3A46A0, then the saved arrays and tuning. It never touches the rng, so the
// value written here is the first one any post-load roll draws from.
void __fastcall HookRestore(void* pool,void*){
    originalRestore(pool);
    const auto at=reinterpret_cast<uintptr_t>(pool);uint32_t before=0;
    AcquireSRWLockExclusive(&lock);
    bool write=at&&at==Pool()&&Copy(at+ls::PoolRng,&before,4)&&arm.Restore(GetTickCount(),before);
    if(write&&!(Store(at+ls::PoolRng,arm.written)&&Store(base+ls::ModeCounter,0))){arm.Fault("native_pool_write_faulted");write=false;}
    const auto seed=arm.seed,written=arm.written,offset=arm.offset;const char* reason=arm.reason;const bool armed=arm.armed;
    ReleaseSRWLockExclusive(&lock);
    if(write)AIMP_INFO("loot seed: pool restore %08X rng %08X -> %08X (agreed %08X, twin offset %u), mode-3 counter 0; thread=%lu",
        static_cast<unsigned>(at),before,written,seed,offset,GetCurrentThreadId());
    else if(armed)AIMP_WARN("loot seed: pool restore %08X left unseeded: %s",static_cast<unsigned>(at),reason);
}
struct Census {
    bool valid=false;uint32_t rng=0,fill=0,counter=0,bagEntries=0,bagTotal=0,bagDigest=ls::FnvBasis,worldItems=0,worldDigest=ls::FnvBasis,
        collected=0,collectedDigest=ls::FnvBasis,digest=ls::FnvBasis;
};
// Read-only, from whichever thread publishes status: a torn read during a
// load shows as a transient digest, never as a write.
Census ReadCensus(){
    Census c;const auto pool=Pool();if(!pool)return c;
    std::vector<uint8_t> buffer(size_t(ls::WorldItemMax)*ls::WorldItemBytes);uint8_t* rows=buffer.data();
    const auto bag=Word(pool+ls::PoolBag),items=Word(pool+ls::PoolWorldItems),collected=Word(pool+ls::PoolCollected);
    c.bagEntries=Word(pool+ls::PoolBagCount);c.worldItems=Word(pool+ls::PoolWorldItemCount);c.collected=Word(pool+ls::PoolCollectedCount);
    if(!Copy(pool+ls::PoolRng,&c.rng,4)||!Copy(pool+ls::PoolFill,&c.fill,4)||!Copy(base+ls::ModeCounter,&c.counter,4)||
       c.bagEntries>ls::BagMax||c.worldItems>ls::WorldItemMax||c.collected>ls::CollectedMax)return c;
    if(c.bagEntries&&!Copy(bag,rows,size_t(c.bagEntries)*ls::BagBytes))return c;
    for(uint32_t i=0;i<c.bagEntries;++i){uint16_t count=0;std::memcpy(&count,rows+i*ls::BagBytes+4,2);c.bagTotal+=count;}
    c.bagDigest=ls::Fnv(ls::FnvWord(ls::FnvBasis,c.bagEntries),rows,size_t(c.bagEntries)*ls::BagBytes);
    if(c.worldItems&&!Copy(items,rows,size_t(c.worldItems)*ls::WorldItemBytes))return c;
    c.worldDigest=ls::Fnv(ls::FnvWord(ls::FnvBasis,c.worldItems),rows,size_t(c.worldItems)*ls::WorldItemBytes);
    if(c.collected&&!Copy(collected,rows,size_t(c.collected)*ls::CollectedBytes))return c;
    c.collectedDigest=ls::Fnv(ls::FnvWord(ls::FnvBasis,c.collected),rows,size_t(c.collected)*ls::CollectedBytes);
    c.digest=ls::FnvWord(ls::FnvWord(ls::FnvWord(ls::FnvBasis,c.bagDigest),c.worldDigest),c.collectedDigest);
    c.valid=true;return c;
}
}

uint32_t LootSeedTwinOffset(){return twin::Active()?static_cast<uint32_t>(Config::Get().debugLootSeedOffset):0u;}

bool LootSeedInstall(uintptr_t image){
    static bool attempted=false;
    if(installed)return base==image;if(!image||attempted)return false;attempted=true;base=image;
    // The hook site, and the retail rng/counter the hook writes: the seed store
    // in the pool constructor, an LCG draw, and both mode-3 counter accesses.
    const uint8_t restore[]={0x51,0x56,0x8B,0xF1,0xE8,0x87,0xFD,0xFF,0xFF};
    const uint8_t seedStore[]={0xC7,0x83,0x18,0x5C,0x00,0x00,0x66,0x12,0x06,0x00};
    const uint8_t draw[]={0x8B,0x81,0x18,0x5C,0x00,0x00,0x69,0xC0,0xFD,0x43,0x03,0x00};
    const uint8_t counterLoad[]={0xA1},counterStore[]={0x89,0x15};
    if(!Signature(ls::PoolRestore,restore,sizeof(restore))||!Signature(0x3B0C16,seedStore,sizeof(seedStore))||
       !Signature(0x386AB5,draw,sizeof(draw))||!Signature(0x1CD470,counterLoad,1)||!Signature(0x1CD47F,counterStore,2)||
       Word(base+0x1CD471)!=base+ls::ModeCounter||Word(base+0x1CD481)!=base+ls::ModeCounter){
        AIMP_WARN("loot seed: signature mismatch; pool restore hook not installed (load-time loot rolls stay per PC)");return false;}
    installed=HookFunction(reinterpret_cast<void*>(base+ls::PoolRestore),reinterpret_cast<void*>(&HookRestore),
        reinterpret_cast<void**>(&originalRestore));
    AIMP_INFO("loot seed: pool restore hook %s at RVA %X (rng +%X, mode-3 counter RVA %X)",installed?"installed":"FAILED",
        ls::PoolRestore,ls::PoolRng,ls::ModeCounter);
    return installed;
}
bool LootSeedAvailable(){return installed;}
bool LootSeedArm(uint32_t seed,uint32_t generation,uint32_t nextGeneration){
    if(!installed)return false;const auto offset=LootSeedTwinOffset();
    AcquireSRWLockExclusive(&lock);const bool okay=arm.Begin(seed,offset,generation,nextGeneration,GetTickCount());ReleaseSRWLockExclusive(&lock);
    if(okay&&offset)AIMP_WARN("loot seed: twin offset %u: this endpoint writes %08X instead of the agreed %08X",offset,seed+offset,seed);
    return okay;
}
bool LootSeedFinish(uint32_t generation){
    AcquireSRWLockExclusive(&lock);const bool okay=arm.Finish(generation);ReleaseSRWLockExclusive(&lock);return okay;
}
void LootSeedCancel(const char* reason){AcquireSRWLockExclusive(&lock);arm.Cancel(reason);ReleaseSRWLockExclusive(&lock);}
LootSeedSnapshot LootSeedRead(){
    AcquireSRWLockShared(&lock);LootSeedSnapshot s;s.installed=installed;s.armed=arm.armed;s.applied=arm.applied;s.failed=arm.failed;
    s.seed=arm.seed;s.offset=arm.offset;s.written=arm.written;s.previous=arm.previous;s.generation=arm.generation;
    s.nextGeneration=arm.nextGeneration;s.restores=arm.restores;s.applications=arm.applications;s.reason=arm.reason;
    ReleaseSRWLockShared(&lock);return s;
}
const char* LootSeedTwinNone(){const auto pool=Pool();if(!pool||Word(pool+ls::PoolBagCount)>ls::BagMax)return "loot_pool_unavailable";
    *reinterpret_cast<uint32_t*>(pool+ls::PoolBagCount)=0;return "loot_pool_empty";}
std::string LootSeedJson(){
    const auto s=LootSeedRead();const auto c=installed?ReadCensus():Census{};
    // Published once the pickup adapter has passed over the whole catalog since its arm, so
    // two endpoints never compare a partial first sweep (known 0 until then).
    PickupNativeCensusEntry sources[pickup_catalog::Capacity];unsigned sweeps=0;
    const unsigned count=PickupNativeCensus(sources,pickup_catalog::Count(),&sweeps);
    unsigned known=0;uint32_t digest=ls::FnvBasis;std::string items;
    for(unsigned i=0;i<count&&sweeps;++i){if(!sources[i].known)continue;++known;
        digest=ls::FnvWord(ls::FnvWord(ls::FnvWord(digest,i),sources[i].key),sources[i].quantity);
        char row[40];std::snprintf(row,sizeof(row),"%s%u:%08X:%u",items.empty()?"":",",i,sources[i].key,sources[i].quantity);items+=row;}
    const auto bit=[](bool v){return v?"true":"false";};char out[1024];
    std::snprintf(out,sizeof(out),"{\"installed\":%s,\"armed\":%s,\"applied\":%s,\"failed\":%s,\"reason\":\"%s\",\"seed\":%u,\"offset\":%u,"
        "\"written\":%u,\"previous\":%u,\"generation\":%u,\"nextGeneration\":%u,\"restores\":%u,\"applications\":%u,"
        "\"pool\":{\"valid\":%s,\"rng\":%u,\"fill\":%u,\"modeCounter\":%u,\"bagEntries\":%u,\"bagTotal\":%u,\"bagDigest\":\"%08X\","
        "\"worldItems\":%u,\"worldItemsDigest\":\"%08X\",\"collected\":%u,\"collectedDigest\":\"%08X\",\"digest\":\"%08X\"},"
        "\"sources\":{\"sweeps\":%u,\"known\":%u,\"digest\":\"%08X\",\"items\":\"",
        bit(s.installed),bit(s.armed),bit(s.applied),bit(s.failed),s.reason,s.seed,s.offset,s.written,s.previous,s.generation,
        s.nextGeneration,s.restores,s.applications,bit(c.valid),c.rng,c.fill,c.counter,c.bagEntries,c.bagTotal,c.bagDigest,
        c.worldItems,c.worldDigest,c.collected,c.collectedDigest,c.digest,sweeps,known,digest);
    return std::string(out)+items+"\"}}";
}
}
