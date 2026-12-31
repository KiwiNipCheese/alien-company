#pragma once
#include <cstdint>
#include <string>
namespace aimp {
// World activity around both players (host only).
//
// What runs in a part of the level is decided by CATHODE's ZoneManager (singleton [174F860]):
// its update 54C510 (once per frame, from 3835FF) gives every zone a priority. A zone that holds
// "viewpoint 0" gets 100 (54C6E9: 545660 mask bit 0), its ZoneLink neighbours 100-18 (549310), the
// rest 70 (543AA0). Zones >= 80 are requested loaded and resumed (94A240 / 94A080); zones below are
// unloaded or, with suspend_on_unload, suspended (949FB0): their entities detach (937670 masks
// 174F7D4/174F80C) and are not updated: view cones, NPCs, triggers, doors there freeze. The only
// producer of viewpoint 0 is the render POV pass (34C870, display/pov_zone_matching.cpp): the local
// camera's zone, pushed every frame through 5456C0(mgr, 0, zone) as an entry {0, frame, zone} that
// expires 20 frames after its last refresh. So activity follows the host's camera only.
//
// [ownership] activity_copy (host, default 1): before each ZoneManager update, the client's copy's
// own zone (the native character zone tracker 8021E0 keeps it in body+1B0, as for the local player)
// is pushed as a second viewpoint-0 entry through the same 5456C0. The friend's zone and its
// neighbours are then live on the host exactly as the host's own are; nothing else is forced on.
struct WorldActivityZone {uint32_t id=0;int32_t priority=0;uint32_t mask=0,flags=0;bool known=false,active=false;};
struct WorldActivityCounts {
    bool installed=false,enabled=false,host=false;
    uint32_t updates=0,pushes=0,noCopy=0,unknownZone=0,defaultZone=0,zones=0,activeZones=0,suspendedZones=0;
    uint32_t copyActive=0,copyInactive=0;   // updates (with a copy) that left the copy's zone live / dormant
    WorldActivityZone local,copy;
};
void WorldActivityInstall();
// Session thread: host role and gameplay readiness (the push runs only on the admitted host).
void WorldActivityTick(uint64_t authority,bool gameplay);
void WorldActivityReset();
WorldActivityCounts WorldActivityRead();
std::string WorldActivityJson();
}
