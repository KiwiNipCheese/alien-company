#pragma once
#include "game/full_player_equipment.h"
#include <cstdint>

namespace aimp {
// This receipt is captured before native release changes the actor's vtable,
// request ID or recognition pointer. Never resolve a replacement to finish it.
struct FullPlayerRetirementReceipt {
    FullPlayerNativeContext owner{};
    uintptr_t world=0,manager=0,pool=0,input=0,recognition=0,service=0,profile=0,link=0;
    uintptr_t localProfile=0,localLink=0,localRecognition=0,localService=0,sharedInventory=0,sharedInputRoot=0;
    uint32_t leaf=0,parent=0;
    uint32_t localLeaf=0,localParent=0;
    uint64_t serial=0;
    bool bodyDestroyed=false,executorDestroyed=false,serviceDestroyed=false;
    bool inventoryReset=false,inputDestroyed=false;
};
enum class FullPlayerRetirementResult { Pending,Ready,Refused };
struct FullPlayerRetirementSnapshot {
    FullPlayerRetirementReceipt receipt{};
    bool installed=false,active=false,failed=false,ready=false,releaseReturned=false;
    uint32_t beganMs=0,completedMs=0;
    uint64_t consumedSerial=0;
    const char* reason="not_started";
};
bool FullPlayerRetirementInstall(uintptr_t base);
// Call after all native users have acknowledged input revocation, before the
// existing native destroy dispatch. Duplicate calls do not extend the deadline.
bool FullPlayerRetirementBegin(const FullPlayerNativeContext&,uintptr_t input,
                               uintptr_t recognition,uintptr_t service);
// After a refusal: true while it may still pass. The body must not be destroyed then (without a receipt no copy can follow); ask again.
bool FullPlayerRetirementBeginWaits();
const char* FullPlayerRetirementBeginRefusal();
void FullPlayerRetirementPhase(uintptr_t base,void* manager,unsigned mode);
FullPlayerRetirementSnapshot FullPlayerRetirementRead();
// Validates the frozen receipt against the module's completed native events;
// it never dereferences the destroyed body/service/recognition allocations.
bool FullPlayerRetirementProofCurrent(const FullPlayerRetirementReceipt&);
// Only for FullPlayerCopyStartOver: the receipt names contexts nobody will use again. False: a native destructor runs, ask again.
bool FullPlayerRetirementStartOver();
void FullPlayerRetirementTwinFail();   // twin only: the next copy's receipt fails once its body is gone
// Consumes one completed receipt only after every native borrower and retained
// graph/catalog proof has completed. It is not a general reset operation.
using FullPlayerRetirementBookkeeping=bool(*)(const FullPlayerRetirementReceipt&) noexcept;
// Synchronous bookkeeping only: no native calls, retirement calls or blocking
// work. Runs under CATHODE/execution exclusion; may take the copy frame lock.
// A false result leaves the completed receipt available for a later retry.
bool FullPlayerRetirementConsume(uint64_t serial,FullPlayerRetirementBookkeeping);
// A consumed same-world receipt admits another constructor. A changed load
// generation cannot reuse retained catalog definitions by pointer equality.
bool FullPlayerRetirementAllowsConstruction(uint32_t generation);
// The level replaced the own player inside the same world (game/player_swap.h): a consumed receipt names the player that
// stood beside the retired copy, and the next copy is built beside the new one. Nothing else of the world may differ.
// True: adopted, or no receipt of this world to adopt.
bool FullPlayerRetirementAdoptPlayer(uintptr_t local);
}
