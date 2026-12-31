// Keep the production Pickup parser and host entitlement ledger in the
// lifecycle fixture; no live native consumer is replaced by this test build.
#include <windows.h>
DWORD WorldReplayTestTick();
#define GetTickCount WorldReplayTestTick
#include "../src/net/pickup_channel.cpp"
#undef GetTickCount
