#pragma once
#include <cstdint>

// This machine's own player held by a device that never began. A device's script holds its user with an Interaction (start 1AC7D0): the
// interaction's script pair goes to body+427C/+4280, and two of the body's controls are locked in that pair's name (3ACD10, body+3C84).
// Only the interaction's own stop gives them back (1AC8B0, 3ACDD0), and the script asks for it at the END of the animations. When a step
// before the first animation is lost, there is no end: a client pressed "use the hacking tool" 0.6 s after its partner had left the same
// keypad, while the tool still answered to the partner's copy, and every input but the pause menu was dead for good (TECH_COMMS). The cause is mended in full_player_traversal.cpp; this is the way out for whatever is lost next time.
//
// A device in use always animates its user (body+3570/+3574 a command, or +36C the authored action). An interaction that has gone without
// for kStuckMs is ended by its own stop pin: the script's own way out follows (HUD, camera, tool, weapon). The decisions, without the engine.
namespace aimp::own_interaction {
constexpr uint32_t kLeaf = 0x427C, kParent = 0x4280;
constexpr uint32_t kStop = 0x04004FE5u;              // the pin stop_interaction
constexpr uint32_t kStuckMs = 8000, kToldMs = 20000; // of the session's clock: a pause does not count
constexpr uint32_t kHacking = 0xB694176Du, kHackingTool = 0x928A3A9Fu;   // KeyPadHacking: its Interaction, its tool (hidden, it says it is done)
// Interactions of devices whose user is animated from the first step to the last, without a screen of their own that could stand open
// (exports of all 17 session levels; ids are per composite definition). A terminal, a rewire box and a minigame have one: only told.
constexpr uint32_t kDevices[] = {
    kHacking, 0x08CB14C9u, 0xED2A6D83u, 0xD0FD9417u, 0x890617ECu, 0xC8407A18u,      // keypad: hack, card / code; levers; save terminal; cutting; brace
    0xF36FD11Du, 0xCF38CE9Fu, 0xC42A168Eu, 0x1A4B32AEu,                              // push buttons, the small button, the record unit
    0x381C9B9Du, 0x0DC09F7Bu, 0x1F466D53u,                                           // cranks
    0x9AA199A9u,                                                                      // a vent's climb (vent_y075)
};
inline bool Device(uint32_t leaf) { for (const auto d : kDevices) if (d == leaf) return true; return false; }
// The stop pin alone leaves a device where its use stood. Where its script has a way out of its own, that one is run too (a player who is hit or presses
// "back" takes it): the station puts the card away, lets its animation run out and offers itself again (LogicGate_3); the keypad hides its tool.
struct WayOut { uint32_t interaction, leaf, pin; };
constexpr uint32_t kStation = 0xD0FD9417u, kCutting = 0x890617ECu;
constexpr WayOut kWaysOut[] = {{kHacking, kHackingTool, 0x463C7758u}, {kStation, 0xF28C1F48u, 0xD9D0CA29u}};
// ... and whatever the script did: the prompt that was pressed is on again kIdleMs later, or it is switched on. Many a device switches its prompt off with
// the press and on again with the end of the animation that never came (save station, small button, cutting panel, generator).
constexpr uint32_t kIdleMs = 3000, kPinEnable = 0x2B1E8456u, kPinShow = 0xED66A970u, kIconOn = 0x80u | 0x400u;
constexpr uint32_t kCutDone = 0x9B437B6Fu;           // CuttingPanel_Small, around it: the panel is cut (by the partner, meanwhile): its prompt stays off
// A station waits, with its user in the middle of the animation, for the answer of its Checkpoint (finished_saving, cancelled_saving). It takes 6.3 s in all.
constexpr uint32_t kStationMs = 20000;
enum class Step : uint8_t { None, Free, Tell, Late };
struct Watch {
    uint32_t leaf = 0, parent = 0, since = 0, begun = 0; bool told = false;
    Step See(uint32_t l, uint32_t p, bool animated, uint32_t now) {
        if (!l || l != leaf || p != parent) begun = now;
        else if (l == kStation && animated && now - begun >= kStationMs) { begun = since = now; return Step::Late; }
        if (!l || animated || l != leaf || p != parent) { leaf = l; parent = p; since = now; told = false; return Step::None; }
        if (Device(l) && now - since >= kStuckMs) { since = now; return Step::Free; }       // again, should it still hold
        if (!told && now - since >= kToldMs) { told = true; return Step::Tell; }
        return Step::None; }
};
// The player went down (game/spectate.h) with a device in its hands: a downed player uses nothing. The device is let go by its own way out at once, and what is
// left of the animation is ended before the body is taken away; else the device would stay with a player that lies somewhere else, and its user would be put back
// at it. Not while an enemy has hold of the player: that grab has an end of its own.
constexpr uint32_t kDownRetireMs = 500, kDownAgainMs = 1000;
struct Down {
    enum class Do : uint8_t { None, Stop, Retire };
    uint32_t stopAt = 0, request = 0, since = 0;
    Do See(bool down, uint32_t leaf, uint32_t playing, bool grabbed, uint32_t now) {
        if (!down) { *this = {}; return Do::None; }
        if (leaf && (!stopAt || now - stopAt >= kDownAgainMs)) { stopAt = now ? now : 1; return Do::Stop; }
        if (!playing || playing != request || grabbed) { request = playing; since = now; return Do::None; }
        if (now - since < kDownRetireMs) return Do::None;
        since = now; return Do::Retire;
    }
};
}  // namespace aimp::own_interaction
