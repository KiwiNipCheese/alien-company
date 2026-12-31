#pragma once
namespace aimp {
// Polls a bounded local mailbox on the same Present path as existing probes.
void AgentControlPoll();
bool AgentControlHealthHoldActive();
}
