#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

// Copies for finding bugs ([share] saves, logs; both games). Beside the game, in aimp-share:
//   saves\         every save the host's game writes in a session and every image a friend joins with, on both PCs (the newest 20)
//   partner-logs\  the other player's aimp.log as it grows, and what is still missing here of its earlier logs, startup log and crash record
// Files, packing and hashing run on a thread of their own (net/share_engine.h); this side only hands datagrams over, 16 KB/s at most, and none
// unless the session plays and the link has room. Nothing here ever waits, and a failure is one line in the log.
namespace aimp {
// Session tick of a networked game. peer: the admitted partner while the session plays, else 0 (a load, an admission, a level change).
void ShareTick(uint64_t peer, bool hosting, uint32_t rttMs, uint32_t leastRttMs);
// True: it was one of ours (taken from the admitted partner only).
bool ShareReceive(uint64_t sender, const uint8_t* data, size_t size);
void ShareStop();
// The game's save request (3A90B0): manual for a save station. Then its FileWrite, once it has succeeded. Any thread.
void ShareNoteSaveRequest(bool manual);
void ShareSaveWritten(const char* file, const void* data, int32_t size);
// The world a friend joins with: made on the host, verified on the friend's side.
void ShareJoinImage(const uint8_t* bytes, size_t size, bool host);
// On screen for a few seconds at the first connection of this process.
bool ShareNotice();
std::string ShareJson();
}
