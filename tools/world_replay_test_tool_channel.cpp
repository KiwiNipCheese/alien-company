// Keep the production Tool parser, admission and completion state machine in
// its own translation unit. Only the fixture clock/native boundaries differ.
#include <windows.h>
DWORD WorldReplayTestTick();
#define GetTickCount WorldReplayTestTick
#include "../src/net/tool_channel.cpp"
#undef GetTickCount
