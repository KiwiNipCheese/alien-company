#pragma once
#include <atomic>
#include <cstdint>
#include <cmath>
namespace aimp {
struct FullPlayerNativeContext;
constexpr unsigned FullPlayerHeldKinds=16;
// Graphs of one copy's items, one for every draw; they stay until the copy goes. With 128 the friend's items ended after about an hour.
constexpr unsigned kHeldGraphs=512;
struct FullPlayerHeldCount {uint32_t key=0,count=0;};
struct FullPlayerHeldState {
    uint8_t count=0,flags=0;
    uint32_t itemKey=0;
    float remainingSeconds=0;
    FullPlayerHeldCount items[FullPlayerHeldKinds]{};
};
inline bool FullPlayerHeldValid(const FullPlayerHeldState& s){
    if(s.count>FullPlayerHeldKinds||(s.flags&~3u)||(!s.itemKey&&s.flags)||
       !std::isfinite(s.remainingSeconds)||s.remainingSeconds<0||s.remainingSeconds>120||
       (!(s.flags&1)&&s.remainingSeconds)||((s.flags&2)&&s.remainingSeconds))return false;bool selected=!s.itemKey;
    for(unsigned i=0;i<FullPlayerHeldKinds;++i){const auto& item=s.items[i];if(i>=s.count){if(item.key||item.count)return false;continue;}
        if(!item.key||item.count>10||(i&&item.key<=s.items[i-1].key))return false;selected|=item.key==s.itemKey;}
    return selected;
}
namespace full_player_held {
// The wanted item is in the hand but the inventory's selection (what a throw takes) is still another one, or the draw that moves it
// is still running: not applied yet.
inline bool SelectionBehind(uint32_t wantedKey,uint32_t heldKey,uint32_t selectedKey,unsigned drawing){
    return wantedKey&&heldKey==wantedKey&&(selectedKey!=wantedKey||drawing);
}
// The copy's own draw (put the old one away, draw the new one, 3C80xx -> 3CCA21) did not always come for a switch inside the
// throwables slot, and a switch the game queued itself after a throw was never taken (the
// selection stood on the spent flare for good). After kFollowMs the copy gets what that draw would have written.
constexpr unsigned kFollowMs=600;
// The item its owner has is in the copy's slot 9 already and only the inventory's selection is behind: that wait is shorter ([spawn]
// remote_hand). The draw is ordered when the look is through, so where the copy does not draw by itself nothing but this wait ends it: a
// flare or a medkit showed 0.72 s after its look, against 0.1 s where the selection follows.
constexpr unsigned kSelectMs=150;
inline std::atomic<unsigned> selectMs{kFollowMs};      // FullPlayerEquipmentSetHand
// A queued switch to the wanted item that the copy's action service does not take (27C5A0), and a new graph whose GIVE never came.
constexpr unsigned kTakeMs=1500,kGiveMs=3000;
// Slot 9 holds the item in the hand. While its owner has another slot out, the item in the copy's slot 9 is out of sight: only the
// counts are compared then, and nothing about it may keep the weapon back (a used medkit still marked +6C, a
// flare that only the copy had lit; 23 weapon switches lost).
constexpr unsigned kItemSlot=9;
// The copy lights its flare by its owner's press, later by what it was behind, and burns that much longer: nothing to wait for.
constexpr float kBurnApartS=5.f;
// Its owner has one less of what the copy holds. A flare is counted off when it is lit, not when it is thrown: a burning one that
// its owner no longer holds was thrown.
inline bool ThrowDue(uint32_t copyCount,uint32_t ownerCount,bool copyBurns,bool ownerBurns){return copyCount>ownerCount||(copyBurns&&!ownerBurns);}
struct Lag {
    unsigned since=0;
    // True once a state has lasted `after`; starts again when it ends.
    bool Due(bool behind,unsigned now,unsigned after=kFollowMs){if(!behind){since=0;return false;}if(!since)since=now?now:1;return now-since>=after;}
};
}
bool FullPlayerHeldInstall(uintptr_t base);
const char* FullPlayerHeldCatalog(const FullPlayerNativeContext&,uintptr_t catalog);
bool FullPlayerHeldCapture(uintptr_t inventory,uintptr_t body,FullPlayerHeldState&);
// ownerSlot: the slot its owner has out (FullPlayerEquipmentState::selected).
const char* FullPlayerHeldApply(const FullPlayerNativeContext&,const FullPlayerHeldState&,bool& waiting,float elapsedSeconds=0,unsigned ownerSlot=full_player_held::kItemSlot);
bool FullPlayerHeldReadback(const FullPlayerNativeContext&,const FullPlayerHeldState&,float elapsedSeconds=0,unsigned ownerSlot=full_player_held::kItemSlot);
// The first part of that readback that differs (status equipment.reason), null when it matches.
const char* FullPlayerHeldMismatch(const FullPlayerNativeContext&,const FullPlayerHeldState&,float elapsedSeconds=0,unsigned ownerSlot=full_player_held::kItemSlot);
// For the log: the copy's item fields by item key (what is in the hand, picked, current, queued).
void FullPlayerHeldText(const FullPlayerNativeContext&,char* out,unsigned size);
// Around the copy's own action update (282830): a menu or container open on THIS machine (376530) is not its owner's.
void FullPlayerHeldCopyUpdate(bool running);
void FullPlayerHeldTwinMark(const FullPlayerNativeContext&);   // twin only: the item in the copy's slot 9 is marked lit, as if only the copy had lit it
// The copy still holds the throwable of which its owner has one less: its own throw is due (FullPlayerOwnAction).
bool FullPlayerHeldThrowDue(const FullPlayerNativeContext&,const FullPlayerHeldState&);
void FullPlayerHeldGraphCreated(uintptr_t caller,uintptr_t* root);
bool FullPlayerHeldGive(const void* message,void(__stdcall* original)(const void*));
void FullPlayerHeldClear();
bool FullPlayerHeldRetire(const FullPlayerNativeContext&);
bool FullPlayerHeldRetireReady();
// Only for FullPlayerCopyStartOver: as in a process that never had a copy. False: a native held-item call runs, ask again.
bool FullPlayerHeldStartOver();
struct FullPlayerRetirementReceipt;
enum class FullPlayerRetirementResult;
struct FullPlayerEquipmentRetirementSnapshot;
bool FullPlayerHeldPrepareRetirementReceipt(const FullPlayerRetirementReceipt&);
FullPlayerRetirementResult FullPlayerHeldFinalizeRetirement(const FullPlayerRetirementReceipt&);
FullPlayerEquipmentRetirementSnapshot FullPlayerHeldRetirementRead();
bool FullPlayerHeldAdoptPlayer(uint64_t serial,uintptr_t local,uint32_t localId);   // FullPlayerRetirementAdoptPlayer
// Rebind retains the natively constructed catalog and never reconstructs over
// it. It is allowed only after core receipt consumption and complete release.
bool FullPlayerHeldRebindRetired(const FullPlayerNativeContext&,uintptr_t catalog,uint64_t serial);
// Same-generation failed construction; stays retired/revoked after transfer.
bool FullPlayerHeldAdoptRetiredForCleanup(const FullPlayerNativeContext&,uintptr_t catalog,uint64_t serial);
// Candidate cross-load bookkeeping only, inside the exact validated catalog
// rebind callback. Never reads old freed definitions or creates native state.
// Only the new level's own objects decide; what the retired copy's bookkeeping still says is logged and dropped.
bool FullPlayerHeldRebindCrossLoad(const FullPlayerNativeContext&,uintptr_t privateCatalog,uint64_t serial) noexcept;
const char* FullPlayerHeldRebindRefusal();   // the condition that refused the last of these three
// Retirement of a copy that never got a catalog (FullPlayerEquipmentPrepareRetirementReceipt withoutEquipment).
bool FullPlayerHeldPrepareWithoutCatalog(const FullPlayerRetirementReceipt&);
// Exact retained authored graph ancestry -> original admitted actor lifetime.
// This may identify retired graphs, but never a replacement allocation/body.
bool FullPlayerHeldOwnedGraph(uintptr_t entity,FullPlayerNativeContext& owner);
// The root entities of the newest of those graphs, script section only (copy_item_look.h).
unsigned FullPlayerHeldGraphs(uint32_t* roots,unsigned max);
bool FullPlayerHeldRetainedGraph(uintptr_t entity,FullPlayerNativeContext& owner);
bool FullPlayerHeldRetainedInventory(uintptr_t inventory,FullPlayerNativeContext& owner);
// What the thrown graph is made from (definition +58), by the item's key, out of the copy's own catalog, else the level's. 0: no such item.
uint32_t FullPlayerHeldEmitterKey(uint32_t itemKey);
bool FullPlayerHeldOwnedInventory(uintptr_t inventory,FullPlayerNativeContext& owner,bool requireActive=true);
bool FullPlayerHeldOwnedRuntime(uintptr_t runtime,FullPlayerNativeContext& owner,bool requireActive=true);
// Delegated from the existing sole38BAF0 hook, never a second native hook.
uintptr_t FullPlayerHeldMonitorPlayer(uintptr_t caller,uintptr_t nativeResult);
}
