#pragma once
#include <cstdint>
#include <string>

// Keeps a game process from writing its Steam Cloud saves.
//
// Used by the twin testbed (both hidden copies) and by a multiplayer CLIENT in
// normal play: a client plays the host's checkpoint, so its own autosaves would
// overwrite the friend's campaign slots (CHSVnn, PROGRESSION) with the host's
// world. Writes are dropped and reported as successful; reads are untouched.
//
// ISteamRemoteStorage012 slots, confirmed from the game's own call sites:
// 0 FileWrite, 2 FileForget, 3 FileDelete, 6 FileWriteStreamOpen; 8/9
// FileWriteStreamClose/Cancel only end a pass-through stream (the retail game
// never streams, so they are bookkeeping for the in-flight count).
//
// While writes pass through (a host saves normally) the guard also reports
// whether a Cloud write is inside the original call right now, so an automatic
// relaunch (core/relaunch.cpp) never ends the process in the middle of a save.
namespace aimp::save_guard {

// Patch the interface once SteamAPI_Init has run (idempotent, cheap to repeat).
// `storage` overrides the SteamRemoteStorage() lookup (tests).
bool Install(void* storage = nullptr);
// PROGRESSION.ais, the account's one file for settings, unlocks and statistics (game/progress_guard.h): true = this write is held back, because this process has not
// read that file. Asked by both hooks on FileWrite (here and save_probe.cpp, which is there in every game, host or not); `storage` is the interface they are called on.
bool HoldsProgress(void* storage, const char* file);
void NoteRead(const char* file, int bytes);           // every FileRead result
// Twin only ([twin] profile_file = <path> | damaged:<path> | none): what this instance reads as its PROGRESSION.ais instead of the account's.
void SetTwinProfile(const std::string& path);
bool TwinProfileNone();
int TwinProfileRead(const char* file, void* data, int capacity, int original);
// true also installs it: until 0.10.27 a host had it only through auto_relaunch, and with that off "blocked" was a word in the log.
// `foreign`: because another world than this account's campaign is played (the twins block theirs always): the player is told of each save that is dropped.
void SetBlocked(bool blocked, bool foreign = true);
// Twin testbed: nothing ever reaches this account's Cloud, whatever SetBlocked says. A write that would be let through on a player's PC is counted (Stats::allowed)
// and kept aside instead (SetCaptureDirectory).
void SetTwinHold();
void TwinForgetCaptured();            // what was kept while both played was dropped on a player's PC
// A save of this player was dropped in the last seconds, and nothing else keeps it.
bool NotSavedNow();
bool Blocked();
bool Exists(const char* file);        // ISteamRemoteStorage012 slot 10, FileExists; false before NoteStorage
void NoteStorage(void* storage);      // the interface, from whoever has it first (Install, the save probe)

// A session that began with a save that is not the account's newest one ([net] checkpoint = MSSVnn): its writes are blocked, and CHSV00/CHSV01 on the
// disk belong to the player's campaign. The game reads them all the same: "load the last save" (3A8F60) takes the image in memory only while that is no
// picture of a level left by a lift (+29A), else the slot file. From SessionBegin on a read of a CHSV file is answered with this session's newest save:
// the last CHSV write that was dropped, or what the session began with.
void SessionBegin(const void* source, size_t size);
bool SessionKept();
int SessionRead(const char* file, void* data, int capacity, int original);   // FileRead result filter
struct Stats
{
    bool installed = false, failed = false, blocked = false;
    unsigned writes = 0, deletes = 0, streams = 0, passed = 0;
    unsigned inFlight = 0;          // pass-through write/forget/delete calls not yet returned
    unsigned openStreams = 0;       // pass-through write streams opened and not closed
    unsigned long long lastWriteTick = 0;   // GetTickCount64 when the last pass-through write returned
    char last[64] = {};
    unsigned progressHeld = 0, progressPassed = 0; bool progressRead = false;
    unsigned allowed = 0;           // twin only: writes a player's PC would have let through
    unsigned captured = 0, capturedReads = 0;   // twin save capture (below)
    int capturedNewestSlot = -1;
    unsigned sessionBytes = 0, sessionWrites = 0, sessionReads = 0;   // SessionBegin: what is kept now, newer saves since, reads answered
};
Stats Read();
std::string Json();

// Twin testbed only ([twin] capture_saves=1, core/twin.cpp): a BLOCKED write of
// a save file (*.ais) is also kept in `directory` (the twin instance's own
// aimp-agent\twin-saves, never the Steam folder), and later reads of that file
// in this instance (including a relaunched child) return the kept bytes, so a
// twin host can "save" at a terminal and reload that save after a death. The
// newest kept CHSVnn is recorded for the session's checkpoint-slot choice.
// Empty directory: off (production). `fresh` deletes earlier captures.
void SetCaptureDirectory(const std::string& directory, bool fresh);
// FileRead result filter: the kept bytes of `file` if any (bounded by capacity),
// else `original`.
int CapturedRead(const char* file, void* data, int capacity, int original);
// 0/1: the CHSV slot of the newest kept checkpoint; -1: none (or capture off).
int CapturedNewestCheckpointSlot();

} // namespace aimp::save_guard
