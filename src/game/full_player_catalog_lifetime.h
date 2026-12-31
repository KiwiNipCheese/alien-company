#pragma once
#include <cstdint>
#include "game/full_player_equipment.h"

namespace aimp {
struct FullPlayerCatalogWorldReadback {
    bool attempted=false,complete=false;
    uint32_t atMs=0,generation=0,expectedGeneration=0,localId=0,profileKind=0;
    uintptr_t local=0,profile=0;
    const char* reason="not_attempted";
};
// PREPARED ONLY. Native lifetime receipts, typed dependency closure and an exact
// consumed retirement permit one coordinated next-generation construction.
// The historical player/load latches are never cleared to create permission.
struct FullPlayerCatalogLifetimeSnapshot {
    bool installed=false,observed=false,loaded=false,failed=false,transcriptCurrent=false;
    bool dependencyClosureComplete=false,reuseAllowed=false;
    uintptr_t catalog=0;uint32_t generation=0,retainedAllocations=0,borrowedDefinitions=0;
    uint64_t constructor=0,resetInvocations=0,resetReturns=0,inflight=0;
    uint64_t preparingRetiredSerial=0;uint32_t preparingGeneration=0;
    const char* reason="catalog_not_observed";
    const char* preparationReason="not_requested";
    uint32_t closureNodes=0,closureItems=0,closureStrings=0,failedList=0;
    uintptr_t failedDependency=0;
    bool loadCommitted=false,catalogsReady=false,reconstructed=false,constructionClaimed=false,rebindConsumed=false;
    bool privateUninitialized=false,initializedAfterLoad=false,retirementAdopted=false;
    bool reservationCreated=false,rootCurrent=false,sharedObserved=false,sharedLoaded=false,sharedFailed=false;
    bool sharedRootCurrent=false,sharedTranscriptCurrent=false;
    uintptr_t sharedCatalog=0,failedAllocation=0,failedPool=0;uint32_t failedBytes=0;
    uint64_t sharedConstructor=0;const char* sharedReason="catalog_not_observed";
    uintptr_t sharedRootPool=0,sharedRootArena=0,sharedRootRouter=0;
    uint64_t sharedRootPoolLifetime=0,sharedRootPoolConstructorReturn=0,sharedRootAllocationObserved=0;
    uint32_t constructorPools=0,allocationObservedPools=0;const char* sharedRootPoolOrigin="not_observed";
    bool rootAllocationAttempted=false,rootAllocationObserved=false;uint32_t rootAllocationGeneration=0;
    uintptr_t rootAllocationPool=0,rootAllocationResult=0;const char* rootAllocationReason="not_observed";
    FullPlayerCatalogWorldReadback worldReadback,firstWorldRefusal;
};
struct FullPlayerCatalogLoadReservation {
    uint64_t retiredSerial=0,host=0,hostNonce=0,clientNonce=0;
    uint32_t loadSequence=0,oldGeneration=0,nextGeneration=0;
    uintptr_t privateCatalog=0,sharedCatalog=0;
};
bool FullPlayerCatalogLifetimeInstall(uintptr_t base);
// Zero selects the reserved catalog, or the exact last admissible attempt when
// preparation failed before creating a reservation. This grants no load rights.
FullPlayerCatalogLifetimeSnapshot FullPlayerCatalogLifetimeRead(uintptr_t catalog=0);
// Reserve exactly current+1 after complete typed closure and consumed native
// retirement. Unknown classes/edges, incomplete roots or live borrowers refuse.
bool FullPlayerCatalogLifetimePrepareLoad(const FullPlayerCatalogLoadReservation&);
void FullPlayerCatalogLifetimeCancelLoad(const FullPlayerCatalogLoadReservation&);
// Exact native load boundary: succeeds once, before the sole checkpoint call.
bool FullPlayerCatalogLifetimeCommitLoad(const FullPlayerCatalogLoadReservation&);
// Reserved for two loads (the friend's own switch, then the host's image) and the first world is kept: it is this generation now.
bool FullPlayerCatalogLifetimeKeepFirst(const FullPlayerCatalogLoadReservation&);
// Called after actual WorldReady/current generation under the existing native
// phase. May reconstruct ONLY after complete original bulk-reset returns retire
// all private allocations; otherwise it validates the unchanged full closure.
bool FullPlayerCatalogLifetimeFinishLoad(const FullPlayerCatalogLoadReservation&);
void FullPlayerCatalogLifetimePhase(uintptr_t base,void* manager,unsigned mode);
bool FullPlayerCatalogLifetimeConstructionReady(uint64_t retiredSerial,uint32_t generation);
// One factory attempt, before frame-lock acquisition. Failure does not refund.
bool FullPlayerCatalogLifetimeClaimConstruction(uint64_t retiredSerial,uint32_t generation,uint32_t id,const uint32_t pair[2]);
using FullPlayerCatalogRebindBookkeeping=bool(*)(uint64_t retiredSerial,uintptr_t privateCatalog,const FullPlayerNativeContext&) noexcept;
// Exact physically admitted copy readback plus atomic bookkeeping. Callback is
// synchronous pure bookkeeping under CATHODE/proof fence: no native calls or
// recursion into this API. It may take equipment/frame locks in that order.
bool FullPlayerCatalogLifetimeRebind(uint64_t retiredSerial,const FullPlayerNativeContext&,FullPlayerCatalogRebindBookkeeping);
// Failed-before-baseline cleanup only. Exact claimed native copy and complete
// new closure are required, but no physical/gameplay admission is asserted.
bool FullPlayerCatalogLifetimeAdoptRetirement(uint64_t retiredSerial,const FullPlayerNativeContext&,FullPlayerCatalogRebindBookkeeping);
// The condition that refused the last of these two; "" when their callback did.
const char* FullPlayerCatalogLifetimeRebindRefusal();
// The one copy this catalog was made for goes without ever taking it over (its equipment never came up). The catalog stays the new
// world's, unused; only its one use is spent, so that the next load can be reserved.
bool FullPlayerCatalogLifetimeLeave(uint64_t retiredSerial,uint32_t generation);
// Forgets every reservation, as in a process that never had a copy. Only for FullPlayerCopyStartOver: the caller uses another static
// catalog from now on, and the old one is never touched again. False: a native catalog call runs, ask again.
bool FullPlayerCatalogLifetimeStartOver();
// The catalogs were carried (or are being carried) into this generation or a later one, for a copy not built yet.
bool FullPlayerCatalogLifetimeReservedFor(uint32_t generation);
// Pure TLS check, valid only inside the synchronous Rebind callback. Allows
// equipment/held bookkeeping to prove its authority without taking proofLock
// recursively or trusting a caller-supplied boolean/receipt copy.
bool FullPlayerCatalogLifetimeRebindScope(uint64_t retiredSerial,uintptr_t privateCatalog,const FullPlayerNativeContext&);
bool FullPlayerCatalogLifetimeRetirementScope(uint64_t retiredSerial,uintptr_t privateCatalog,const FullPlayerNativeContext&);
}
