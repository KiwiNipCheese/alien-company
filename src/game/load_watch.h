#pragma once
#include <cstdint>
#include <string>

// A level whose characters never come: the log says what the engine still waits for (load_watch_policy.h), and the status holds it for the test games' look.
namespace aimp {
void LoadWatchFrame(uintptr_t base);      // the main thread's frame (script_lock_guard.cpp, 3A8460): the engine's own checks are asked where the engine asks them
std::string LoadWatchJson();
const char* LoadWatchTwinCommand(const std::string& command);      // twin only: twin-load-watch:now: the line, whatever there is. [twin] hold_bodies = 1: no body is ever made
}
