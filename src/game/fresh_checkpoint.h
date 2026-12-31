#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Host: a fresh in-memory checkpoint image of the live world, made by the
// retail serializer:
//   530A50 (snapshot manager, thiscall, token -> header +0x240) writes the
//   world into the 1 MiB image buffer [134EF84]; 534230 stamps the header
//   hash; 533C10 (the load-time verifier, 3B2730) and 533A10 (validity) must
//   agree before the bytes are taken. The host's own image is restored
//   afterwards, so its next native save or death re-save is unchanged.
// The mod's private TemporaryEntities (copy identity, private hiding graphs)
// are removed from the manager's temporary list for the call only.
// Runs in the 52CE20 frame pass (CATHODE section held), never inside an
// immediate trigger or the pause pass. Nothing is written to disk.
namespace aimp {
struct FreshCheckpointSnapshot {
    bool installed=false,pending=false,ready=false,failed=false,saveGate=false;
    const char* state="idle";
    uint64_t key=0;
    uint32_t generation=0,requests=0,built=0,failures=0,waits=0,requestedAt=0,builtAt=0,
        serializeUs=0,stampUs=0,imageUsed=0,temporaries=0,excluded=0,hash[2]{},token[2]{};
    // The image's token (fresh_checkpoint_image.h ChooseToken): -1 the host image's restored one, >= 0
    // that index of the live level's Checkpoint list (the restored one names another level's entity).
    uint32_t restoredToken[2]{},checkpoints=0;int tokenIndex=-1,loggedPick=-3;char tokenName[64]{},loggedName[64]{};
    // [net] rejoin_inventory (game/rejoin_inventory.h): the joining friend's own inventory in the image.
    // friendState: "none" (no kept inventory for this client: the host's, as before), "applied", or the
    // refusal (the image then carries the host's inventory).
    bool placed=false;unsigned placeMatches=0;uint32_t placedImages=0;   // [net] arrival_in_image: the friend's place is in the image
    const char* friendState="none";uint32_t friendRevision=0,friendRows=0,friendGating=0,friendClips=0,friendHealth=0,friendApplied=0,friendRefused=0;
};
struct FullPlayerEquipmentState;
void FreshCheckpointInstall(uintptr_t base);
// Session thread: ask the next frame pass for an image of this generation,
// for the client nonce `key`. Replaces an older request or result. With
// `friendInventory` the image carries that inventory instead of the host's
// (rows and gating tools only, for the serializer call; game/rejoin_inventory.h).
// `fromSave`: that inventory is what the friend had at the save this world was loaded from (game/friend_saves.h): its loaded rounds and its
// health go with it, by the same way. maximum 0: the health is not known, it stays the host's.
struct FreshCheckpointFromSave {uint32_t health=0,maximum=0;};
bool FreshCheckpointRequest(uint32_t generation,uint64_t key,const FullPlayerEquipmentState* friendInventory=nullptr,const FreshCheckpointFromSave* fromSave=nullptr);
// Session thread: "pending", "ready" (the 1 MiB image moved into `image`) or
// the failure reason. A taken or failed result is cleared.
const char* FreshCheckpointTake(uint64_t key,std::vector<uint8_t>& image);
void FreshCheckpointCancel();
// Any thread: the token (leaf, parent of the Checkpoint entity) in the native image buffer's header: what this world was restored
// from or last saved by. False: no image there.
bool FreshCheckpointWorldToken(uint32_t (&out)[2]);
// The level of the save this world was restored from, out of the save image in memory, made the active one ("verified"; else why not). For
// a host that loaded a save of its own: it may name any level, not the one the session was in.
const char* FreshCheckpointWorldLevelActivate();
// 52CE20 after-original, frame pass only (door_trace.cpp ProcessTriggers).
void FreshCheckpointPhase(uintptr_t base,void* manager,unsigned mode);
FreshCheckpointSnapshot FreshCheckpointRead();
std::string FreshCheckpointJson();
// The mod's private TemporaryEntities (strong handles), excluded from images.
uintptr_t FullPlayerIdentityTemporary();
uintptr_t PlayerHidingPrivateTemporary();
uintptr_t PlayerHidingKillPrivateTemporary();
}
