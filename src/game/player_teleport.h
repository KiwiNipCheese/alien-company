#pragma once
#include <cstdint>
namespace aimp {
enum class PlayerTeleportState : uint32_t {Unavailable,Ready,Queued,Verifying,Verified,Failed};
struct PlayerTeleportSnapshot {
    PlayerTeleportState state=PlayerTeleportState::Unavailable;
    uint32_t playerId=0,joeId=0,generation=0,calls=0,thread=0,verificationTicks=0,elapsedMs=0,recoveryCalls=0;
    uint64_t armedAtMs=0,calledAtMs=0,returnedAtMs=0;
    bool resetReturned=false;
    float target[3]{},root[3]{},physical[3]{};
    char reason[96]="not_installed";
};
void PlayerTeleportInstall();
bool PlayerTeleportAvailable();
bool PlayerTeleportQueue(uintptr_t player,uint32_t playerId,uintptr_t joe,uint32_t joeId,uint32_t generation,bool selfTest=false);
// Fixed destination: the player lands 0.25 m above `floor`, a point already
// proven standable. Same native reset, guards, proof and single recovery.
// proofMs < 10000 shortens the landing proof (>= 250 ms, a sample per 125 ms):
// a navmesh point a host chose beside itself (game/join_arrival.h). No copy of the partner is built while it runs.
// kPlayerTeleportDrop: set down in the air on purpose and left to fall (test games: twin-air); nothing takes the player back.
constexpr uint32_t kPlayerTeleportDrop=1;
bool PlayerTeleportQueuePoint(uintptr_t player,uint32_t playerId,const float floor[3],uint32_t generation,uint32_t proofMs=10000);
// Twin only (twin-npc-place): an NPC this game simulates is set down at `floor`, by the same native reset, once. For a scenario in a level
// whose creature never comes by itself. False: no such living NPC.
bool PlayerTeleportPlaceNpc(uint32_t id,const float floor[3]);
void PlayerTeleportPoll();
void PlayerTeleportCancel();
PlayerTeleportSnapshot PlayerTeleportRead();
}
