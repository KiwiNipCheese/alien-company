#pragma once
#include <cstdint>

namespace aimp {

// ---------------------------------------------------------------------------
// Find the instruction that writes a given address.
//
// Writing a character's transform at +0x470 does nothing: the value is restored
// the very next frame, which means that field is where the character's movement
// system publishes its result rather than something that drives it. Puppeting a
// character therefore has to happen further upstream -- and the way to find
// upstream is to ask the CPU who the author is.
//
// A hardware breakpoint does this precisely. DR0 holds the address, DR7 arms it
// for a 4-byte WRITE, and the moment anything stores there the thread raises a
// single-step exception after that instruction completes. EIP is the resume
// address immediately following the writer; opening that location in a
// disassembler identifies the preceding store without guessing at ownership.
//
// Two wrinkles worth knowing about:
//
//   * Debug registers are PER THREAD, and we do not know which thread animates
//     characters. So the breakpoint is installed on every existing thread in
//     the process, including the Present thread via a helper, and whichever one
//     hits reports itself.
//
//   * The handler must not swallow exceptions that are not ours. It checks DR6
//     for the specific register that fired and passes everything else straight
//     through, so the game's own exception handling is untouched.
// ---------------------------------------------------------------------------

// Watch 4 bytes at `addr` for writes; `label` is used in the log. Reports each
// distinct writing instruction once, up to a small cap, then disarms itself so
// a hot field cannot flood the log or slow the game to a crawl.
bool WriteWatchArm(uintptr_t addr, const char* label);

// Remove the breakpoint from every thread.
void WriteWatchDisarm();

bool WriteWatchActive();

// Called every frame from the render thread. Prints anything the handler
// buffered and performs the real disarm -- neither of which is safe to do from
// inside an exception handler.
void WriteWatchPoll();

} // namespace aimp
