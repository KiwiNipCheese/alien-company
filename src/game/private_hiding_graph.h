#pragma once
#include <cstdint>
#include <cstring>

// Caller owns the native CATHODE execution section.
// Factory 530950 returns TemporaryEntity, not CompositeInstance. Keep both
// original strong handles: the temporary is the native manager's lifecycle
// owner; its +24 composite is the only valid receiver for Child/561EF0.
// Besides the Hiding_logic graphs (89BAE737) the same lifetime holds the remote
// copy's private Character identity (Ripley_3P_v4 8585AE74, full_player_identity.cpp).
namespace aimp::private_hiding_graph {
constexpr uint32_t HidingLogicKey=0x89BAE737;
struct Lease {
    uintptr_t temporary=0, composite=0, manager=0, pool=0;
    uint32_t generation=0, temporaryId=0, compositeId=0, key=0;
    bool attempted=false, spawned=false, failed=false;
    bool closing=false, retired=false;
    // Set by an owner whose actions end with their actors alive (a Joe's pull-out): after the shutdown and
    // the manager removal, a node another native holder still references (a finished command kept by its
    // actor's request) is handed over after a grace instead of timing the retirement out.
    bool handOverHeld=false;
    uintptr_t ownerBody=0,ownerLocal=0;
    uint32_t ownerId=0,ownerLocalId=0;
    const char* reason="not_created";
};
struct Snapshot {
    bool created=false,closing=false,shutdownReturned=false,managerRemoved=false,retired=false,failed=false;
    uint32_t generation=0,ownerId=0,nodes=0,baseReturns=0,boxes=0,boxReturns=0,allocatorReturns=0;
    const char* reason="not_created";
};
enum class Retirement { Pending,Ready,Refused };
bool Install(uintptr_t base);
bool AdmitOwner(Lease&);
bool RearmIfRetired(Lease&);
// The graph cannot be proven gone, or its world is: nothing of it is read, released or freed any more (it leaks), and the lease starts
// again as a new one. False: a native call on it runs, ask again.
bool Abandon(Lease&,const char* owner);
// Private temporaries of this world that were abandoned (handles, still counted by us, so the allocations stay readable): a joining
// friend's image leaves them out as it does the living ones (fresh_checkpoint.cpp).
void NoteAbandoned(uintptr_t temporary);
unsigned AbandonedTemporaries(uint32_t* out,unsigned capacity);
// Called by the existing sole equipment allocation-return hook after its
// original returns; never installs a second hook at 4BAA10.
void AllocationReturned(uintptr_t allocation,uintptr_t caller);
bool RetainedEntity(const Lease&,uintptr_t entity);
// The same for whichever private graph there is (also while it is being made).
bool AnyRetained(uintptr_t entity);
// Close ingress first, then capture the complete child ownership closure while
// every module-owned handle still exists. Caller releases its branch/Box
// handles only after this returns true; the adapter retains independent pins.
bool PrepareRetirement(Lease&,uintptr_t base,uint32_t generation);
Retirement Retire(Lease&,uintptr_t base,uint32_t generation);
// Shut down and removed; the final releases wait only for the dead copy owner's own
// destroy (its command request still references a command). The copy may be destroyed.
bool AwaitingOwnerRelease(const Lease&);
bool RetireReady(const Lease&);
Snapshot Read(const Lease&);
template<class Read> uint32_t Word(Read read,uintptr_t p) {
    uint32_t v=0; return p&&read(p,&v)?v:0;
}
template<class Read> bool Current(const Lease& s,uintptr_t base,uint32_t generation,Read read) {
    if(!s.spawned||s.failed||s.closing||s.retired||generation!=s.generation||!s.manager||!s.pool||
       Word(read,base+0x134EF40)!=s.manager||Word(read,base+0x134EF3C)!=s.pool)return false;
    const auto t=Word(read,s.temporary+12),c=Word(read,s.composite+12);
    return t&&c&&Word(read,t)==base+0xFC8024&&Word(read,c)==base+0xFE1D2C&&
        Word(read,t+12)==s.temporaryId&&Word(read,c+12)==s.compositeId&&
        Word(read,t+0x24)==s.composite&&Word(read,c+8)==s.temporary;
}
template<class Read> bool Create(Lease& s,uintptr_t base,uint32_t generation,Read read,uint32_t compositeKey=HidingLogicKey) {
    if(s.retired&&!RearmIfRetired(s))return false;
    // A lease never binds a second composite type (an unset key is a Hiding_logic lease).
    if(s.attempted)return (s.key?s.key:HidingLogicKey)==compositeKey&&AdmitOwner(s)&&Current(s,base,generation,read);
    s.attempted=true;s.key=compositeKey;s.generation=generation;s.manager=Word(read,base+0x134EF40);s.pool=Word(read,base+0x134EF3C);
    auto fail=[&](const char* why){s.failed=true;s.reason=why;return false;};
    if(!base||!generation||!s.manager||!s.pool||!AdmitOwner(s))return fail("hiding_graph_native_context_missing");
    // 524B60 has no production hook. Its first six bytes and RET4 contract are
    // checked; no retail function body is overwritten.
    uint32_t signature=0;uint32_t tail=0;
    if(!read(base+0x524B60,&signature)||signature!=0x6AEC8B55u||
       !read(base+0x524DA2,&tail)||(tail&0xFFFFFFu)!=0x0004C2u)
        return fail("hiding_graph_spawn_signature_changed");
    using Factory=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*,const float*);
    using Assign=void*(__thiscall*)(void*,const void*);
    using Spawn=bool(__thiscall*)(void*,uintptr_t);
    const uint32_t key=compositeKey;
    const float matrix[12]={1,0,0,0,0,1,0,0,0,0,1,0};
    reinterpret_cast<Factory>(base+0x530950)(reinterpret_cast<void*>(s.manager),&s.temporary,&key,matrix);
    const auto t=Word(read,s.temporary+12);
    if(!t||Word(read,t)!=base+0xFC8024||!Word(read,s.temporary+4))
        return fail("hiding_graph_temporary_factory_readback_failed");
    s.temporaryId=Word(read,t+12);
    if(!s.temporaryId||s.temporaryId==Word(read,base+0x134E250)||Word(read,t+0x24)||Word(read,base+0x134EF40)!=s.manager||Word(read,base+0x134EF3C)!=s.pool)
        return fail("hiding_graph_temporary_lifetime_changed");
    // The native parameter is a by-value MemoryPtr. 524B60 consumes its own
    // reference; passing the adapter's sole handle would incorrectly debit it.
    uintptr_t argument=0;
    reinterpret_cast<Assign>(base+0x673C0)(&argument,&s.temporary);
    if(argument!=s.temporary)return fail("hiding_graph_spawn_reference_missing");
    const bool result=reinterpret_cast<Spawn>(base+0x524B60)(reinterpret_cast<void*>(s.manager),argument);
    argument=0; // Callee has already released that reference, even on failure.
    if(!result||Word(read,base+0x134EF40)!=s.manager||Word(read,base+0x134EF3C)!=s.pool||
       Word(read,s.temporary+12)!=t||Word(read,t)!=base+0xFC8024||Word(read,t+12)!=s.temporaryId)
        return fail("hiding_graph_native_spawn_failed");
    const uintptr_t composite=Word(read,t+0x24);const auto c=Word(read,composite+12);
    if(!c||Word(read,c)!=base+0xFE1D2C||Word(read,c+8)!=s.temporary||!Word(read,composite+4))
        return fail("hiding_graph_composite_binding_failed");
    reinterpret_cast<Assign>(base+0x673C0)(&s.composite,&composite);
    s.compositeId=Word(read,c+12);s.spawned=s.composite==composite&&s.compositeId;
    if(!Current(s,base,generation,read))return fail("hiding_graph_composite_readback_failed");
    s.reason="native_temporary_and_composite_bound";return true;
}
}
