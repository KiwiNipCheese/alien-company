#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// One player at a device at a time ([net] device_in_use, default 1; net/device_in_use_wire.h, DIU1). The partner's game says which prompt's
// device holds its player. Here the game's own question before a use, UI_Icon's can_be_used (4F0530, asked by 16BFE0 at 16C48D alone), is
// then answered with no: the prompt shakes its head as for a full inventory (3A2AB0, output start_fail) and nothing begins. A line on the
// screen says why, also while this player only looks at the prompt. Which prompts: device_catalog.h `hold` (tools/trigger-manifest/devices.py).
void DeviceInUseInstall(uintptr_t base);
bool DeviceInUseHooked();                                          // 4F0530 no longer begins with its own bytes (lift_rides.cpp asks)
void DeviceInUsePressed(uintptr_t base, uintptr_t entity);         // door_trace.cpp UiStart: the HUD's own press, no beat or lift request done for the partner
void DeviceInUsePhase(uintptr_t base, void* manager, unsigned mode);         // door_trace.cpp ProcessTriggers
void DeviceInUseReset();
void DeviceInUseTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay);
bool DeviceInUseReceive(uint64_t sender, const uint8_t* data, unsigned size);
bool DeviceInUseNotice();                                          // the line is due (render/hud_notice.cpp); any thread
std::string DeviceInUseJson();
}  // namespace aimp
