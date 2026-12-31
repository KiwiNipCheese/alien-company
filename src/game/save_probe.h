#pragma once
#include <cstdint>

namespace aimp {

// ---------------------------------------------------------------------------
// Finding the game's save/load machinery.
//
// Alien: Isolation does not write save files with CreateFile -- they live in
// Steam's cloud folder (userdata\<id>\214490\remote) as fixed-size .ais blobs:
//
//   CHSV00.ais / CHSV01.ais   2 MB   checkpoints, written alternately so a
//                                    crash mid-write cannot destroy both
//   MSSV01..03.ais            1 MB   manual//slot saves
//   PROGRESSION.ais          10 KB   unlocks and cross-playthrough state
//
// AI.exe references "SteamRemoteStorage", ".ais", "CHSV", "MSSV" and
// "PROGRESSION" internally, and steam_api.dll ships
// STEAMREMOTESTORAGE_INTERFACE_VERSION012 -- so saving goes through
// ISteamRemoteStorage::FileWrite, not the filesystem.
//
// That is a gift: FileWrite is a single choke point that every save must pass
// through. Hooking it tells us WHEN the game saves, WHICH slot it picks, how
// big the blob is, and -- the actual objective -- the return address inside
// AI.exe that asked for it. From there the enclosing routine is the thing a
// "save anywhere" hotkey has to call.
//
// Ordinary saves are observed unchanged. Explicit recorded-host replay may
// supply its immutable CHSV01 read image to the exact native loader; FileWrite
// always reaches the original and user save files are never replaced.
// ---------------------------------------------------------------------------
bool SaveProbeInstall();
// The mod's own look at a file of the account: not a read of the game's (save_guard::NoteRead). Bytes read, 0 or less: none.
int SaveProbeReadOwn(const char* file, void* data, int capacity);

// Log what has been seen so far: every slot file written or read this session,
// with the call sites that did it. Bound to a hotkey so it can be asked at any
// point without restarting.
void SaveProbeReport();

// True once at least one FileWrite to a save slot has been observed.
bool SaveProbeSawWrite();

} // namespace aimp
