#pragma once
#include "game/full_player_catalog_lifetime.h"
#include <sstream>
#include <string>
namespace aimp {
// Pure snapshot formatting. These are retained receipts, never an admission API.
inline std::string CatalogLifetimeDiagnostics(const FullPlayerCatalogLifetimeSnapshot& s){
    std::ostringstream o;o<<std::boolalpha;
    o<<"{\"installed\":"<<s.installed<<",\"observed\":"<<s.observed<<",\"loaded\":"<<s.loaded
     <<",\"failed\":"<<s.failed<<",\"catalog\":"<<s.catalog<<",\"generation\":"<<s.generation
     <<",\"constructor\":"<<s.constructor<<",\"transcriptCurrent\":"<<s.transcriptCurrent
     <<",\"retainedAllocations\":"<<s.retainedAllocations<<",\"borrowedDefinitions\":"<<s.borrowedDefinitions
     <<",\"resetInvocations\":"<<s.resetInvocations<<",\"resetReturns\":"<<s.resetReturns<<",\"inflight\":"<<s.inflight
     <<",\"closureReceipt\":"<<s.dependencyClosureComplete<<",\"closureNodes\":"<<s.closureNodes
     <<",\"closureItems\":"<<s.closureItems<<",\"closureStrings\":"<<s.closureStrings
     <<",\"failedDependency\":"<<s.failedDependency<<",\"failedList\":"<<s.failedList
     <<",\"retiredSerial\":"<<s.preparingRetiredSerial<<",\"nextGeneration\":"<<s.preparingGeneration
     <<",\"loadCommitted\":"<<s.loadCommitted<<",\"catalogsReady\":"<<s.catalogsReady
     <<",\"reconstructed\":"<<s.reconstructed<<",\"constructionClaimed\":"<<s.constructionClaimed
     <<",\"privateUninitialized\":"<<s.privateUninitialized<<",\"initializedAfterLoad\":"<<s.initializedAfterLoad
     <<",\"retirementAdopted\":"<<s.retirementAdopted
     <<",\"rebindConsumed\":"<<s.rebindConsumed<<",\"state\":\""<<s.reason
     <<"\",\"preparation\":\""<<s.preparationReason<<"\",\"reservationCreated\":"<<s.reservationCreated
     <<",\"rootCurrent\":"<<s.rootCurrent<<",\"failedAllocation\":"<<s.failedAllocation
     <<",\"failedPool\":"<<s.failedPool<<",\"failedBytes\":"<<s.failedBytes
     <<",\"sharedCatalog\":"<<s.sharedCatalog<<",\"sharedObserved\":"<<s.sharedObserved
     <<",\"sharedLoaded\":"<<s.sharedLoaded<<",\"sharedFailed\":"<<s.sharedFailed
     <<",\"sharedConstructor\":"<<s.sharedConstructor<<",\"sharedRootCurrent\":"<<s.sharedRootCurrent
     <<",\"sharedTranscriptCurrent\":"<<s.sharedTranscriptCurrent<<",\"sharedState\":\""<<s.sharedReason<<"\"";
    o<<",\"constructorPools\":"<<s.constructorPools<<",\"allocationObservedPools\":"<<s.allocationObservedPools
     <<",\"sharedRootPoolOrigin\":\""<<s.sharedRootPoolOrigin<<"\",\"sharedRootPool\":"<<s.sharedRootPool
     <<",\"sharedRootPoolLifetime\":"<<s.sharedRootPoolLifetime<<",\"sharedRootPoolConstructorReturn\":"<<s.sharedRootPoolConstructorReturn
     <<",\"sharedRootAllocationObserved\":"<<s.sharedRootAllocationObserved<<",\"sharedRootArena\":"<<s.sharedRootArena
     <<",\"sharedRootRouter\":"<<s.sharedRootRouter;
    o<<",\"rootAllocationAttempted\":"<<s.rootAllocationAttempted<<",\"rootAllocationObserved\":"<<s.rootAllocationObserved
     <<",\"rootAllocationGeneration\":"<<s.rootAllocationGeneration<<",\"rootAllocationPool\":"<<s.rootAllocationPool
     <<",\"rootAllocationResult\":"<<s.rootAllocationResult<<",\"rootAllocationState\":\""<<s.rootAllocationReason<<"\"";
    const auto world=[&](const char* key,const FullPlayerCatalogWorldReadback& r){
        o<<",\""<<key<<"\":{\"attempted\":"<<r.attempted<<",\"complete\":"<<r.complete
         <<",\"atMs\":"<<r.atMs<<",\"generation\":"<<r.generation<<",\"expectedGeneration\":"<<r.expectedGeneration
         <<",\"local\":"<<r.local<<",\"localId\":"<<r.localId<<",\"profile\":"<<r.profile
         <<",\"profileKind\":"<<r.profileKind<<",\"reason\":\""<<r.reason<<"\"}";};
    world("worldReadback",s.worldReadback);world("firstWorldRefusal",s.firstWorldRefusal);o<<"}";return o.str();
}
}
