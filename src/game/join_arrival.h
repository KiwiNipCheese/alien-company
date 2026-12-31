#pragma once
#include <cstdint>
#include <string>

// A client joining a host's running world (load_wire HostStays: rejoin after a crash or death, a late
// join) loads the host's fresh image (game/fresh_checkpoint.h), whose player stands where the host
// stands: inside the host's body, or in its cupboard. The host picks a navmesh point beside itself
// (game/join_arrival_policy.h) and sends it with every barrier frame (load_wire JoinArrival); the
// client places its own player there with one native fixed-point teleport (game/player_teleport.h)
// after its native load and before Loaded, so its first Baseline, the host's copy of it and every
// later sample already agree on that point (no correction, no second relocation).
// With [net] arrival_in_image the image itself puts the player there: the client only sees that it stands at the point and is done;
// the teleport is what happens when it does not (the image was not placed, or the host walked on meanwhile).
namespace aimp {
// Host, 52CE20 frame pass (door_trace.cpp): notes the local player's standing trail every pass and,
// while a host-stays join is open (JoinArrivalHostWant), chooses the point every 500 ms.
void JoinArrivalHostPhase(uintptr_t base);
// Any machine, 52CE20 frame pass (game/spectate.cpp): the same choice beside another body, the partner's
// copy, with its own standing trail. choose: pick a point now (every 500 ms); the newest one is kept until then.
void JoinArrivalBesidePhase(uintptr_t base,uintptr_t body,bool choose);
bool JoinArrivalBesidePoint(float out[3]);
// Frame pass, one question: a point beside `body` (the partner's copy) as it stands now, by the same choice.
bool JoinArrivalBesideNow(uintptr_t base,uintptr_t body,float out[3]);
// Host, session thread: a client is joining this running world (fresh image requested .. Resume).
void JoinArrivalHostWant(bool want);
// Host, session thread: the newest chosen point (false: none chosen; the client keeps the image's).
bool JoinArrivalHostPoint(float out[3]);
// Host, 52CE20 frame pass, right before the friend's image is made (game/fresh_checkpoint.cpp): the point beside this player as it
// stands now. Then, with that image accepted, the place it carries (nullptr: none): the barrier frames name that very point for as
// long as this player is near it, so the friend finds itself already there.
bool JoinArrivalImagePoint(uintptr_t base,float out[3]);
void JoinArrivalImagePlaced(uint32_t generation,const float* point);
// Client, session thread: the host's point from a barrier frame (the newest one wins).
void JoinArrivalClientOffer(const float point[3]);
bool JoinArrivalClientHasPoint();
// Client, session thread, after the native load of a host-stays barrier and before Loaded: true once
// the player stands at the host's point (or the placement gave up: the session never fails for it).
// quick: the player walked in through the level's own start (one load), not out of an image in the middle of something: a short settle
// and a short proof are enough.
bool JoinArrivalClientReady(uint32_t generation,bool quick=false);
// Client: its player stands at its place in this generation, or the placement is over without success.
bool JoinArrivalClientPlaced(uint32_t generation);
// A new barrier (client Prepare, host re-arm): forget the previous point and placement.
void JoinArrivalReset();
// Client, session thread, its own new player stands (net/local_swap.h): both scripts put their player on one marker, so this one walks a
// step aside, to a place found by the same choice, as soon as its script (the helmet) lets go of it. True: done, whatever came of it.
// begin: a new swap.
bool JoinArrivalBesideOwn(uint32_t generation,bool begin);
// The floor a standing player can be on (the navmesh under the filter of the choice above): ready once a frame, then any number of questions in that frame.
bool JoinArrivalFloorReady(uintptr_t base);
namespace join_arrival { struct Vec; }
bool JoinArrivalFloor(join_arrival::Vec p,join_arrival::Vec extent,join_arrival::Vec& out);
std::string JoinArrivalJson();
// Host: its own player is held by something it works or a scene (body mode 5/9), alive and not hiding (that image is fine).
bool JoinArrivalHostBusy();
}
