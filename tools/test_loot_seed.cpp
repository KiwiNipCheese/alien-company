// The loot seed policy (game/loot_seed_policy.h): the host's seed choice and the
// one-shot application armed for the coordinated load's native pool restore.
// The retail roll itself is emulated on a real dump by tools/snapshot/loot_roll_check.py.
#include "game/loot_seed_policy.h"
#include <cassert>
#include <cstdio>
#include <set>
using namespace aimp::loot_seed;
int main(){
    // Deterministic per barrier identity, never 0 (0 on the wire means "no seed"), and each
    // identity field changes it.
    const auto seed=Choose(0x1234567890ABCDEFULL,0x0FEDCBA987654321ULL,1);
    assert(seed&&seed==Choose(0x1234567890ABCDEFULL,0x0FEDCBA987654321ULL,1));
    assert(seed!=Choose(0x1234567890ABCDEEULL,0x0FEDCBA987654321ULL,1));
    assert(seed!=Choose(0x1234567890ABCDEFULL,0x0FEDCBA987654320ULL,1));
    assert(seed!=Choose(0x1234567890ABCDEFULL,0x0FEDCBA987654321ULL,2));
    // Distinct like a fresh time() seed per session, also for related or adjacent nonces
    // (LoadNonce is QPC ^ pid<<32 ^ serial<<16 | 1) that a linear mix would cancel.
    std::set<uint32_t> seen,adjacent,related;
    for(uint64_t n=1;n<=20000;++n){
        seen.insert(Choose(Mix(n)|1,Mix(~n)|1,1));adjacent.insert(Choose((n<<16)|1,(n<<17)|1,1));
        related.insert(Choose(n*0x9E3779B97F4A7C15ULL|1,n,1));}
    assert(seen.size()>=19998&&adjacent.size()>=19998&&related.size()>=19998&&!seen.count(0)&&!related.count(0));
    assert(Choose(0,0,0)); // even the degenerate identity yields a usable seed

    // Arm -> restore -> finish: exactly one write of the agreed seed, after the pool restore.
    Arm a;
    assert(!a.Begin(0,0,3,4,100)&&!a.Begin(7,0,3,5,100)&&!a.Begin(7,0,UINT32_MAX,0,100)&&!a.armed);
    assert(!a.Restore(100,0xAAAA)&&a.restores==1&&!a.applied); // unarmed: retail, nothing written
    assert(a.Begin(seed,0,3,4,1000)&&a.armed&&a.written==seed&&!a.applied&&a.restores==1);
    assert(a.Restore(1500,0x6AEA8DCC)&&a.applied&&a.previous==0x6AEA8DCC&&a.applications==1);
    assert(!a.Restore(1600,seed)&&a.applications==1&&a.restores==3); // a second restore never re-seeds
    assert(a.Finish(4)&&!a.armed&&a.applied&&!a.failed);
    assert(!a.Finish(4)); // nothing armed any more

    // The twin-only offset makes this endpoint disagree, as two PCs without the barrier seed would.
    Arm twin;assert(twin.Begin(seed,1,3,4,0)&&twin.written==seed+1&&twin.offset==1);
    assert(twin.Restore(10,0)&&twin.written==seed+1&&twin.Finish(4));

    // A load whose pool restore never ran reports it; WorldReady in another generation fails.
    Arm missing;assert(missing.Begin(seed,0,3,4,0)&&!missing.Finish(4)&&missing.failed);
    Arm moved;assert(moved.Begin(seed,0,3,4,0)&&moved.Restore(5,0)&&!moved.Finish(9)&&moved.failed);
    // An arm older than the native load deadline never seeds a later, unrelated restore.
    Arm stale;assert(stale.Begin(seed,0,3,4,0)&&!stale.Restore(ArmDeadlineMs+1,0)&&!stale.armed&&stale.failed&&!stale.applied);
    // Cancel before the restore; a cancel after it keeps the evidence.
    Arm cancel;assert(cancel.Begin(seed,0,3,4,0));cancel.Cancel("peer_left");assert(!cancel.armed&&cancel.failed&&!cancel.Restore(1,0));
    Arm late;assert(late.Begin(seed,0,3,4,0)&&late.Restore(1,0));late.Cancel("peer_left");assert(late.applied&&!late.failed);
    // A faulted native write is not an application.
    Arm fault;assert(fault.Begin(seed,0,3,4,0)&&fault.Restore(1,0));fault.Fault("native_pool_write_faulted");
    assert(!fault.applied&&fault.failed&&!fault.Finish(4));
    // Counters survive a new arm (status evidence across loads).
    Arm again;assert(again.Begin(seed,0,3,4,0)&&again.Restore(1,0)&&again.Finish(4)&&again.Begin(seed^1,0,4,5,2));
    assert(again.applications==1&&again.restores==1&&!again.applied&&again.seed==(seed^1));

    // Census digests: order and content sensitive, identical for identical pools.
    const uint8_t bag[16]={0xB6,0x57,0xAB,0xB2,5,0,5,0,0xBF,0xBA,0x9E,0x64,7,0,1,0};
    uint8_t other[16];for(unsigned i=0;i<16;++i)other[i]=bag[i];
    assert(Fnv(FnvBasis,bag,16)==Fnv(FnvBasis,other,16));other[4]=4;assert(Fnv(FnvBasis,bag,16)!=Fnv(FnvBasis,other,16));
    assert(FnvWord(FnvWord(FnvBasis,1),2)!=FnvWord(FnvWord(FnvBasis,2),1));
    std::puts("loot seed: host choice per barrier, one write after the pool restore, twin offset, deadline/cancel/fault, census digests PASS");
}
