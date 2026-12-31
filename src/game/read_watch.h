#pragma once
#include <cstdint>

namespace aimp {

// Hardware READ/WRITE census on one address, using debug register 1 so it can
// coexist with write_watch.cpp (which owns DR0). Every access records the
// resume EIP once and counts repeats; nothing is skipped or repaired. Use it to
// answer "which code consults this byte, and in which phase" without patching.
bool ReadWatchArm(uintptr_t address, unsigned lengthBytes, const char* label, volatile long* phaseFlag);
void ReadWatchDisarm();
bool ReadWatchActive();
// Render thread: logs newly seen sites; a summary is logged on disarm.
void ReadWatchPoll();

// The sites of the current or most recent census, kept until the next arm.
// `eip` is the resume address (one instruction past the access).
struct ReadWatchSite { uintptr_t eip = 0; unsigned long thread = 0; long hits = 0; };
struct ReadWatchSummary { uintptr_t address = 0; long hits = 0, sites = 0, overflow = 0; unsigned long elapsedMs = 0; };
size_t ReadWatchSites(ReadWatchSite* out, size_t max, ReadWatchSummary* summary = nullptr);

} // namespace aimp
