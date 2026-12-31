#pragma once
#include <cstdint>
#include <string>
namespace aimp {
// Twin testbed item levers (twin builds only: twin.cpp Command routes them and
// refuses them without AIMP_TWIN). The radial menu is not scriptable, so a
// scenario drives the retail functions the radial menu and the held graphs call,
// on this process's OWN player only (never the copy):
//   twin-give:<item>[:<n>]  3AA4E0 grant -> 39BB20 (native capacity/row/callbacks)
//   twin-select:<item>      3D4520(inventory,row), the radial pick: a held item
//                           (classes 3/7/8) queues +3BF0/+3BF4 for the player's
//                           selection update (27EDE0), a weapon selects natively
//   twin-ammo:<kind>        3AD7E0(weapon,kind): the selected firearm's ammunition type
//   twin-select:slot<N>     3D7860(controller,N,draw,0) as full_player_equipment's
//                           copy apply does (slot 10 holsters)
//   twin-use                38EB50 use of the selected item (medkit: 3C3670 ->
//                           3BBBB0 heal, then 38DEA0 debit)
//   twin-use:activate       39CB30 the held graph's OnActivate entry
//   twin-throw              3D4830 throw of the selected held item (camera aim)
// The hooked entries (38EB50 full_player_heal, 39CB30 full_player_held, 3D4830
// full_player_thrown) are called through their detours, exactly as a local use
// reaches them, so the heal source and the thrown census record the use.
// None of this reaches the host's copy: the copy follows the friend's equipment
// (Equipment940) and presented input, so a scenario throws/uses with the pad
// after a twin-select and keeps these levers as the diagnosis path.
// Commands only fill a mailbox; every native call runs in the 52CE20 frame pass
// (trigger_phase.h, Frame only) under the CATHODE critical section.
const char* TwinItemsCommand(const std::string& command);
void TwinItemsPhase(uintptr_t base,void* manager,unsigned mode);
// Status block "items": both players' inventories (own and copy), the
// recent lever results, the thrown census and the medical lane.
std::string TwinItemsJson();
}
