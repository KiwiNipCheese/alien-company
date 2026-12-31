#pragma once
#include <cstdint>
#include <string>

namespace aimp {

// Twin-only experiment on the retail engine's dormant native message layer. With AIMP_TWIN and [twin] native_net_capture=1
// it attaches a recording transport to both native message owners while the
// engine stays the host (the transport answers "host" and lets the request
// buffer dispatch locally, which is exactly the no-transport path), observes
// NetSend 62A290 and the relay 62A810, and writes what the engine emits to
// aimp-agent\native-net.json and aimp-agent\native-net-events.log. Nothing is
// sent anywhere. Inert otherwise.
void NativeNetCaptureInstall();             // BootThread, after MinHook init
std::string NativeNetCaptureStatusJson();   // status.json block; "null" when inactive
// True when this experiment's recording transport for `list` (0 request, 1
// apply) is attached to `owner`. Its transports then also forward the
// production event relay (game/native_event_relay.h), which does not attach
// its own.
bool NativeNetCaptureOwnsTransport(int list, uintptr_t owner);

// [twin] native_net_inject = 1 (separate knob, e.g. on the client): mailbox
// command twin-native-apply:B<id>:<hex> runs one apply message through its own
// native receive function on the START_NEXT_FRAME thread, as 62A520 would for
// a received message, and logs the outcome. Experimental; log only.
const char* NativeNetCaptureCommand(const std::string& command);

} // namespace aimp
