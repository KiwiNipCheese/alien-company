#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

// aimp-crash.txt beside aimp.log: what the process died of.
//
// Written once, when an exception reaches the process's last filter (UnhandledExceptionFilter): never for an exception somebody handles, and the
// outcome is untouched (the filter the game or Steam installed runs after it, else Windows' own handling). A thread that waits from the start does the
// writing, with system calls on memory laid out beforehand: no heap, no CRT, no lock, and no read that can fault. The dying thread waits for it 3 s at most.
// Names only as "module+offset"; no folder and no user name.
//
// Not seen by it: __fastfail (0xC0000409: a broken stack cookie, abort() inside another module), a process ended from outside, a hang.
namespace aimp::crash_record {

using HookFn = bool (*)(void* target, void* detour, void** original);
using LogFn = void (*)(const char* line, unsigned length);

// folder: where the file goes. hook: patches KERNELBASE's SetUnhandledExceptionFilter, so that whoever installs a filter later (the game's CRT takes
// all of them away before it reports a pure virtual call) goes behind this one; may be null. log: one line for aimp.log, flushed to the disk; may be null.
bool Install(const char* folder, HookFn hook, LogFn log);
// Once the hook is live (hooks may be activated in a batch).
bool Arm();

// What the mod was doing. String literals only: the pointer is kept.
inline std::atomic<const char*> g_phase{"none yet"};
inline std::atomic<uint32_t> g_phaseThread{0};
inline void Phase(const char* literal) { g_phase.store(literal, std::memory_order_relaxed); }
// The rarer events: the last sixteen are written, newest first, with their age and thread.
void Note(const char* literal, uint32_t a = 0, uint32_t b = 0);

// The file a thread is finishing (game/file_reader_note.h). path: as the engine keeps it; only the name after the last slash is taken. The slot for FileEnd, or -1.
int FileBegin(uint32_t object, uint32_t owner, uint32_t ownerType, uint32_t callback, const char* path, unsigned size);
void FileEnd(int slot);

// Offline test and twin lever.
unsigned Records();
}