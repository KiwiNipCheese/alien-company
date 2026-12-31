#pragma once
#include <cstdint>
namespace aimp {
struct FullPlayerNativeContext;
struct FullPlayerEquipmentState;
// Captured only around the real Health-item inventory use, after its native
// one-unit debit returns. Counts and equipment dependency describe BEFORE use.
struct FullPlayerHealEvent {
    uint32_t revision=0,sourceMs=0,itemKey=0,beforeCount=0;
    uint32_t equipmentRevision=0,afterTransitionRevision=0,recipeLevel=0;
};
inline bool FullPlayerHealValid(const FullPlayerHealEvent& e){return e.revision&&e.itemKey&&e.beforeCount&&
    e.beforeCount<=6&&e.equipmentRevision&&e.recipeLevel<=3;}
inline bool FullPlayerHealSame(const FullPlayerHealEvent& a,const FullPlayerHealEvent& b){return
    a.revision==b.revision&&a.sourceMs==b.sourceMs&&a.itemKey==b.itemKey&&a.beforeCount==b.beforeCount&&
    a.equipmentRevision==b.equipmentRevision&&a.afterTransitionRevision==b.afterTransitionRevision&&a.recipeLevel==b.recipeLevel;}
struct FullPlayerHealSnapshot {
    bool available=false,sourceEnabled=false,pending=false,failed=false;
    uint64_t peer=0,epoch=0;
    uint32_t generation=0,revision=0,appliedRevision=0,sourceCompletedRevision=0,sourceQueued=0;
    uint32_t beforeHealth=0,afterHealth=0,beforeCount=0,afterCount=0;
    uint32_t softFailures=0,sourceMissed=0;   // uses the copy could not repeat / this player's own that could not be recorded
    const char* reason="not_installed";
};
bool FullPlayerHealInstall(uintptr_t base);
bool FullPlayerHealAvailable();
// Explicit admitted source lifetime. Repeating the same enabled generation
// does not reset revisions or renew any source sample.
bool FullPlayerHealSourceBegin(uint32_t generation);
bool FullPlayerHealCaptureSource(FullPlayerHealEvent& out,FullPlayerEquipmentState* before=nullptr);
bool FullPlayerHealSourceAck(uint32_t revision);
uint32_t FullPlayerHealSourceCompletedRevision(uint32_t generation);
bool FullPlayerHealSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerHealEvent&,bool authoritative,uint32_t admittedAgeMs=0);
// A use that is not going to be repeated on the copy (it never was admitted): counted as done, so the owner's equipment and input
// behind it go on. Its next equipment carries the absolute count; with authority the copy still gets the health of the medkit.
void FullPlayerHealPassOver(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerHealEvent&,bool authoritative,const char* reason);
void FullPlayerHealTwinFail();   // twin only: the next use on the copy fails natively
// Called only inside the existing native equipment phase/CATHODE execution.
void FullPlayerHealPhase(const FullPlayerNativeContext&);
FullPlayerHealSnapshot FullPlayerHealRead();
void FullPlayerHealClear();
bool FullPlayerHealRetireReady();
// Sole health hook may admit only this exact scoped medical commit. This is a
// TLS/read-only predicate: no native calls, SRW acquisition or replacement body.
bool FullPlayerHealCommitAllowed(uintptr_t component,uint32_t health,uintptr_t caller);
// Existing sole UI hook delegates this exact private debit caller suppression.
bool FullPlayerHealSuppressUi(uintptr_t caller);
// The sole held-item activation hook keeps remote medikits inert until Phase
// invokes the complete native activation, including authored callbacks/drop.
bool FullPlayerHealActivationAllowed(uintptr_t inventory,uintptr_t item);
}
