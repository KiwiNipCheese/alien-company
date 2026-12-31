#pragma once
#include <cstdint>

namespace aimp {
// The orange blinking of what a prompt works. A UI_Icon names its models by `highlight_geometry`, and the game takes every part under them: 16B530,
// when the prompt comes up, asks 16B410(entity, list) for each, which adds the entity if it can be drawn and then goes through its children. A door's
// prompt (Door_Package USE_PanelIcon) names its two Door_Mechanisms whole, and a keypad's tool is one of their parts: nobody sees it as long as it is
// not in use, and its own user has no prompt. In the PARTNER's hand it blinked with the wall unit.
// A device's tool (world_animation.h kPropDevices) is never on that list; the wall unit and everything else stay on it.
void PromptMarkInstall(uintptr_t base);
unsigned PromptMarkLeftOut();                 // how many times a tool was left out; twin status copyTraversal.props.unmarked
}  // namespace aimp