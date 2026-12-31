#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace aimp::file_digest {
// SHA-256 of whole installed files (AI.exe, this DLL, TECH_COMMS COMMANDS.PAK,
// level model metadata) for the build/asset identity checks.
//
// Each file version is read and hashed once per process. The cache key is the
// path plus the open file's volume serial, file index, size, last-write and
// change time; it is read from the same handle before and after hashing, and a
// file that changed meanwhile is refused and not cached. A later call for an
// unchanged file costs one CreateFile + two metadata queries (~0.08 ms) instead
// of reading and hashing it: the three build files of one identity check took
// 51 ms read whole and hashed, 29 ms streamed, 0.24 ms cached (with SHA extensions; a CPU without them hashes 3-4x slower).
// Thread-safe. Files are streamed in 1 MiB blocks (no whole-file buffer).
using Digest=std::array<uint8_t,32>;
constexpr uint64_t DefaultLimit=100ull*1024*1024;

// Files of 1..limit bytes only: an empty or larger file is refused, as the
// previous whole-file readers did.
bool Sha256(const std::string& path,Digest& out,uint64_t limit=DefaultLimit);

// Hashes these files into the cache on one background thread (low CPU, I/O
// and memory priority) and returns at once. Call it early (boot), so the first
// identity check on the Present thread is a cache hit.
void Prefetch(const std::string* paths,size_t count,uint64_t limit=DefaultLimit);

struct Stats {uint32_t hits=0,misses=0,refused=0,prefetched=0;uint64_t hashedBytes=0;uint32_t hashedMs=0;};
Stats Read();
std::string StatsJson();
// Offline tests only.
void ResetForTest();
}
