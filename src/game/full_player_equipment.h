#pragma once
#include <cstddef>
#include <cstdint>
#include "game/full_player_held.h"
namespace aimp {
struct FullPlayerNativeContext {uintptr_t base=0,body=0,local=0,inventory=0;uint32_t generation=0,id=0,localId=0;};
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool requireAlive=true);
bool FullPlayerEquipmentInstall(uintptr_t base);
const char* FullPlayerEquipmentRequest();
void FullPlayerEquipmentPhase(uintptr_t base,void* manager,unsigned mode);
// Twin testbed only ([twin] equipment_nested_trigger_probe): before each due
// remote slot restore, run one native immediate trigger (530820) so the
// restore's first chance is the nested pass that once lost its GIVE.
void FullPlayerEquipmentSetNestedTriggerProbe(bool enabled);
void FullPlayerEquipmentSetHand(bool follows);   // [spawn] remote_hand (copy_hand.h)
uint32_t FullPlayerEquipmentOwnerDrawnAt();      // when its owner's newest looks began to show something in the hand; 0: nothing is
constexpr unsigned FullPlayerEquipmentReserveKinds=32;
constexpr unsigned FullPlayerEquipmentMaterialKinds=16;
constexpr unsigned FullPlayerEquipmentReceiptHistory=128;
// Native restore slots include smaller, non-firearm objects. Melee (2) and
// motion tracker (6) have no firearm clip, ammo-kind or staged-round fields.
inline constexpr bool FullPlayerEquipmentUsesAmmo(unsigned slot){return slot<7&&slot!=2&&slot!=6;}
struct FullPlayerEquipmentReserve {uint32_t itemKey=0,weaponKey=0,kind=0,count=0;};
struct FullPlayerEquipmentMaterial {uint32_t itemKey=0,count=0;};
// Slots0..6 are the retail inventory restore families. Reserves are complete,
// sorted catalog Ammo identities, including zero counts and inactive variants.
// Counts include weapon-staged rounds, exclude clips, and follow the same input
// dependency as native clip correction (never replayed as additive grants).
struct FullPlayerEquipmentState {
    uint32_t revision=0,capturedMs=0,afterTransitionRevision=0,afterMedicalRevision=0;
    uint8_t presentMask=0,selected=10,enabled=0;
    uint32_t ammo[7]{};
    uint32_t ammoKind[7]{};
    uint8_t reserveCount=0;
    FullPlayerEquipmentReserve reserves[FullPlayerEquipmentReserveKinds]{};
    uint8_t materialCount=0;
    FullPlayerEquipmentMaterial materials[FullPlayerEquipmentMaterialKinds]{};
    uint8_t gatingToolMask=0;
    uint32_t gatingToolLevel[8]{};
    FullPlayerHeldState held{};
};
struct FullPlayerEquipmentSnapshot {
    uint32_t revision=0,appliedRevision=0,generation=0;
    uint32_t sourceCaptured=0,sourceRejected=0;int sourceRejectedSlot=-1;
    uint64_t peer=0,epoch=0;
    bool pending=false,failed=false;
    uint32_t heldLooks=0;        // revisions kept while an animation had the copy
    uint32_t softFailures=0;     // revisions whose native apply failed: passed over, tried again, the session goes on
    uint32_t passedOver=0;       // revisions left as they were: a look the copy could not take (see FullPlayerEquipmentNewerQueued)
    uint32_t slotRequestsDropped=0;   // SlotRequest
    uint32_t ownActionWaits=0,ownActionMissed=0;   // FullPlayerOwnAction: revisions that waited for the copy's own shot or throw; those it never came for
    uint32_t looksRepaired=0;    // looks given again: the copy showed another item than its owner's newest look (FullPlayerLookWatch)
    // copy_hand.h: how long the hand seen here differs from its owner's newest look (now, at most, times over half a second), changes the
    // copy's own game made, updates its jack was kept out for its owner, and why the last repair was needed.
    uint32_t handApartMs=0,handApartLongestMs=0,handApartTimes=0,handOwnChanges=0,handClockHeld=0;
    char handLastRepair[96]{};
    uint32_t roundsRepaired=0;   // rounds that stayed other than the owner's, set again
    uint32_t roundsLeftOver=0;   // guns whose reload had left rounds out (FullPlayerLeftoverRounds)
    uint32_t selectedEarly=0;    // weapons drawn while something else of the look was still waited for
    uint32_t receiptCount=0,receiptEvicted=0,oldestReceiptRevision=0,latestReceiptRevision=0;
    // Diagnostics: the pending (received) revision's dependencies, and the source's current one.
    uint32_t wantedAfterTransition=0,wantedAfterMedical=0,sourceRevision=0,sourceAfterTransition=0,sourceAfterMedical=0;
    uint32_t phaseVisits=0,baselineWaits=0,transitionWaits=0,applyVisits=0;
    char reason[96]{},sourceReason[96]{};
};
// maxAgeMs bounds the cached source snapshot's age (ordinary callers: 250 ms).
bool FullPlayerEquipmentCapture(FullPlayerEquipmentState& out,uint32_t now,uint32_t maxAgeMs=250);
// The newest one that could be read in this world, however old: what goes with a sample while the equipment itself cannot be read.
bool FullPlayerEquipmentLastSource(FullPlayerEquipmentState& out);
bool FullPlayerEquipmentCaptureAtInput(FullPlayerEquipmentState& out,uint32_t now,uint32_t completedTransitionRevision,uint32_t sourceEpoch);
void FullPlayerEquipmentSourceFence(uint32_t sourceEpoch);
bool FullPlayerEquipmentSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerEquipmentState&,uint32_t admittedAgeMs=0);
FullPlayerEquipmentSnapshot FullPlayerEquipmentRead();
void FullPlayerEquipmentTwinFail();   // twin only: the copy's next equipment revision fails natively
void FullPlayerEquipmentTwinStuck(bool stuck);   // twin only: no revision is ever finished, as if a weapon's GIVE never came
void FullPlayerEquipmentTwinRefuseTakeover(bool refuse);   // twin only: no copy takes over the retired one's catalog until released
// A copy takes over the private catalog of the one before it. A refusal is asked again; when it lasts, the partner comes in without
// equipment (its revisions are acknowledged, nothing of them is applied) and the equipment follows as soon as the take-over works.
// For a while the admission waited for it until it failed (45 s), and then no partner could join that host any more.
inline constexpr char kRebindWaitsForBaseline[]="copy_has_no_physical_baseline_yet";
struct FullPlayerTakeover {
    static constexpr uint32_t EagerMs=1000,AgainMs=250,LateAgainMs=1500,WithoutMs=8000;
    uint32_t id=0,since=0,asked=0;bool without=false;
    void Copy(uint32_t copy,uint32_t now){if(copy==id&&since)return;*this={};id=copy;since=now?now:1;}
    // Every frame at first (a copy waits for its baseline), then seldom: one try walks the whole catalog.
    bool Ask(uint32_t now){const uint32_t every=without?LateAgainMs:uint32_t(now-since)<EagerMs?0:AgainMs;
        if(asked&&uint32_t(now-asked)<every)return false;asked=now?now:1;return true;}
    bool Without(uint32_t now){if(uint32_t(now-since)>=WithoutMs)without=true;return without;}
};
void FullPlayerEquipmentTwinMark();   // twin only: FullPlayerHeldTwinMark in the next native phase
// The peer's next revision waits for this one. An owner passes through looks its copy cannot take (80 ms of a used medikit,
// a swap inside a swap): such a revision is passed over after kEquipmentPassMs when a newer one waits, after
// kEquipmentGiveUpMs when none does. Everything that counts (weapons, rounds, materials, item counts) is still waited for.
void FullPlayerEquipmentNewerQueued(bool queued);
// The copy's owner has something else than an item in its hand (its newest look), and not because it has used up a medkit the copy still uses.
bool FullPlayerEquipmentOwnerPutAway();
// How many of the queued looks (oldest first) can go now: up to the newest whose presses the copy has consumed and whose medkit use it
// has applied. 0: none. Both only grow along the queue.
template<class At> size_t FullPlayerEquipmentNewest(size_t count,uint32_t consumed,uint32_t medical,At at){
    size_t take=0;
    for(size_t i=0;i<count;++i){const FullPlayerEquipmentState& s=at(i);
        if((s.afterTransitionRevision&&static_cast<int32_t>(consumed-s.afterTransitionRevision)<0)||s.afterMedicalRevision>medical)break;
        take=i+1;}
    return take;
}
// staleMark: all that differs is that the copy's item is lit or used and its owner's is not. The next look need not wait for that.
constexpr uint32_t kEquipmentPassMs=1200,kEquipmentGiveUpMs=8000,kEquipmentMarkPassMs=150;
// Everything that counts is waited for this long; then the revision is acknowledged and applied again and again behind it.
constexpr uint32_t kEquipmentStuckMs=12000;
inline bool FullPlayerEquipmentPass(bool lookOnly,bool newerQueued,uint32_t waitedMs,bool staleMark=false){
    return lookOnly&&waitedMs>=(newerQueued?(staleMark?kEquipmentMarkPassMs:kEquipmentPassMs):kEquipmentGiveUpMs);
}
// Passed over means that what comes after it goes on, not that the newest look is given up: as long as no newer one has come, a copy
// that shows another item than its owner is given the same look again. That also puts back what the copy's own game took out of its
// hand after a look had been applied (slot 9 again, its owner on slot 1 for minutes).
// The first time after `first` ms, then 2, 4, 8 and at most 10 times 1 s apart.
struct FullPlayerLookWatch {
    uint32_t revision=0,since=0,repairs=0;
    static constexpr uint32_t kFirstMs=1000,kDrawnMs=3000,kMostMs=10000;   // kDrawnMs: the right slot, only drawn or lowered otherwise
    static uint32_t Wait(uint32_t repairs,uint32_t first){const uint32_t wait=first<<(repairs<4?repairs:4);return wait<kMostMs?wait:kMostMs;}
    bool Due(bool differs,uint32_t look,uint32_t now,uint32_t first=kFirstMs){
        if(look!=revision){*this={};revision=look;}
        if(!differs){since=0;return false;}
        if(!since){since=now?now:1;return false;}
        if(now-since<Wait(repairs,first))return false;
        since=0;++repairs;return true;
    }
};
// The owner's round or throwable is gone the moment it fires or throws; the copy's own shot or throw of the same press comes a
// few frames after the press reached it. Taking the round (or the item) out of its hands in between loses the shot: the last
// round of a clip, the stun baton's strike, a molotov the host then never sees. So a revision with less than the copy still
// has waits for the copy's own action, kOwnActionMs at most; when none came, the next ones do not wait for a while (a burst
// is one revision after the other).
constexpr uint32_t kOwnActionMs=700,kOwnActionPauseMs=2000;
struct FullPlayerOwnAction {
    uint32_t since=0,pausedAt=0,waited=0,gaveUp=0;
    bool Waits(bool behind,uint32_t now){
        if(!behind){since=0;return false;}
        if(pausedAt){if(int32_t(now-pausedAt)<int32_t(kOwnActionPauseMs))return false;pausedAt=0;}
        if(!since){since=now?now:1;++waited;}
        if(int32_t(now-since)<int32_t(kOwnActionMs))return true;
        since=0;pausedAt=now?now:1;++gaveUp;return false;
    }
};
// A gun's reload in the game's own numbers: +E0 the clip, +DC rounds taken out of the clip or the reserve and not yet put in, +E4 chambers that
// are not empty (rounds and spent cases), +EC all chambers. A reload that finds spent cases (E4 > E0) empties the clip first (3AD940: DC += E0,
// E0 = 0) and then puts rounds in one by one (3A0480: E0 + 1, DC - 1); one without tops it up (3AD7E0). What a reload leaves in DC when it ends
// stays there until the next one: that is retail, not a reload under way. The mod waited for DC to become 0, so the copy never got its owner's
// clip, and neither its weapon (14 of the friend's shots lost).
// blocks: the clip, the kind or the reserve cannot be made its owner's while these rounds are out.
inline bool FullPlayerLeftoverRounds(uint32_t staged,bool reloading,bool blocks){return staged&&!reloading&&blocks;}
// The chambers after the copy was given its owner's clip. After a reload of its owner's they are its clip, no spent cases; setting the clip
// alone (392200) left the copy with cases its owner had not, and its next reload emptied the clip where its owner's topped it up.
// tracks: a gun whose chambers go down with every shot (+141 bit 1; the revolver keeps its cases). known: `before` is the clip its owner had.
inline uint32_t FullPlayerChambers(uint32_t chambers,uint32_t clip,bool known,uint32_t before,bool tracks){
    return tracks||(known&&clip>before)?clip:chambers;}
// The game keeps a request for a slot (weapon selection 27EDE0, +4; a throw's end asks for the weapon before it) until its next free
// moment. On the copy the slots come from its owner: such a request of the copy's own put a burning flare away, which is dropping it
// (3CCD30), before its owner threw it. While both have an item in the hand (slot 9) such a request is
// dropped; everything else (a weapon drawn for a swing) stays the game's.
constexpr uint32_t kHeldSlot=9,kNoSlot=10,kOwnerSlotUnknown=0xFF;
inline uint32_t SlotRequest(uint32_t asked,uint32_t copySlot,uint32_t ownerSlot){
    return copySlot==kHeldSlot&&ownerSlot==kHeldSlot&&asked!=kHeldSlot?kNoSlot:asked;}
// Historical native readback for one exact applied revision, not a comparison
// against today's revision/count. Includes staged reserve rounds; excludes
// clips. Evicted/missing revisions, unknown keys and revoked/replaced owners
// return false. Queries do not consume or refresh a receipt.
bool FullPlayerEquipmentAppliedItem(uint64_t peer,uint64_t epoch,uint32_t generation,
    uint32_t revision,uint32_t itemKey,uint32_t count);
void FullPlayerEquipmentClear();
// Native-copy destruction must wait for exact private ammo row retirement.
// Safe to call during terminal death; never resolves a replacement player.
bool FullPlayerEquipmentRetireReady();
// Only for FullPlayerCopyStartOver: as in a process that never had a copy. Catalog, graphs and rows of the last one are abandoned (they
// keep what they hold and are never read, released or freed again). False: a native equipment call runs, ask again.
bool FullPlayerEquipmentStartOver();
// True for a CATHODE entity inside one of the copy's published private slot graphs
// (weapon/tool scripts: Pistol_SharedScript and its Sound entities). Read-only, any
// thread; the retained strong roots own the ancestry it walks (Contains).
bool FullPlayerEquipmentOwnsEntity(uintptr_t entity);
// The root entities of those graphs, script section only (copy_item_look.h).
unsigned FullPlayerEquipmentGraphs(uint32_t* roots,unsigned max);
struct FullPlayerRetirementReceipt;
enum class FullPlayerRetirementResult;
struct FullPlayerEquipmentRetirementSnapshot {
    uint64_t serial=0;
    unsigned released=0,remaining=0;
    bool prepared=false,releasing=false,ready=false,failed=false;
    bool absent=false;   // the copy never had equipment of its own: there is no catalog, graph or row of it to prove
    const char* reason="not_prepared";
    uint32_t graphAllocation=0,graphEntity=0,graphOriginalId=0,graphNativeId=0,graphRefs=0;
    unsigned graphShutdownReturns=0,graphAllocatorReturns=0;
    const char* graphReason="not_visited";
};
// Prepare runs before the body destroy; Finalize requires the
// core's immutable native original-return proof and never reads the old body.
// withoutEquipment: a copy that never took over the retired one's catalog may go without it (FullPlayerRetirementBegin asks for
// that only after the ordinary way has been refused for a while).
bool FullPlayerEquipmentPrepareRetirementReceipt(const FullPlayerRetirementReceipt&,bool withoutEquipment=false);
FullPlayerRetirementResult FullPlayerEquipmentFinalizeRetirement(const FullPlayerRetirementReceipt&);
FullPlayerEquipmentRetirementSnapshot FullPlayerEquipmentRetirementRead();
bool FullPlayerEquipmentReuseReady();
bool FullPlayerEquipmentAdoptPlayer(uint64_t serial,uintptr_t local,uint32_t localId);   // FullPlayerRetirementAdoptPlayer
// Exact completed old-generation catalogue roots for one coordinated load.
bool FullPlayerEquipmentRetiredCatalog(uint64_t serial,uintptr_t& privateCatalog,uintptr_t& sharedCatalog);
// True only for a consumed retirement which never attempted private catalog
// construction and has no catalog/graph/item borrowers. Partial initialization
// is distinct and remains refused.
bool FullPlayerEquipmentRetiredCatalogEmpty(uint64_t serial,uintptr_t privateCatalog,uintptr_t sharedCatalog);
inline bool FullPlayerEquipmentValid(const FullPlayerEquipmentState& s){
    if(!s.revision||(s.presentMask&0x80)||s.enabled>1||(s.selected>6&&s.selected!=9&&s.selected!=10)||
       (s.enabled&&(s.selected==10||(s.selected<7&&!(s.presentMask&(1u<<s.selected)))||(s.selected==9&&!s.held.itemKey)))||
       !FullPlayerHeldValid(s.held))return false;
    for(unsigned i=0;i<7;++i)if(s.ammo[i]>100000||
        (s.ammoKind[i]>38&&s.ammoKind[i]!=UINT32_MAX)||
        ((!(s.presentMask&(1u<<i))||!FullPlayerEquipmentUsesAmmo(i))&&(s.ammo[i]||s.ammoKind[i])))return false;
    if(s.reserveCount>FullPlayerEquipmentReserveKinds)return false;
    for(unsigned i=0;i<FullPlayerEquipmentReserveKinds;++i){const auto& r=s.reserves[i];
        if(i>=s.reserveCount){if(r.itemKey||r.weaponKey||r.kind||r.count)return false;continue;}
        if(!r.itemKey||!r.weaponKey||r.kind>38||r.count>100000||(i&&r.itemKey<=s.reserves[i-1].itemKey))return false;
        for(unsigned j=0;j<i;++j)if(r.weaponKey==s.reserves[j].weaponKey&&r.kind==s.reserves[j].kind)return false;
    }
    if(s.materialCount>FullPlayerEquipmentMaterialKinds)return false;
    for(unsigned i=0;i<FullPlayerEquipmentMaterialKinds;++i){const auto& m=s.materials[i];
        if(i>=s.materialCount){if(m.itemKey||m.count)return false;continue;}
        if(!m.itemKey||m.count>100||(i&&m.itemKey<=s.materials[i-1].itemKey))return false;
        for(unsigned j=0;j<s.reserveCount;++j)if(m.itemKey==s.reserves[j].itemKey)return false;
    }
    for(auto level:s.gatingToolLevel)if(level>3)return false;
    return true;
}
namespace full_player_equipment {
struct Root {uint32_t allocation=0,entity=0,id=0;};
enum class ReleaseCheck { Ready,Busy,Invalid };
// Register while the original ID is live, before native graph activation.
// This observes an already-owned strong root; it does not acquire a reference.
bool RegisterGraphLifetime(const FullPlayerNativeContext&,const Root&);
// Accepts a cleared native ID only after the exact TemporaryEntity shutdown
// original returned and its parent/composite/array readbacks were all cleared.
ReleaseCheck GraphReference(const FullPlayerNativeContext&,const Root&,uintptr_t strong);
// Shared by the held and seven-slot owners. Requires a scoped native allocator
// original-return receipt, not just a cleared strong variable.
FullPlayerRetirementResult ReleaseFinalGraph(const FullPlayerRetirementReceipt&,const Root&,uintptr_t& strong,
    FullPlayerEquipmentRetirementSnapshot* diagnostics=nullptr);
// The native 673C0 final-release callback owns graph cleanup. A second strong
// holder is evidence of an outstanding borrower, not permission to discard it.
template<class Read> ReleaseCheck FinalReference(const Root& root,uintptr_t handle,Read read){
    uint32_t entity=0,id=0,refs=0;
    if(!handle||handle!=root.allocation||!root.entity||!root.id||
       !read(root.allocation+12,&entity)||entity!=root.entity||
       !read(root.entity+12,&id)||id!=root.id||
       !read(root.allocation+4,&refs)||!refs)return ReleaseCheck::Invalid;
    return refs==1?ReleaseCheck::Ready:ReleaseCheck::Busy;
}
// A retained native strong root owns the ancestry we inspect. Identity is not
// a slot number or a shared template ID; every parent must be a live allocation.
template<class Read> bool Contains(const Root& root,uint32_t entity,Read read){
    uint32_t value=0,refs=0;
    if(!root.allocation||!root.entity||!root.id||!read(root.allocation+12,&value)||value!=root.entity||
       !read(root.allocation+4,&refs)||!refs||!read(root.entity+12,&value)||value!=root.id)return false;
    uint32_t seen[64]{};unsigned n=0;
    while(entity){
        if(entity==root.entity)return true;
        if(n==64)return false;for(unsigned i=0;i<n;++i)if(seen[i]==entity)return false;
        seen[n++]=entity;uint32_t parent=0;
        if(!read(entity+8,&parent)||!parent||!read(parent+4,&refs)||!refs||
           !read(parent+12,&entity))return false;
    }
    return false;
}
}
}
