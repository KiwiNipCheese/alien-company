#pragma once
#include "game/full_player_retirement.h"

namespace aimp {
// HostRetiredPeer: a host that keeps its world retires a dead copy whose peer
// is gone or never acknowledged (load_channel.cpp SuspendPeer): no revisions.
enum class FullPlayerDeathSealKind : uint8_t {None,HostAcknowledged,ClientSealed,OfflineNativeApplied,OfflineHostCaptured,HostRetiredPeer};
struct FullPlayerDeathSeal {
    FullPlayerDeathSealKind kind=FullPlayerDeathSealKind::None;
    uint64_t peer=0,epoch=0;
    uint32_t generation=0,revision[2]{},remoteLane=0;
};
// Native DEAD, authoritative outcome sealing, and actual
// destruction are separate receipts. Offline sealing never invents peer ACKs.
struct FullPlayerDeathRetirementSnapshot {
    FullPlayerNativeContext owner{};
    FullPlayerDeathSeal seal{};
    uintptr_t request=0,profile=0,link=0,recognition=0,service=0,manager=0,pool=0,world=0;
    uint32_t leaf=0,parent=0,completedMs=0,stableMs=0,visits=0,transitions=0,bodyReturns=0;
    uint64_t serial=0,consumedCoreSerial=0;
    uint64_t inputExitSerial=0;
    uint32_t inputExitedMs=0,inputNeutralMs=0,inputNeutralLease=0;
    // Quiet dead input ([net] death_rejoin): first stable DEAD, the input-entry count
    // watched since, and the native behaviour exits (307420) seen for the copy.
    uint64_t inputQuietEntry=0;
    uint32_t firstStableMs=0,inputQuietSinceMs=0,inputExitCalls=0,inputExitEligible=0,sealedMs=0;
    bool inputQuiet=false;
    bool installed=false,completed=false,stable=false,sealed=false,failed=false,dispatching=false,dispatched=false;
    const char* reason="not_observed";
};
bool FullPlayerDeathRetirementInstall(uintptr_t base);
FullPlayerDeathRetirementSnapshot FullPlayerDeathRetirementRead();
bool FullPlayerDeathRetirementSeal(const FullPlayerNativeContext&,const FullPlayerDeathSeal&);
// Caller still must retire every native borrower, final authoritative outcome,
// and input lease. Does not mutate health, stop a death request, or despawn.
bool FullPlayerDeathRetirementReady(const FullPlayerNativeContext&);
// The synchronous callback rechecks all existing borrower, neutral and spawn
// guards before the existing manager destroy. No snapshot lock crosses it.
using FullPlayerDeathRetirementDispatch=bool(*)(const FullPlayerNativeContext&,void*);
bool FullPlayerDeathRetirementTryDispatch(const FullPlayerNativeContext&,FullPlayerDeathRetirementDispatch,void*);
// Only the exact consumed core receipt may retire this proof. Never dereference
// the old body after destruction; retain diagnostics across consumption.
bool FullPlayerDeathRetirementConsumed(const FullPlayerRetirementReceipt&);
bool FullPlayerDeathRetirementStartOver();   // only for FullPlayerCopyStartOver; false: a death phase runs, ask again
// Read-only CATHODE -> death execution -> storage guard. Call before any
// catalog proof lock; no consumed core receipt bypasses an outstanding death.
bool FullPlayerDeathRetirementAllowsConstruction();
// Real input entry invalidates a retained native behavior-exit receipt.
void FullPlayerDeathRetirementInputEntered(uintptr_t service);
// Only true inside the later original stable-DEAD return that is completing
// this exact shutdown receipt. It never stands in for a282830 visit.
bool FullPlayerDeathRetirementInputExitCurrent(const FullPlayerNativeContext&,uintptr_t service,uint64_t serial);
// [net] death_rejoin: only true inside the stable-DEAD return that found the
// copy's input service unvisited (282830) since `entry` for the quiet interval.
// A dead player's behaviour never exits natively (a local death reloads), so
// this, not 307420, is what a host that keeps its world can observe.
bool FullPlayerDeathRetirementInputQuietCurrent(const FullPlayerNativeContext&,uintptr_t service,uint64_t entry);
// [net] death_rejoin: a sealed dead copy whose native death never started (a
// Joe's strangle leaves its paired break action current; the death phase never
// visits) for 10 s. Stalled: the death settling wait is over. TryDispatchUnstarted:
// after its input service was quiet for 1 s (lease neutralized), destroy it through
// the living-copy retirement; marks this receipt dispatched like TryDispatch.
bool FullPlayerDeathRetirementUnstartedStalled();
bool FullPlayerDeathRetirementTryDispatchUnstarted(const FullPlayerNativeContext&,FullPlayerDeathRetirementDispatch,void*);
// Inside the quiet receipt of an unstarted death: the body is still armed.
bool FullPlayerDeathRetirementQuietUnstarted();
}