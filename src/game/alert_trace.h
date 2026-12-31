#pragma once
namespace aimp {
// Twin testbed only (twin::Active()): log the callers of native SetAlertness
// so a scenario can see what escalates an NPC. Never changes the call.
void AlertTraceInstall();
unsigned AlertTraceCalls();
// Oldest first: the last transitions of any NPC's alertness seen by the trace.
struct AlertTraceRow {unsigned actor=0,before=0,after=0,caller=0,tick=0;};
unsigned AlertTraceRead(AlertTraceRow* out,unsigned capacity);
}
