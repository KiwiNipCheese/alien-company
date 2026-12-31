#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>

// PREPARED ONLY. Callers serialize this ledger; it makes no native calls.
// Native pool+74 is allocation accounting and is deliberately absent here.
namespace aimp::catalog_lifetime {
// MaxCatalogs: the shared catalogs of a process and every private one it abandoned (full_player_equipment.cpp CatalogStorages).
// MaxAllocations: one loaded catalog is about 7700 rows, and the shared and the partner's stand here together: 15392 of 16384 rows were seen in use. Rows are found through chains (Find), so that a pointer that is not here, nearly every PoolFree of the game, costs the same at any fill;
// until 0.10.27 it walked 4962 rows on average there.
constexpr unsigned MaxPools=64,MaxAllocations=32768,MaxCatalogs=48,MaxBorrows=1024;
enum class Operation : uint8_t { Construct,Initialize,Allocate,Free,Reset,Release };
enum class PoolOrigin : uint8_t { None,Constructor,FreshAllocationPending,FreshAllocationReturn };
struct PoolWitness {
    uintptr_t image=0,router=0,arena=0;uint32_t bytes=0,alignment=0,generation=0,member=0;
};
struct Ticket {uintptr_t pool=0;uint64_t constructor=0,invocation=0,invalidated=0;Operation operation=Operation::Allocate;};
struct Allocation {
    uintptr_t pointer=0,pool=0;uint32_t bytes=0;
    uint64_t constructor=0,reset=0,serial=0,catalog=0;
    bool alive=false,retained=false;
};
struct Pool {
    uintptr_t pointer=0;uint64_t constructor=0,constructed=0,invalidated=0;
    uint64_t resetInvoked=0,resetReturned=0,resetReturnOrder=0;
    uint64_t resets=0,returns=0,completedInvalidation=0;uint32_t inflight=0,invalidating=0;bool live=false;
    // constructor is the non-repeating lifetime token. Only Constructor origin
    // has an actual constructor return; a late startup observation never does.
    PoolOrigin origin=PoolOrigin::None;uint64_t allocationObserved=0;PoolWitness witness{};
};
struct Borrow {uint64_t catalog=0;Allocation allocation;};
struct Catalog {
    uintptr_t pointer=0;uint64_t constructor=0;uint32_t generation=0;
    bool loading=false,loaded=false,failed=false;
    const char* reason="catalog_not_observed";
    Allocation root{};uintptr_t staticModule=0;
    uintptr_t failedAllocation=0,failedPool=0;uint32_t failedBytes=0;
};
struct Ledger {
    std::array<Pool,MaxPools> pools{};
    std::array<Allocation,MaxAllocations> allocations{};
    std::array<Catalog,MaxCatalogs> catalogs{};
    std::array<Borrow,MaxBorrows> borrows{};
    uint64_t serial=0;unsigned borrowCount=0;bool failed=false;
    // Chains over `allocations`: number+1 of a row, 0 the end. spare: the rows given back; fresh: the rows never used begin here. used: rows in use.
    std::array<uint16_t,MaxAllocations> heads{},next{};uint16_t spare=0;unsigned fresh=0,used=0,purges=0;
    const char* reason="not_observed";

    uint64_t Next(){if(serial==std::numeric_limits<uint64_t>::max()){Fail("lifetime_serial_exhausted");return 0;}return ++serial;}
    void Fail(const char* why){if(!failed){failed=true;reason=why;}}
    Pool* FindPool(uintptr_t pointer,bool create=false){
        Pool* empty=nullptr;for(auto& p:pools){if(p.pointer==pointer&&pointer)return &p;if(!p.pointer&&!empty)empty=&p;}
        if(create&&pointer&&empty){empty->pointer=pointer;return empty;}
        if(create)Fail("native_pool_registry_full");return nullptr;
    }
    Allocation* Find(uintptr_t pointer,bool create=false){
        if(!pointer)return nullptr;auto& head=heads[Chain(pointer)];
        for(unsigned n=head;n;n=next[n-1])if(allocations[n-1].pointer==pointer)return &allocations[n-1];
        if(!create)return nullptr;
        if(!spare&&fresh==MaxAllocations)Purge();
        unsigned row=0;
        if(spare){row=spare-1u;spare=next[row];}
        else if(fresh<MaxAllocations)row=fresh++;
        else{Fail("catalog_allocation_registry_full");return nullptr;}
        allocations[row]={};allocations[row].pointer=pointer;next[row]=head;head=uint16_t(row+1);++used;return &allocations[row];
    }
    static unsigned Chain(uintptr_t pointer){return unsigned((uint32_t(pointer>>2)*2654435761u)>>17)&(MaxAllocations-1);}
    // Pins hold copies with their serial, so a row that is used again never matches an old one.
    void Drop(unsigned row){
        auto& a=allocations[row];if(!a.pointer)return;
        auto* link=&heads[Chain(a.pointer)];while(*link&&*link!=row+1)link=&next[*link-1u];
        if(*link)*link=next[row];
        a={};next[row]=spare;spare=uint16_t(row+1);--used;
    }
    // Before "full": rows that prove nothing any more, because their pool was reset or their catalog is gone or has failed.
    void Purge(){
        ++purges;
        for(unsigned i=0;i<MaxAllocations;++i){const auto& a=allocations[i];if(!a.pointer)continue;
            const auto* c=a.catalog?FindCatalog(a.catalog):nullptr;
            if(!Current(a)||(a.catalog&&(!c||(c->failed&&!c->loading)))){
                if(a.catalog)CatalogFail(a.catalog,"catalog_allocation_dropped_for_room");Drop(i);}}
    }
    // A catalog nobody will ever use again: its owner went on with another one. What it allocated stays allocated and needs no proof.
    void Abandon(uint64_t token){
        CatalogFail(token,"catalog_abandoned");DropBorrows(token);
        for(unsigned i=0;i<MaxAllocations;++i)if(allocations[i].pointer&&allocations[i].catalog==token)Drop(i);
    }
    // Only a complete typed traversal can drop loader scratch from the live transcript.
    bool SealClosure(uint64_t token,const std::array<bool,MaxAllocations>& visited){
        auto* c=FindCatalog(token);if(!c||!TranscriptCurrent(token))return false;
        for(unsigned i=0;i<allocations.size();++i){const auto& a=allocations[i];
            if(!a.pointer||a.catalog!=token||visited[i])continue;
            bool borrowed=false;for(unsigned n=0;n<borrowCount;++n)if(borrows[n].allocation.serial==a.serial){borrowed=true;break;}
            if(borrowed)continue;
            Drop(i);
        }
        return true;
    }
    Catalog* FindCatalog(uint64_t token){for(auto& c:catalogs)if(c.constructor==token&&token)return &c;return nullptr;}
    Catalog* FindCatalogPointer(uintptr_t pointer){for(auto& c:catalogs)if(c.pointer==pointer&&pointer)return &c;return nullptr;}
    void CatalogFail(uint64_t token,const char* why,uintptr_t pointer=0,uintptr_t pool=0,uint32_t bytes=0){
        if(auto* c=FindCatalog(token))if(!c->failed){c->failed=true;c->reason=why;
            c->failedAllocation=pointer;c->failedPool=pool;c->failedBytes=bytes;}}
    static bool InvalidatesPool(Operation op){return op==Operation::Construct||op==Operation::Initialize||op==Operation::Reset||op==Operation::Release;}
    void ReclaimCompletedInvalidation(const Pool& p){
        if(failed||p.invalidating||!p.completedInvalidation||p.completedInvalidation!=p.invalidated)return;
        for(unsigned i=0;i<allocations.size();++i)if(const auto& a=allocations[i];a.pointer&&a.pool==p.pointer&&a.constructor==p.constructor&&p.invalidated>a.reset){
            // Keep old Catalog/root and external value-copy pins invalid; an
            // emptied table must never make an old transcript current again.
            CatalogFail(a.catalog,"catalog_allocation_retired_by_native_pool");
            Drop(i);
        }
    }
    Ticket Begin(uintptr_t pointer,Operation operation,uintptr_t allocation=0){
        Ticket t;t.pool=pointer;t.operation=operation;
        auto* p=FindPool(pointer,InvalidatesPool(operation));if(!p)return t;
        t.invocation=Next();if(!t.invocation)return t;
        if(operation==Operation::Construct){
            // Invalidate before original constructor can reuse the same address.
            p->constructor=t.invocation;p->constructed=0;p->live=false;p->invalidated=t.invocation;
            p->origin=PoolOrigin::Constructor;p->allocationObserved=0;p->witness={};
        }
        // Unknown destructive entries still fence a later fresh-allocation
        // observation. Their completion alone never enrolls a pool or object.
        if(!p->constructor)p->constructor=t.invocation;
        t.constructor=p->constructor;t.invalidated=p->invalidated;
        if(p->inflight==UINT32_MAX){Fail("native_pool_inflight_overflow");t.invocation=0;return t;}
        ++p->inflight;
        if(InvalidatesPool(operation))++p->invalidating;
        if(operation==Operation::Initialize)p->invalidated=t.invocation;
        if(operation==Operation::Reset){p->invalidated=p->resetInvoked=t.invocation;++p->resets;}
        if(operation==Operation::Release){p->invalidated=t.invocation;p->live=false;}
        if(operation==Operation::Free)if(auto* a=Find(allocation)){
            if(a->retained){CatalogFail(a->catalog,"retained_catalog_allocation_free_began");a->alive=false;}
            else Drop(unsigned(a-allocations.data()));}      // loader scratch, given back: nothing asks for it again
        return t;
    }
    Ticket BeginFreshAllocation(uintptr_t pointer,const PoolWitness& witness){
        auto* p=FindPool(pointer,true);if(!p||failed||p->origin!=PoolOrigin::None||p->inflight||p->invalidating)return {};
        const auto lifetime=Next();if(!lifetime)return {};
        p->constructor=lifetime;p->constructed=0;p->invalidated=lifetime;p->live=false;
        p->resetInvoked=p->resetReturned=p->resetReturnOrder=p->completedInvalidation=0;
        p->origin=PoolOrigin::FreshAllocationPending;p->allocationObserved=0;p->witness=witness;
        return Begin(pointer,Operation::Allocate);
    }
    bool CompleteFreshAllocation(const Ticket& t){
        auto* p=FindPool(t.pool);
        if(!t.invocation||!p||failed||p->origin!=PoolOrigin::FreshAllocationPending||p->constructor!=t.constructor||
            p->invalidated!=t.invalidated||p->inflight||p->invalidating)return false;
        p->origin=PoolOrigin::FreshAllocationReturn;p->allocationObserved=t.invocation;p->live=true;return true;
    }
    bool End(const Ticket& t,bool nativeIdentity=true){
        if(!t.invocation)return false;auto* p=FindPool(t.pool);
        if(!p||p->constructor!=t.constructor||!p->inflight){Fail("native_pool_return_replaced");return false;}
        --p->inflight;
        if(InvalidatesPool(t.operation)){if(!p->invalidating){Fail("native_pool_invalidation_return_unmatched");return false;}--p->invalidating;}
        const auto returned=Next();if(!returned)return false;
        if(!nativeIdentity){p->live=false;Fail("native_pool_return_identity_changed");return false;}
        if(t.operation==Operation::Construct){p->constructed=t.invocation;p->live=true;}
        if(t.operation==Operation::Reset){
            ++p->returns;p->resetReturnOrder=returned;
            // An outer reset returning after a nested reset cannot overwrite
            // the latest reset invocation's completed identity.
            if(p->resetInvoked==t.invocation)p->resetReturned=t.invocation;
        }
        if((t.operation==Operation::Reset||t.operation==Operation::Release||t.operation==Operation::Initialize)&&p->invalidated==t.invocation)
            p->completedInvalidation=t.invocation;
        if(InvalidatesPool(t.operation))ReclaimCompletedInvalidation(*p);
        return !failed;
    }
    // Ordinary allocations do not invalidate other live allocations in this
    // pool. Free invalidates its exact allocation before the original call.
    // Only whole-pool operations prevent all existing receipt readbacks.
    bool PoolCurrent(const Pool& p)const{return !failed&&p.live&&p.constructor&&
        ((p.origin==PoolOrigin::Constructor&&p.constructed==p.constructor)||
         (p.origin==PoolOrigin::FreshAllocationReturn&&!p.constructed&&p.allocationObserved))&&!p.invalidating&&
        (!p.resetInvoked||p.resetReturned==p.resetInvoked);}
    bool ObserveAllocation(const Ticket& t,uintptr_t pointer,uint32_t bytes,uint64_t catalog){
        if(!pointer)return true;auto* p=FindPool(t.pool);auto* c=FindCatalog(catalog);
        if(!t.invocation||!p||p->constructor!=t.constructor||p->invalidated!=t.invalidated||!PoolCurrent(*p)||
           (catalog&&(!c||!c->loading||c->failed))||!bytes){
            CatalogFail(catalog,"allocation_without_complete_native_pool_receipt",pointer,t.pool,bytes);return false;}
        auto* a=Find(pointer,true);if(!a)return false;
        if(a->alive&&Current(*a)){CatalogFail(catalog,"allocation_address_still_owned");return false;}
        if(a->retained)CatalogFail(a->catalog,"retained_catalog_allocation_address_reused");
        const auto id=Next();if(!id)return false;
        *a={pointer,t.pool,bytes,t.constructor,p->invalidated,id,catalog,true,false};return true;
    }
    bool Current(const Allocation& a)const{
        if(!a.alive||!a.serial||failed)return false;
        for(const auto& p:pools)if(p.pointer==a.pool)return PoolCurrent(p)&&p.constructor==a.constructor&&p.invalidated==a.reset;
        return false;
    }
    bool Matches(const Allocation& pin){const auto* a=Find(pin.pointer);return a&&Current(*a)&&a->serial==pin.serial&&
        a->constructor==pin.constructor&&a->reset==pin.reset&&a->pool==pin.pool&&a->bytes==pin.bytes&&a->catalog==pin.catalog;}
    void DropBorrows(uint64_t token){unsigned kept=0;
        for(unsigned n=0;n<borrowCount;++n)if(borrows[n].catalog!=token)borrows[kept++]=borrows[n];
        for(unsigned n=kept;n<borrowCount;++n)borrows[n]={};borrowCount=kept;}
    uint64_t CatalogConstructed(uintptr_t pointer,uint32_t generation){
        Catalog* c=FindCatalogPointer(pointer);if(!c)for(auto& row:catalogs)if(!row.pointer){c=&row;break;}
        if(!c||!pointer){Fail("catalog_registry_invalid");return 0;}
        const auto token=Next();if(!token)return 0;
        if(c->constructor)DropBorrows(c->constructor);   // of the catalog that stood here before: about 13 a construction, they filled the table
        *c={pointer,token,generation,false,false,false,"catalog_constructor_returned"};return token;
    }
    bool PinRoot(uint64_t token,uintptr_t staticModule=0){
        auto* c=FindCatalog(token);if(!c)return false;
        if(staticModule){c->staticModule=staticModule;return true;}
        auto* a=Find(c->pointer);if(!a||a->catalog||a->bytes!=0xD0||!Current(*a))return false;
        a->catalog=token;a->retained=true;c->root=*a;return true;
    }
    bool RootCurrent(uint64_t token,uintptr_t module){auto* c=FindCatalog(token);return c&&
        ((c->staticModule&&c->staticModule==module)||(c->root.serial&&Matches(c->root)));}
    bool ResetRetired(const Allocation& a)const{
        // Complete bulk invalidation is proof even when the allocation address
        // has since been reused. A pool replacement without its original return
        // receipt is deliberately insufficient; no old memory is dereferenced.
        for(const auto& p:pools)if(p.pointer==a.pool)return !failed&&!p.invalidating&&p.constructor==a.constructor&&
            p.invalidated>a.reset&&p.completedInvalidation==p.invalidated;
        return false;
    }
    bool BeginLoad(uint64_t token){auto* c=FindCatalog(token);if(!c||c->failed||c->loading||c->loaded)return false;
        c->loading=true;c->reason="native_catalog_loading";return true;}
    void EndLoad(uint64_t token,bool nativeLoaded){auto* c=FindCatalog(token);if(!c)return;c->loading=false;
        if(!nativeLoaded)CatalogFail(token,"native_catalog_load_return_unproven");
        else if(!c->failed){
            for(auto& a:allocations)if(a.catalog==token&&a.alive){if(!Current(a)){CatalogFail(token,"catalog_load_allocation_invalidated");return;}a.retained=true;}
            c->loaded=true;c->reason="native_load_transcript_complete_dependency_schema_pending";}}
    bool Borrowed(uint64_t from,uintptr_t pointer){
        auto* c=FindCatalog(from);auto* a=Find(pointer);
        if(!c||!c->loading||c->failed||!a||!Current(*a)){CatalogFail(from,"shared_definition_allocation_not_observed");return false;}
        // The shared loader itself resolves earlier weapon entries while
        // constructing its Ammo rows. Those entries belong to this same live
        // load closure; they are not a borrow from an incomplete other catalog.
        if(a->catalog==from)return true;
        auto* origin=FindCatalog(a->catalog);if(!origin||!origin->loaded||origin->loading||origin->failed){CatalogFail(from,"shared_definition_loader_not_complete");return false;}
        for(unsigned n=0;n<borrowCount;++n)if(borrows[n].catalog==from&&borrows[n].allocation.serial==a->serial)return true;
        if(borrowCount==MaxBorrows){CatalogFail(from,"catalog_borrow_registry_full");return false;}
        borrows[borrowCount++]={from,*a};return true;
    }
    bool TranscriptCurrent(uint64_t token,std::array<uint64_t,MaxCatalogs>& path,unsigned depth){
        auto* c=FindCatalog(token);if(failed||!c||!c->loaded||c->loading||c->failed)return false;
        if(depth==path.size())return false;
        for(unsigned n=0;n<depth;++n)if(path[n]==token)return false;
        path[depth]=token;
        // This proves recorded allocation lifetimes only. It does NOT certify
        // that every heterogeneous field/borrow was captured by the transcript.
        for(const auto& a:allocations)if(a.catalog==token&&a.retained&&!Current(a))return false;
        for(unsigned n=0;n<borrowCount;++n)if(borrows[n].catalog==token){
            const auto* origin=FindCatalog(borrows[n].allocation.catalog);
            // A weapon object can survive in pool A while its owned strings
            // in pool B have been reset. A live top-level borrow is not enough:
            // preserve the complete observed origin transcript recursively.
            if(!origin||!Matches(borrows[n].allocation)||
               !TranscriptCurrent(origin->constructor,path,depth+1))return false;}
        return true;
    }
    bool TranscriptCurrent(uint64_t token){std::array<uint64_t,MaxCatalogs> path{};return TranscriptCurrent(token,path,0);}
};
static_assert((MaxAllocations&(MaxAllocations-1))==0&&MaxAllocations<=32768,"Chain gives 15 bits, a link holds 16");
}
