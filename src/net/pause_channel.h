#pragma once
#include <cstdint>
#include <string>

// Co-op pause ([net] pause_sync; policy and wire in net/pause_sync.h, the native menu in
// game/pause_native.h, the frozen session clock in core/session_clock.h).
namespace aimp {

// Once per Session::Tick, after the packet drain and before any channel judges a deadline.
// connected: an admitted load cycle with `peer`.
void PauseChannelTick(bool connected, uint64_t peer);
// A PSE1 datagram (true when it was one, used or not). Only `admittedPeer` is heard.
bool PauseChannelReceive(uint64_t sender, const uint8_t* data, unsigned size, uint64_t admittedPeer);
// twin-pause:1 / twin-pause:0 (agent_control.cpp, twin testbed): this player opens / resumes
// its own pause menu, as its player would.
const char* PauseChannelScript(bool open);
bool PauseChannelFrozen();
std::string PauseChannelJson();

} // namespace aimp
