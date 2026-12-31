#pragma once
#include <cstdint>
#include <string>

// How wide the partner's crouched body is. 3ECA30 picks the collision shape of a character: a crouched player of this machine gets shape 2, a crouched
// player of another machine (spec+1F 0) shape 1, 5 cm wider in radius (0.35 m against 0.30 m; both 0.75 m high). Its owner fits
// where the copy does not: the opening of a wall vent stopped the copy, which was placed outside 1.5 s after its owner was out (behind it stands a barrier for players: vent_passage.h).
// Every body carries all nine shapes (3ECB80, 784700), so the copy takes its owner's. The ducked one (shape 3, copy_duck.h) has the narrow radius already.
namespace aimp {
namespace copy_shape {
constexpr int kOwnCrouched = 2, kRemoteCrouched = 1;
inline int For(int native, bool copy, bool on) { return native == kRemoteCrouched && copy && on ? kOwnCrouched : native; }
}
void CopyShapeInstall(uintptr_t base);
std::string CopyShapeJson();
}
