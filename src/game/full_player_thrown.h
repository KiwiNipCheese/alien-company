#pragma once
#include <cstdint>
namespace aimp {
struct FullPlayerNativeContext;
namespace own_acts_wire {struct Act;}
bool FullPlayerThrownInstall(uintptr_t base);
bool FullPlayerThrownAvailable();
// Called by the sole native530950 graph hook, before native activation.
void FullPlayerThrownGraphCreated(uintptr_t caller,uintptr_t* root);
// Retained exact graph ancestry. No source/body pointer is carried on the wire.
bool FullPlayerThrownOwnedGraph(uintptr_t entity,FullPlayerNativeContext& owner);
// Returns the throwing character only for a retained exact graph/entity cause.
uintptr_t FullPlayerThrownDamageSource(uintptr_t cause);
// Resolve before an asynchronous native explosion query. True/source0 is an
// exact retained source whose actor lease was revoked, not an unknown source.
bool FullPlayerThrownSourcePair(uint32_t first,uint32_t second,FullPlayerNativeContext& owner,uintptr_t& source);
// The partner's throw without the copy's hand, script section's frame pass (own_acts.cpp): the same emitter, owned by the copy. why: what refused it.
bool FullPlayerThrownMake(const own_acts_wire::Act& act,const char*& why);
// Which throw of its owner (own_acts.h) the item of this pair is; remote: the partner's. 0: none of them, or not told.
uint32_t FullPlayerThrownSerial(uint32_t first,uint32_t second,bool& remote);
// Revokes admission, retains native active graphs until their cleanup callback.
void FullPlayerThrownClear();
// Call from the existing native equipment phase. Cancels only these exact
// pool entries through native3A10F0; no authored finished/explosion event.
bool FullPlayerThrownRetire(const FullPlayerNativeContext&);
bool FullPlayerThrownRetireReady();
void FullPlayerThrownForget();   // game/partner_leftovers.h
struct FullPlayerThrownSnapshot {
    bool available=false,failed=false;
    uint32_t created=0,retired=0,active=0,operandVisits=0,providerVisits=0;
    // Throw/place/drop refused on a stale presented-input frame (no session fault).
    uint32_t refused=0;
    // Read-only census of tracked creations (twin scenarios throw_*): remote = a
    // graph leased to the copy, local = this process's own player's. The last
    // throw's emitter arguments: the 3ADE20 start_position (matrix 3/7/11), its
    // velocity, the 3B5050 item key operand and when (GetTickCount).
    uint32_t createdRemote=0,createdLocal=0,placedRemote=0,placedLocal=0;
    struct Release {uint32_t serial=0,tick=0,key=0;float origin[3]{},velocity[3]{};};
    Release lastRemote{},lastLocal{};
    const char* reason="not_installed";
};
FullPlayerThrownSnapshot FullPlayerThrownRead();
// After a fault and FullPlayerThrownClear: throws are handled again once nothing of the old ones is left.
bool FullPlayerThrownRecover();
}
