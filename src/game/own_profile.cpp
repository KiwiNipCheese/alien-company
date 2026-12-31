#include "game/own_profile.h"
#include "game/save_guard.h"
#include "game/save_probe.h"
#include "game/progress_guard.h"
#include "game/character_spawn.h"
#include "core/config.h"
#include "core/code_signature.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace aimp { namespace {
constexpr uint32_t kWorld = 0x12F0C88, kSection = 0x12F1910, kFiles = 0x17E4684, kFilesSection = 0x17E4708;
constexpr uint32_t kLooksRight = 0x372950, kSum = 0x533C10;
constexpr uint32_t kBegin = 0x38C6B0, kStateFour = 0x3B8F30, kStateFive = 0x3C2CC0;
// Save manager ([world+78]): +820 state, +824 its list of files is there, +AC0/AC8/AC9/ACA requests, +ACB the profile has been taken over, +B48 achievement
// statistics (+D0 of them: m_max_completion, a float).
constexpr uint32_t kState = 0x820, kCatalog = 0x824, kTaken = 0xACB, kCompletion = 0xB48 + 0xD0;
constexpr float kMark = 0.4242f;
OwnProfile state = OwnProfile::Idle; const char* why = "idle"; bool skip = false; unsigned reads = 0;     // Session thread
progress_guard::Start first;
struct Signature { uint32_t rva; uint8_t bytes[8]; };
constexpr Signature kSignatures[] = {{kLooksRight, {0x56, 0x57, 0x8B, 0xF1, 0xE8, 0xC7, 0x09, 0x1C}}, {kSum, {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x1C, 0xA1, 0x90}}, {kStateFour, {0x81, 0xEC, 0x6C, 0x01, 0x00, 0x00, 0x56, 0x8B}}, {kStateFive, {0x56, 0x8B, 0xF1, 0x8B, 0x4C, 0x24, 0x08, 0x8B}}};
// push -1; push <seh>; mov eax,fs:[0]; ...; push ecx; push esi: the handler's address moves with the image.
constexpr uint8_t kBeginTail[] = {0x64, 0xA1, 0x00, 0x00, 0x00, 0x00, 0x50, 0x64, 0x89, 0x25, 0x00, 0x00, 0x00, 0x00, 0x51, 0x56, 0x68};
uintptr_t Base() { return reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr)); }
bool Word(uintptr_t at, uintptr_t& out) { if (!at) return false; __try { out = *reinterpret_cast<const uintptr_t*>(at); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
uintptr_t Manager() { uintptr_t world = 0, manager = 0; return Word(Base() + kWorld, world) && Word(world ? world + 0x78 : 0, manager) ? manager : 0; }
bool Rests(uintptr_t m) {
    __try { return m && !*reinterpret_cast<const uint32_t*>(m + kState) && *reinterpret_cast<const uint8_t*>(m + kCatalog) && !*reinterpret_cast<const uint8_t*>(m + 0xAC0) &&
        !*reinterpret_cast<const uint8_t*>(m + 0xAC8) && !*reinterpret_cast<const uint8_t*>(m + 0xAC9) && !*reinterpret_cast<const uint8_t*>(m + 0xACA); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Supported() {
    const auto base = Base();
    __try { for (const auto& s : kSignatures) if (!code_signature::MatchesHere(reinterpret_cast<const uint8_t*>(base + s.rva), s.bytes, sizeof(s.bytes), base + s.rva)) return false;
        const auto* begin = reinterpret_cast<const uint8_t*>(base + kBegin); return begin[0] == 0x6A && begin[1] == 0xFF && begin[2] == 0x68 && !std::memcmp(begin + 7, kBeginTail, sizeof(kBeginTail)); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
// Without a file the game would make a new one out of memory, which is the very thing to avoid. Steam is asked; the game's own list of the save files
// ([[17E4684]+4F8]: +2AC the rows, 16C bytes each, the name first; +2B0 how many; what 659D90 walks) goes to the log.
bool ListNames(uintptr_t base, char (&out)[200]) {
    out[0] = 0; auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kFilesSection); bool ok = true; EnterCriticalSection(section);
    __try {
        const auto files = *reinterpret_cast<uintptr_t*>(*reinterpret_cast<uintptr_t*>(base + kFiles) + 0x4F8); const auto rows = *reinterpret_cast<uintptr_t*>(files + 0x2AC);
        const auto count = *reinterpret_cast<uint32_t*>(files + 0x2B0); size_t at = 0;
        for (uint32_t n = 0; n < count && n < 32; ++n) { const auto* name = reinterpret_cast<const char*>(rows + n * 0x16C);
            for (unsigned k = 0; k < 24 && name[k] >= 0x20 && name[k] < 0x7F && at + 2 < sizeof(out); ++k) out[at++] = name[k];
            if (at + 2 < sizeof(out)) out[at++] = ' '; }
        out[at] = 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; }
    LeaveCriticalSection(section); return ok; }
bool FileThere(uintptr_t base) {
    char names[200]; const bool read = ListNames(base, names), there = save_guard::Exists("PROGRESSION.ais");
    const auto m = Manager(); uintptr_t slots = 0; Word(m ? m + 0xACE - 2 : 0, slots);
    AIMP_INFO("own profile: PROGRESSION.ais in the Steam Cloud=%d; the game's own list: %s; newest slot %d", int(there), read ? names : "not read", int(int8_t(slots >> 16))); return there; }
// The file, looked at with the game's own two tests (3C2CD3..3C2D21), before the game itself is asked: one it does not accept makes it put up a question, and the
// player would stand before that instead of joining.
enum class File { None, Sound, Damaged };
File Look(uintptr_t base) {
    alignas(16) static uint8_t bytes[0x2800 + 0x100]; std::memset(bytes, 0, sizeof(bytes));
    const int size = SaveProbeReadOwn("PROGRESSION.ais", bytes, 0x2800);
    if (size <= 0) return save_guard::Exists("PROGRESSION.ais") ? File::Damaged : File::None;
    __try {
        const auto word = [](uint32_t at) { return *reinterpret_cast<const uint32_t*>(bytes + at); };
        if (word(4) != 4 || !word(0x1C) || !reinterpret_cast<bool(__thiscall*)(void*)>(base + kLooksRight)(bytes)) return File::Damaged;
        const uint64_t sum = reinterpret_cast<uint64_t(__cdecl*)(void*)>(base + kSum)(bytes);
        return uint32_t(sum) == word(8) && uint32_t(sum >> 32) == word(0xC) ? File::Sound : File::Damaged;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return File::Damaged; } }
bool Ask(uintptr_t base, uintptr_t m) {
    __try {
        *reinterpret_cast<uint8_t*>(m + kTaken) = 0;
        reinterpret_cast<void(__thiscall*)(void*)>(base + kBegin)(reinterpret_cast<void*>(m)); return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
const char* Fail(const char* reason) { state = OwnProfile::Failed; why = reason; AIMP_WARN("own profile: PROGRESSION is not read back: %s", reason); return reason; }
bool Taken(uintptr_t m) { __try { return m && *reinterpret_cast<const uint8_t*>(m + kTaken); } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
// The settings as they are in memory ([world+80], 64 bytes hex; +20 of the file), without the three that follow the PC's own screen and sound (376CB0 writes +1D..+1F).
uint32_t Settings() {
    uintptr_t world = 0, at = 0; if (!Word(Base() + kWorld, world) || !Word(world ? world + 0x80 : 0, at) || !at) return 0;
    uint32_t sum = 2166136261u;
    __try { for (uint32_t i = 0; i < 0x64; ++i) if (i < 0x1D || i > 0x1F) sum = (sum ^ reinterpret_cast<const uint8_t*>(at)[i]) * 16777619u; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
    return sum; }
float Completion() { const auto m = Manager(); __try { return m ? *reinterpret_cast<const float*>(m + kCompletion) : 0.f; } __except (EXCEPTION_EXECUTE_HANDLER) { return 0.f; } }
bool Mark() { const auto m = Manager(); if (!m) return false; __try { *reinterpret_cast<float*>(m + kCompletion) = kMark; return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
}
bool OwnProfileRests() { return Rests(Manager()); }
bool OwnProfileBeforeFirstLoad() {
    using Do = progress_guard::Start::Do; if (first.done) return true;
    const auto m = Manager(), base = Base(); const auto s = OwnProfileState(); const auto generation = CharacterSpawnGeneration();
    const auto step = first.Step(Config::Get().readProfileFirst, generation && generation != UINT32_MAX, Taken(m), Rests(m), s == OwnProfile::Read || s == OwnProfile::Failed, GetTickCount64());
    if (step == Do::Ask) {
        const bool known = Supported(); const auto file = known ? Look(base) : File::Damaged; bool asked = false;
        if (file != File::Damaged) { auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection); EnterCriticalSection(section); asked = Rests(m) && Ask(base, m); LeaveCriticalSection(section); }
        if (known && file == File::Damaged) Fail("the_file_is_damaged");
        else if (asked) { state = OwnProfile::Reading; why = "asked_at_the_start"; AIMP_INFO("own profile: nobody has pressed A at the title; the game lists its saves and reads PROGRESSION before the first load%s", file == File::None ? " (this account has none yet)" : ""); }
        else Fail("the_game_refused");
    }
    if (step != Do::Go) return false;
    if (first.asked || std::strcmp(first.why, "off")) AIMP_INFO("own profile: the first load may come: %s, %llu ms after the session began", first.why, static_cast<unsigned long long>(GetTickCount64() - first.since));
    return true;
}
const char* OwnProfileReadBack() {
    if (skip) { state = OwnProfile::Read; why = "skipped_by_the_test"; AIMP_WARN("own profile: not read back (twin-profile:skip)"); return why; }
    const auto base = Base(), m = Manager();
    if (!m || !Supported()) return Fail("another_build_of_the_game");
    if (!FileThere(base)) return Fail("no_file");
    if (Look(base) != File::Sound) return Fail("the_file_is_damaged");
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection); EnterCriticalSection(section);
    const bool rests = Rests(m), asked = rests && Ask(base, m); LeaveCriticalSection(section);
    if (!rests) return Fail("the_save_manager_is_busy");
    if (!asked) return Fail("the_game_refused");
    state = OwnProfile::Reading; why = "asked"; AIMP_INFO("own profile: the game reads its own PROGRESSION again (completion in memory %.4f)", Completion()); return why;
}
OwnProfile OwnProfileState() {
    if (state != OwnProfile::Reading) return state;
    const auto m = Manager(); if (!m) return state;
    uintptr_t taken = 0, now = 0; if (!Word(m + kState, now) || !Word(m + (kTaken & ~3u), taken)) return state;
    static uint64_t restsAt = 0;
    if ((taken >> ((kTaken & 3u) * 8)) & 0xFF) {
        // Without the file in its list the game writes a new one out of memory (3B8FB3, state 6) and says the same.
        char names[200]; restsAt = 0;
        if (!ListNames(Base(), names) || !std::strstr(names, "PROGRESSION")) { Fail("not_in_the_list"); return state; }
        state = OwnProfile::Read; why = "read"; ++reads; AIMP_INFO("own profile: PROGRESSION is this account's own again (completion %.4f), its saves: %s", Completion(), names);
    }
    else if (now >= 1 && now <= 6) restsAt = 0;
    else if (now) Fail("the_file_was_not_taken_over");        // one of the game's own ways to say it could not (3C2CC0: 8, 9, A, E)
    else if (!restsAt) restsAt = GetTickCount64();            // at rest and not taken over: the two are not written in one step
    else if (GetTickCount64() - restsAt > 1000) { restsAt = 0; Fail("nothing_was_read"); }
    return state;
}
const char* OwnProfileTwinCommand(const std::string& command) {
    if (!twin::Active()) return "twin_only";
    if (command == "twin-profile:mark") return Mark() ? "profile_marked" : "profile_no_save_manager";
    if (command == "twin-profile:skip") { skip = true; return "profile_skip"; }
    if (command == "twin-profile:list") { FileThere(Base()); return "profile_list_in_the_log"; }
    return "profile_bad_argument";
}
std::string OwnProfileJson() {
    static const char* const names[] = {"idle", "reading", "read", "failed"}; char out[320];
    std::snprintf(out, sizeof(out), "{\"state\":\"%s\",\"why\":\"%s\",\"reads\":%u,\"completion\":%.4f,\"marked\":%s,\"taken\":%s,\"first\":\"%s\",\"settings\":\"%08X\"}", names[unsigned(state)], why, reads, Completion(), Completion() == kMark ? "true" : "false",
        Taken(Manager()) ? "true" : "false", first.done ? first.why : first.asked ? "asked" : "waits", Settings());
    return out;
}
}
