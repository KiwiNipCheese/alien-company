#pragma once
#include <cstddef>
#include <cstdint>

// The GC item pool ("loot") on both PCs. Retail facts (AI.exe RVAs):
//
//   pool   world+0xA0, built once per process by 3B0BB0 (world init 3DA540 at
//          start-up): rng +0x5C18 = _time64(). The rng is never saved or restored.
//   save   3A4800 writes m_world_items (entity key -> item key, qty), the collected
//          keys, the bag m_items and the fill count; the checkpoint load restores
//          them in 3A4910 (game-state restore 1A44C0). Not the rng.
//   rolls  386AA0/386BB0 (two LCG draws, weighted by count) and 394960/3A4DE0
//          (probability against the time-decayed fill count). A GCIP_WorldPickup
//          reset restores its record without drawing; one without a record rolls
//          when its ItemDistributionRun fires after the load (fixed level order).
//          Containers and corpses roll when first opened (player order).
//   mode 3 every third GCIP trigger only, counted by the static 12AEAC4 that
//          lives as long as the process.
//
// A connected load therefore restores identical pool contents on both PCs, and
// only the rng (and that counter) differ. Both endpoints write the barrier's
// agreed seed into the rng and zero the counter right after the coordinated
// checkpoint restored the pool, so every load-time roll matches. Rolls that
// follow player actions (containers) still depend on each PC's own order.
namespace aimp::loot_seed {
constexpr uint32_t WorldGlobal=0x12F0C88,WorldPool=0xA0,PoolRestore=0x3A4910,ModeCounter=0x12AEAC4;
constexpr uint32_t PoolRng=0x5C18,PoolBag=0x5C10,PoolBagCount=0x5C14,PoolWorldItems=0x4578,PoolWorldItemCount=0x457C,
    PoolCollected=0x5580,PoolCollectedCount=0x5584,PoolFill=0x55B8;
constexpr unsigned BagMax=200,WorldItemMax=512,CollectedMax=512,BagBytes=8,WorldItemBytes=14,CollectedBytes=8;
// An arm older than the load barrier's native load deadline never applies.
constexpr uint32_t ArmDeadlineMs=120000;

// SplitMix64 finaliser; chained per input so related nonces never cancel.
inline uint64_t Mix(uint64_t z){
    z+=0x9E3779B97F4A7C15ULL;z=(z^(z>>30))*0xBF58476D1CE4E5B9ULL;z=(z^(z>>27))*0x94D049BB133111EBULL;return z^(z>>31);
}
// The host's seed for one load barrier, from that barrier's identity: random per
// session like retail's time() seed, never 0 (0 on the wire means "no seed").
inline uint32_t Choose(uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence){
    const uint64_t z=Mix(Mix(Mix(hostNonce)^clientNonce)^sequence);
    const uint32_t seed=uint32_t(z)^uint32_t(z>>32);return seed?seed:0x61266u;
}

// One agreed seed for the next native checkpoint pool restore (3A4910).
//   Begin    immediately before the coordinated CheckpointLoadSlot(slot).
//   Restore  the pool-restore hook, after the original: true once, when the
//            caller must write `written` into the rng and zero the counter.
//   Finish   the barrier's WorldReady: whether this load received the seed.
//   Cancel   any failure or reset before WorldReady.
struct Arm {
    uint32_t seed=0,offset=0,written=0,previous=0,generation=0,nextGeneration=0,armedAt=0,appliedAt=0;
    uint32_t restores=0,applications=0;
    bool armed=false,applied=false,failed=false;
    const char* reason="idle";
    bool Begin(uint32_t agreed,uint32_t twinOffset,uint32_t gen,uint32_t next,uint32_t now){
        if(!agreed||gen==UINT32_MAX||next!=gen+1)return false;
        const auto keepRestores=restores,keepApplications=applications;
        *this={};restores=keepRestores;applications=keepApplications;
        seed=agreed;offset=twinOffset;written=agreed+twinOffset;generation=gen;nextGeneration=next;armedAt=now;
        armed=true;reason="awaiting_native_pool_restore";return true;
    }
    bool Restore(uint32_t now,uint32_t rngBefore){
        ++restores;if(!armed||applied)return false;
        if(uint32_t(now-armedAt)>ArmDeadlineMs){armed=false;failed=true;reason="pool_restore_after_arm_deadline";return false;}
        previous=rngBefore;appliedAt=now;applied=true;++applications;reason="seed_written_after_pool_restore";return true;
    }
    void Fault(const char* why){applied=false;failed=true;reason=why;}
    bool Finish(uint32_t gen){
        if(!armed)return false;armed=false;
        if(gen!=nextGeneration&&gen!=generation){failed=true;reason="world_ready_generation_changed";return false;}
        if(!applied&&!failed){failed=true;reason="no_native_pool_restore_in_this_load";}
        return applied&&!failed;
    }
    void Cancel(const char* why){if(armed){armed=false;if(!applied){failed=true;reason=why;}}}
};

// Census digests (FNV-1a), identical on both PCs when their pools agree.
constexpr uint32_t FnvBasis=2166136261u;
inline uint32_t Fnv(uint32_t h,const void* data,size_t n){
    const auto* b=static_cast<const uint8_t*>(data);for(size_t i=0;i<n;++i){h^=b[i];h*=16777619u;}return h;
}
inline uint32_t FnvWord(uint32_t h,uint32_t v){return Fnv(h,&v,sizeof(v));}
}
