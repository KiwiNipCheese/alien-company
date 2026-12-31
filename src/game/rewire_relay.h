#pragma once
#include <cstdint>
#include <string>

namespace aimp {
// Host-owned Rewire toggles ([net] rewire_relay, RWR1 net/rewire_wire.h).
//
// A player's Rewire UI toggle is the pair of UI events the Rewire screen posts (43F4C0 power on / 435E60 power
// off, both through 930640 with kind 0x200003/0x200004): one to the RewireSystem (+280 113DD0: state byte
// [[entity+20]]+5 and its on/off output 4D2F60/4D2F90) and one to the system's RewireLocation (+280 114270:
// the location's power counter [[entity+20]]+4 and its power_draw output 4D2FE0/4D3010), carrying the system's
// key. Both handlers are hooked; only UI-kind events (0x200000) 3/4 are considered.
//   client  its own toggle is refused at both handlers (no byte, no output, no counter) and sent as a Request;
//           a host Toggle is applied by posting the same two UI events, which the handlers let through
//           (an expected mark per entity and event: the relayed apply never loops back as a new toggle).
//   host    its own toggle runs natively and is relayed as a Toggle; a friend's Request is checked (system
//           and location resolve, the location holds the system, not already there, the power budget) and
//           applied by posting the UI's two events, relayed once its system handler actually ran.
// Script-driven writes (turn_on_system +398 113C50 / turn_off_system +39C 113C60: the byte only, no output)
// are not touched: each machine's own script runs them, as retail.
bool RewireRelayInstall(uintptr_t base);
void RewireRelayReset();
// Session thread: side, outbox (requests, answers, toggles).
void RewireRelayTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay);
bool RewireRelayReceive(uint64_t sender,const uint8_t* data,unsigned size);
// CATHODE frame pass (door_trace.cpp ProcessTriggers): host applies requests, client applies toggles, twin levers.
void RewireRelayPhase(uintptr_t base,void* manager,unsigned mode);
// Twin-only levers (twin.cpp, "twin-rewire-"):
//   twin-rewire-toggle:<system>:<location>:<0|1>  this machine's Rewire UI toggles the system (the same two
//       930640 posts as the UI's power on/off). An entity is its engine key "<leaf>.<parent hash>" (hex; the
//       mailbox's 64 characters hold two keys, not two full paths) or a dotted full path.
//   twin-rewire-watch:<system>:<location>          report the pair in status rewire.watch
//   twin-rewire-watch:clear
const char* RewireTwinCommand(const std::string& command);
std::string RewireRelayJson();
}
