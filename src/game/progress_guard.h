#pragma once
#include <cstdint>
#include <cstring>

// Whether this process may write PROGRESSION.ais, the one file of the account with the settings, the unlocks and the statistics of all campaigns. Pure
// (tools/test_progress_guard.cpp). The game reads it when the player presses A at the title and writes it out of memory with every checkpoint. The mod can load a
// world for both before that press; the file is then never read, and what is written is memory nobody has filled (host_profile: default
// settings, filler bytes, hardly any progress). So: no write before this process has read the player's own file, or there is none. Always on, on every side.
namespace aimp::progress_guard {
inline bool IsProgress(const char* file) { return file && !_stricmp(file, "PROGRESSION.ais"); }
struct Guard {
    bool read = false;                    // the file's own bytes have come into this process, or it was made here: what is in memory is the player's own
    unsigned held = 0, passed = 0;
    void Read(const char* file, int bytes) { if (IsProgress(file) && bytes > 0) read = true; }
    // `exists`: Steam has the file. True: the write may go on.
    bool Write(const char* file, bool exists) {
        if (!IsProgress(file)) return true;
        if (read || !exists) { read = true; ++passed; return true; }      // a new player: from this write on Steam has a file, and it is this game's
        ++held; return false; }
};
// Before the mod's first load the game runs its own beginning ([net] read_profile_first): it lists the saves of the account and reads that file.
struct Start {
    enum class Do : uint8_t { Wait, Ask, Go };
    uint64_t since = 0; bool asked = false, done = false; const char* why = "";
    static constexpr uint64_t kLimitMs = 20000;      // then the first load comes all the same; the guard above still holds
    // `taken`: the game has its profile (its own +ACB, also after the player's press); `rests`: its save manager does nothing; `over`: what was asked for has ended.
    Do Step(bool wanted, bool world, bool taken, bool rests, bool over, uint64_t now) {
        if (done) return Do::Go;
        if (!since) since = now ? now : 1;
        const char* end = !wanted ? "off" : world ? "a_world_is_loaded" : taken ? "read" : asked && over ? "not_read" : now >= since + kLimitMs ? "too_late" : nullptr;
        if (end) { done = true; why = end; return Do::Go; }
        if (asked || !rests) return Do::Wait;
        asked = true; return Do::Ask; }
};
}  // namespace aimp::progress_guard
