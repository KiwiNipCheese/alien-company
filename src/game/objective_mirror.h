#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Host-decided objectives and mission number ([net] objective_mirror, OBJ1 net/objective_wire.h;
// retail layout and setters in game/objective_state.h).
//
//   host    reads its own objective list and Global MissionNumber in every CATHODE frame pass; a change
//           bumps the revision. The session thread sends the whole state to every admitted peer on a new
//           revision, to a new peer at once, and every 2 s (heartbeat; late joiners and rejoiners converge).
//   client  keeps the newest revision of the host's stream and, in its frame pass, moves its own state to
//           it one retail setter call at a time (38EE10 set primary, 39CD70 clear primary, 38EF70 set sub,
//           38F020 clear sub, the MissionNumber float), so its HUD reacts natively. Its own script's
//           objective writes are undone the same way (counted as drift). Only within the same level, and
//           only with a snapshot younger than the stale window (a level change or a silent host stops it).
void ObjectiveMirrorReset();
// Session thread: side, the host's sends.
void ObjectiveMirrorTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay);
bool ObjectiveMirrorReceive(uint64_t sender,const uint8_t* data,unsigned size);
// CATHODE frame pass (door_trace.cpp ProcessTriggers): the host's read, the client's apply, twin levers.
void ObjectiveMirrorPhase(uintptr_t base,void* manager,unsigned mode);
// Twin testbed lever (core/twin.cpp, AIMP_TWIN only): this process's own objectives through the same
// retail setters, as its script would write them:
//   twin-objective:primary:<id>    twin-objective:sub:<slot>:<id>    twin-objective:clear-sub:<slot>
//   twin-objective:clear-primary   twin-objective:mission:<number>
bool ObjectiveMirrorOwns(const std::string& command);
const char* ObjectiveMirrorCommand(const std::string& command);
std::string ObjectiveMirrorJson();
}
