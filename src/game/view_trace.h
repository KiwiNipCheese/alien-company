#pragma once
#include <cstdint>
#include <string>
// Test games only (twin::Active): what acts on this machine's picture, by whatever way.
//   twin-view-trace:<label>   a new window: forgets the last one, takes the camera as it is now as the state of rest
//   twin-view-trace:off
// 1. 5271C0 delivers every link of the level's scripts. Each command to an entity that touches the picture, the camera or the pad is noted with its class, the
//    entity, the pin, and the entity and output it came from.
// 2. Every frame the shown camera, its behaviours and the camera manager are compared with the state of rest: each word that changed, with the range it went
//    through. A window in which the partner does nothing says what changes by itself.
// Status ownership.viewTrace; the commands also in the log.
namespace aimp {
void ViewTraceInstall(uintptr_t base);
void ViewTraceFrame();
const char* ViewTraceTwinCommand(const std::string& command);
std::string ViewTraceJson();
}
