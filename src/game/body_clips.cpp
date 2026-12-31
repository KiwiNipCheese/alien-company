#include "game/body_clips.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace aimp {
namespace {
namespace cb = copy_body; namespace hc = havok_clip;
std::atomic<const cb::Library*> ready{nullptr}; std::atomic<bool> asked{false}; std::atomic<const char*> state{"not_asked"}; std::atomic<uint32_t> tookMs{0}, clipsRead{0}, gaitsRead{0};
// STREAMED\ANIM_CLIP_DB_SEC_<n>.BIN, n = FNV-1a of the clip's source path. In the order of copy_body::ClipId.
constexpr uint32_t kClipFiles[cb::ClipCount] = {
    4097494477u,      // CONSOLE\STANDING\JB_DROID_CONS_WS4_1HAND_LOOP: upright, one hand on a console
    292962263u,       // CONSOLE\STANDING\JB_DROID_LOW_CONS_2HAND_LOOP02_35F: bent over a low console, both hands
    2438642134u,      // PLAYER\FEMALE\VENTS\1M_BY_1M\ENTRY_AND_EXIT\UNARMED\VENT_ENTRY_UNARMED
    3490766024u,      // PLAYER\FEMALEFP\...\VENT_ENTRY_UNARMED: the owner's own, for the way of its root
    1822118886u,      // PLAYER\FEMALE\...\VENT_EXIT_UP_UNARMED
    769167996u,       // PLAYER\FEMALEFP\...\VENT_EXIT_UP_UNARMED
    325977125u,       // VENTS\VENT1_REMOVE_COVER_GETIN
    3117249073u,      // SCAVENGING_JOB_ANIMS\JB_SCAV_PBOX_LOOP: on one knee, a box on the floor
    3920211545u,      // ..._GENERAL_75CM_LOOP
    15688015u,        // ..._GENERAL_1M_LOOP
    1986816109u,      // ..._GENERAL_WALL_LOOP
    2484502757u,       // TRAVERSAL\LADDERS\MALE_LADDER_UP_CYCLE_40CM_LEFTSTART
    1318371958u,       // ..._DOWN_CYCLE_40CM_LEFTSTART
    1054873298u,      // SEARCH\IDLE_SEARCH\JB_SEARCH_IDLE_FWD_LOOP04: a person stands (copy_life.h)
    3015424993u,      // VENTS\VENT2_EXITVENT: Axel climbs out of a wall vent
};
// RESIDENT\ANIM_CLIP_DB_SEC_887851004.BIN, HUMAN\BASE\MALE\LOCOMOTION\STANDARD\BLENDED_LOCO. The place in the file is of this version of the game: the
// length of the clip and of its way say whether it is the right one.
constexpr uint32_t kGaitFile = 887851004u;
constexpr struct { uint16_t index; float seconds, stride, degrees; } kGaits[cb::GaitCount] = {
    {157, 1.20f, 1.45f, 0}, {54, 0.80f, 2.00f, 0}, {578, 0.6667f, 3.20f, 0}, {295, 0.60f, 3.60f, 0},      // walk_forward, walk_forward_fast, jog_forward, sprint
    {138, 1.20f, 1.45f, 90}, {200, 0.80f, 2.00f, 90}, {414, 0.6667f, 3.07f, 90},                         // strafe_walk_right, strafe_fast_right, strafe_jog_right
    {151, 0.80f, 2.00f, 45}, {320, 0.6667f, 3.07f, 45}, {293, 0.80f, 2.00f, -135}, {91, 0.6667f, 3.07f, -135},     // strafe_fast|jog_45_fwd_right, strafe_fast|jog_45_back_left
    {506, 1.3333f, 1.14f, 180}, {410, 0.6667f, 3.00f, 180},                                             // strafe_walk_back, jog_backwards
};
constexpr const char* kSkeletons[cb::SkeletonCount] = {"MALE", "FEMALE", "FEMALEFP"};
constexpr uint32_t Fnv(const char* text) { uint32_t h = 2166136261u; for (; *text; ++text) h = (h ^ uint8_t(*text)) * 16777619u; return h; }

struct Handle { HANDLE h = INVALID_HANDLE_VALUE; ~Handle() { if (h != INVALID_HANDLE_VALUE) CloseHandle(h); } };
bool ReadAt(HANDLE file, uint64_t at, void* out, uint32_t size) {
    LARGE_INTEGER to; to.QuadPart = LONGLONG(at); DWORD got = 0;
    return SetFilePointerEx(file, to, nullptr, FILE_BEGIN) && ReadFile(file, out, size, &got, nullptr) && got == size;
}
// PAK2: {"PAK2", end of the names - 16, files, alignment}, the names, the end of each file; a file begins aligned after the one before.
const char* Load(const wchar_t* path, cb::Library& lib) {
    Handle f; f.h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (f.h == INVALID_HANDLE_VALUE) return "animation_pak_missing";
    uint32_t head[4]{}; LARGE_INTEGER size{}; if (!GetFileSizeEx(f.h, &size) || !ReadAt(f.h, 0, head, 16) || head[0] != 0x324B4150u) return "not_a_pak2";
    const uint64_t table = uint64_t(head[1]) + 16; const uint32_t count = head[2], align = head[3];
    if (!count || count > 200000 || !align || align > 65536 || head[1] > 64u << 20 || table + 4ull * count > uint64_t(size.QuadPart)) return "bad_pak2_header";
    std::vector<char> names(head[1]); std::vector<uint32_t> ends(count);
    if (!ReadAt(f.h, 16, names.data(), head[1]) || !ReadAt(f.h, table, ends.data(), 4 * count)) return "short_read";
    const auto file = [&](const std::string& wanted, std::vector<uint8_t>& out, uint64_t most = 4u << 20) {
        size_t at = 0;
        for (uint32_t i = 0; i < count && at < names.size(); ++i) {
            const size_t len = strnlen(names.data() + at, names.size() - at);
            if (len == wanted.size() && !_strnicmp(names.data() + at, wanted.c_str(), len)) {
                const uint64_t from = ((i ? uint64_t(ends[i - 1]) : table + 4ull * count) + align - 1) / align * align; if (ends[i] <= from || ends[i] - from > most) return false;
                out.resize(size_t(ends[i] - from)); return ReadAt(f.h, from, out.data(), uint32_t(out.size())); }
            at += len + 1; }
        return false; };
    std::vector<uint8_t> bytes;
    for (unsigned i = 0; i < cb::SkeletonCount; ++i) if (!file("DATA\\ANIM_SYS\\SKELE\\SK\\" + std::to_string(Fnv(kSkeletons[i])), bytes) || !lib.skeletons[i].Read(bytes)) return "skeleton_unreadable";
    unsigned read = 0;
    for (unsigned i = 0; i < cb::ClipCount; ++i) {
        if (!file("DATA\\ANIM_SYS\\STREAMED\\ANIM_CLIP_DB_SEC_" + std::to_string(kClipFiles[i]) + ".BIN", bytes) || !lib.clips[i].Read(bytes)) { AIMP_WARN("body clips: number %u (%u) cannot be read; what uses it looks as before", i, kClipFiles[i]); lib.clips[i] = {}; continue; }
        bool fits = true; for (const auto b : lib.clips[i].bone) fits = fits && b < int(lib.skeletons[cb::SkeletonOf(cb::ClipId(i))].count); if (fits) ++read; else lib.clips[i] = {}; }
    // The gaits go together: a walk without its run would jump. None of them: it walks as before.
    { hc::Pack pack; bool all = file("DATA\\ANIM_SYS\\RESIDENT\\ANIM_CLIP_DB_SEC_" + std::to_string(kGaitFile) + ".BIN", bytes, 32u << 20) && hc::Clip::Open(bytes, pack);
      for (unsigned i = 0; all && i < cb::GaitCount; ++i) { auto& c = lib.gaits[i]; const auto& g = kGaits[i]; all = c.Read(pack, g.index); if (!all) break;
          const auto end = c.RootAt(c.length); const float way = std::hypot(end.t[0], end.t[2]), off = std::remainder(std::atan2(end.t[0], end.t[2]) - g.degrees * 0.01745329f, 6.2831853f);
          all = std::fabs(c.length - g.seconds) < 0.02f && std::fabs(way - g.stride) < 0.04f && std::fabs(off) < 0.05f; for (const auto b : c.bone) all = all && b < int(lib.skeletons[cb::Male].count); }
      if (all) gaitsRead = cb::GaitCount; else { for (auto& c : lib.gaits) c = {}; AIMP_WARN("body clips: the walking clips are not as expected; the partner walks as before"); } }
    clipsRead = read; if (!read && !gaitsRead.load()) return "no_clip_readable";
    if (cb::Has(lib, cb::Crawl)) lib.crawlFloor = cb::FloorOf(lib.clips[cb::Crawl], lib.skeletons[cb::Male]);
    return nullptr;
}
DWORD WINAPI Reader(void*) {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); const auto start = GetTickCount(); state = "reading";
    const char* why = "no_game_folder"; wchar_t exe[MAX_PATH * 2]{}; const DWORD n = GetModuleFileNameW(nullptr, exe, DWORD(_countof(exe)));
    if (n && n < _countof(exe)) try { std::wstring path(exe, n); path.resize(path.find_last_of(L'\\') + 1); path += L"DATA\\GLOBAL\\ANIMATION.PAK";
        auto lib = std::make_unique<cb::Library>(); why = Load(path.c_str(), *lib); if (!why) ready.store(lib.release(), std::memory_order_release); } catch (...) { why = "out_of_memory"; }
    tookMs = GetTickCount() - start; state = why ? why : "ready";
    if (why) AIMP_WARN("body clips: %s; the partner uses devices as before", why); else AIMP_INFO("body clips: %u of %u clips read from the game's animations in %u ms", clipsRead.load(), unsigned(cb::ClipCount), tookMs.load());
    return 0;
}
}  // namespace
const cb::Library* BodyClips() {
    if (const auto* lib = ready.load(std::memory_order_acquire)) return lib;
    if (!asked.exchange(true)) { const HANDLE t = CreateThread(nullptr, 0, Reader, nullptr, 0, nullptr); if (t) CloseHandle(t); else state = "no_thread"; }
    return nullptr;
}
const char* BodyClipsRead(const wchar_t* pak, cb::Library& out) { return Load(pak, out); }
std::string BodyClipsJson() { char out[128]; std::snprintf(out, sizeof(out), "{\"state\":\"%s\",\"ms\":%u,\"read\":%u,\"gaits\":%u}", state.load(), tookMs.load(), clipsRead.load(), gaitsRead.load()); return out; }
}  // namespace aimp