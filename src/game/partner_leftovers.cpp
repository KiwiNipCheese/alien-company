#include "game/partner_leftovers.h"
#include "core/log.h"
#include "game/alien_lifecycle_native.h"
#include "game/alien_perception.h"
#include "game/alien_replica_native.h"
#include "game/authored_alien.h"
#include "game/door_trace.h"
#include "game/full_player_explosion.h"
#include "game/full_player_heal.h"
#include "game/full_player_identity.h"
#include "game/full_player_thrown.h"
#include "game/full_player_torch.h"
#include "game/full_player_traversal.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_paired_native.h"
#include "game/npc_replica_ai.h"
#include "game/pickup_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/player_hiding_native.h"
#include "game/player_teleport.h"
#include "game/tool_native.h"
#include <string>

namespace aimp {
void PartnerForget(const char* why,bool newWorld){
    std::string done;
    const auto run=[&](const char* name,bool idle,auto forget){if(idle&&!newWorld)return;if(!idle)done+=std::string(done.empty()?"":", ")+name;forget();};
    // The kill borrows the hiding's graph: first.
    run("hiding_kill",PlayerHidingKillNativeRetireReady(),[&]{PlayerHidingKillNativeForget();});
    run("hiding",PlayerHidingNativeRetireReady(),[&]{PlayerHidingNativeForget();});
    FullPlayerIdentityForget(newWorld);                     // in the same world only one that failed for good
    FullPlayerTorchForget(newWorld);FullPlayerTraversalForget(newWorld);
    run("npc_references",NpcLifecycleNativeQuiescent(),[]{NpcLifecycleNativeForget();});
    run("npc_scripts",NpcReplicaBootstrapScriptsIdle(),[]{NpcReplicaScriptsForget();});
    NpcReplicaGateReset();
    run("alien_animation",!AlienReplicaNativeBusy(),[]{AlienReplicaNativeForget();});
    run("alien_senses",AlienPerceptionQuiescent(),[]{AlienPerceptionForget();});
    if(!AlienLifecycleNativeQuiescent())AlienLifecycleNativeReset();
    run("doors",DoorNativeReferencesIdle(),[]{DoorNativeReferencesRecover();});
    run("tools",ToolNativeRetireReady(),[]{ToolNativeForget();});
    run("pickups",PickupNativeRetireReady(),[]{PickupNativeForget();});
    run("thrown_items",FullPlayerThrownRetireReady(),[]{FullPlayerThrownForget();});
    run("explosions",FullPlayerExplosionRetireReady(),[]{FullPlayerExplosionClear();FullPlayerExplosionRecover();});
    run("medkit",FullPlayerHealRetireReady(),[]{FullPlayerHealClear();});
    if(AuthoredAlienBusy())AuthoredAlienCancelObservation();
    PlayerTeleportCancel();
    if(!done.empty())AIMP_WARN("partner: what the last friend's session left is forgotten (%s%s%s): %s",newWorld?"its world is gone":"it did not end by itself",
        *why?"; ":"",why,done.c_str());
}
}
