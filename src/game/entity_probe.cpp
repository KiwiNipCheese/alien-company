#include "game/entity_probe.h"
#include "game/entity_tracking_native.h"
#include "game/character_spawn.h"

#include "core/log.h"
#include "core/config.h"
#include <cstring>
#include "game/game_state.h"
#include "net/session.h"
#include "game/write_watch.h"

#include <windows.h>
#include <cmath>
#include <cstdio>
#include <vector>

namespace aimp {
namespace {

struct Candidate
{
    uintptr_t addr;
    float     last[3];
};

std::vector<Candidate> g_candidates;
bool  g_armed = false;
float g_lastPos[3] = {0, 0, 0};
bool  g_havePrev = false;
int   g_pass = 0;

// How far from the camera a value may sit and still be considered part of the
// player. The render camera is the eye, while an entity's origin is usually at
// the feet, and various systems keep offset copies -- so this is deliberately
// loose on the first pass. The movement test that follows is what actually
// discriminates, not this radius.
constexpr float kInitialRadius = 3.0f;

// How closely a candidate's movement must match the camera's to survive. Tight
// enough that unrelated moving values fall out, loose enough to tolerate the
// entity being updated a frame apart from the render camera.
constexpr float kDeltaTolerance = 0.25f;

// Ignore values that are not plausible world coordinates. Uninitialised memory
// and float garbage are far more common than real positions.
bool PlausibleCoord(float v)
{
    if (!std::isfinite(v)) return false;
    const float a = std::fabs(v);
    return a < 100000.0f && (a == 0.0f || a > 1e-6f);
}

bool Readable(const MEMORY_BASIC_INFORMATION& mbi)
{
    if (mbi.State != MEM_COMMIT) return false;
    if (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) return false;
    // Heap only. The player entity is a heap object, and restricting to
    // MEM_PRIVATE skips mapped files and image sections -- which cuts roughly a
    // gigabyte off the sweep and, more usefully, avoids the mappings most
    // likely to be torn down underneath us while we are reading them.
    if (mbi.Type != MEM_PRIVATE) return false;
    const DWORD w = PAGE_READWRITE | PAGE_WRITECOPY |
                    PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return (mbi.Protect & w) != 0;
}

// Scan one chunk under structured exception handling.
//
// The sweep takes seconds and the game keeps allocating throughout, so a region
// reported as committed can be freed before we reach it -- which is exactly
// what took the game down. IsBadReadPtr does not help: it is checked-then-used
// with the same race inside it. Faulting and recovering is the only approach
// that is actually correct. Chunks are small, so one bad page costs a chunk
// rather than the whole sweep.
//
// Deliberately free of anything with a destructor: SEH and C++ unwinding
// cannot coexist in a single function.
struct Hit { uintptr_t addr; float v[3]; };

int ScanChunk(uintptr_t base, size_t size, const float* pos, float radius,
              Hit* out, int maxOut)
{
    int n = 0;
    __try
    {
        if (size < 12) return 0;
        const uintptr_t end = base + size - 12;
        for (uintptr_t p = base; p <= end && n < maxOut; p += 4)
        {
            const float* f = reinterpret_cast<const float*>(p);
            const float x = f[0], y = f[1], z = f[2];
            if (!PlausibleCoord(x) || !PlausibleCoord(y) || !PlausibleCoord(z))
                continue;
            const float dx = x - pos[0], dy = y - pos[1], dz = z - pos[2];
            if (dx * dx + dy * dy + dz * dz > radius * radius) continue;
            out[n].addr = p;
            out[n].v[0] = x; out[n].v[1] = y; out[n].v[2] = z;
            ++n;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        // Region went away mid-scan; keep whatever was collected before it did.
    }
    return n;
}

// Same protection for re-reading a candidate on later passes: the object it
// belonged to may have been freed between keypresses.
bool ReadFloat3(uintptr_t addr, float* out)
{
    __try
    {
        const float* f = reinterpret_cast<const float*>(addr);
        out[0] = f[0]; out[1] = f[1]; out[2] = f[2];
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

bool ReadPtr(uintptr_t addr, uintptr_t* out)
{
    __try
    {
        *out = *reinterpret_cast<const uintptr_t*>(addr);
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

void InitialScan(const float pos[3])
{
    g_candidates.clear();

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    size_t regions = 0, bytes = 0;

    while (addr < maxAddr)
    {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
            break;

        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    size = mbi.RegionSize;

        if (Readable(mbi) && size >= 16)
        {
            ++regions;
            bytes += size;
            static Hit hits[4096];
            const size_t kChunk = 64 * 1024;
            for (size_t off = 0; off < size && g_candidates.size() < 200000; off += kChunk)
            {
                const size_t len = (size - off < kChunk) ? (size - off) : kChunk;
                const int n = ScanChunk(base + off, len, pos, kInitialRadius,
                                        hits, (int)(sizeof(hits) / sizeof(hits[0])));
                for (int i = 0; i < n; ++i)
                {
                    Candidate c;
                    c.addr = hits[i].addr;
                    c.last[0] = hits[i].v[0];
                    c.last[1] = hits[i].v[1];
                    c.last[2] = hits[i].v[2];
                    g_candidates.push_back(c);
                }
            }
        }

        if (size == 0) break;
        addr = base + size;
        if (g_candidates.size() >= 200000) break;
    }

    AIMP_INFO("entity probe pass 1: scanned %zu regions / %.0f MB, "
              "%zu float3 candidates within %.1fm of the camera",
              regions, bytes / 1048576.0, g_candidates.size(), kInitialRadius);
    AIMP_INFO("  now WALK somewhere else and press Insert again -- only values that "
              "move with you will survive.");
}

void Refine(const float pos[3], const float prev[3])
{
    const float want[3] = { pos[0] - prev[0], pos[1] - prev[1], pos[2] - prev[2] };
    const float dist = std::sqrt(want[0]*want[0] + want[1]*want[1] + want[2]*want[2]);

    if (dist < 0.5f)
    {
        AIMP_WARN("entity probe: you have only moved %.2fm since the last press. "
                  "Move several metres, then press again -- a small delta cannot "
                  "separate the player from everything standing near it.", dist);
        return;
    }

    std::vector<Candidate> kept;
    kept.reserve(g_candidates.size() / 8 + 8);

    for (Candidate& c : g_candidates)
    {
        float f[3];
        if (!ReadFloat3(c.addr, f)) continue;   // freed since the last pass
        if (!PlausibleCoord(f[0]) || !PlausibleCoord(f[1]) || !PlausibleCoord(f[2]))
            continue;

        const float got[3] = { f[0] - c.last[0], f[1] - c.last[1], f[2] - c.last[2] };
        const float ex = got[0] - want[0], ey = got[1] - want[1], ez = got[2] - want[2];
        if (ex*ex + ey*ey + ez*ez > kDeltaTolerance * kDeltaTolerance)
            continue;

        Candidate n = c;
        n.last[0] = f[0]; n.last[1] = f[1]; n.last[2] = f[2];
        kept.push_back(n);
    }

    g_candidates.swap(kept);
    AIMP_INFO("entity probe pass %d: moved %.2fm, %zu candidates still tracking",
              g_pass, dist, g_candidates.size());

    if (g_candidates.empty())
        AIMP_WARN("  nothing survived -- the player position may be stored somewhere "
                  "other than a plain float3 (packed, doubled, or as a matrix row). "
                  "Press Delete to reset and try again.");
    else
        AIMP_INFO("  keep moving and pressing Insert to narrow further; the grouped "
                  "report below shows which objects these belong to.");
}

} // namespace

void EntityProbeReset()
{
    g_candidates.clear();
    g_havePrev = false;
    g_pass = 0;
    AIMP_INFO("entity probe: reset");
}

void EntityProbeStep() { g_armed = true; }

void EntityProbeTick(const float pos[3])
{
    if (!g_armed) return;
    g_armed = false;
    ++g_pass;

    if (!g_havePrev || g_candidates.empty())
    {
        g_pass = 1;
        InitialScan(pos);
    }
    else
    {
        Refine(pos, g_lastPos);
        if (!g_candidates.empty() && g_candidates.size() <= 2000)
            EntityProbeReport();
    }

    g_lastPos[0] = pos[0]; g_lastPos[1] = pos[1]; g_lastPos[2] = pos[2];
    g_havePrev = true;
}

void EntityProbeReport()
{
    if (g_candidates.empty()) { AIMP_INFO("entity probe: no candidates"); return; }

    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t exeBase = reinterpret_cast<uintptr_t>(exe);

    // Identify each hit by the object it belongs to, not by which heap
    // allocation it landed in.
    //
    // Grouping by allocation was too coarse to mean anything: the game
    // sub-allocates from pools of 32 MB and 510 MB, so "the lowest hit in this
    // allocation" is an arbitrary address with no relationship to the objects
    // scattered through it. A C++ object begins with its vtable pointer, so
    // walking back from each hit to the nearest plausible vtable names the
    // class that hit belongs to -- and the distance from vtable to position is
    // a fixed field offset, so several hits agreeing on both is strong evidence
    // they are the same kind of object rather than a coincidence.
    struct Group
    {
        uintptr_t vtable;
        int       offset;      // bytes from object start to the position field
        int       hits;
        uintptr_t example;
    };
    std::vector<Group> groups;
    int unidentified = 0;

    for (const Candidate& c : g_candidates)
    {
        uintptr_t vtable = 0;
        int offset = 0;

        // Objects are rarely larger than a couple of kilobytes; beyond that a
        // "nearest vtable" is more likely to be an unrelated neighbour.
        for (int back = 4; back <= 2048; back += 4)
        {
            uintptr_t v = 0;
            if (!ReadPtr(c.addr - back, &v)) break;
            if (v <= exeBase + 0x1000 || v >= exeBase + 0x2000000) continue;
            // A vtable points at a table whose entries are code. Checking two
            // slots rejects data that merely looks like an address.
            uintptr_t s0 = 0, s1 = 0;
            if (!ReadPtr(v, &s0) || !ReadPtr(v + 4, &s1)) continue;
            if (s0 > exeBase && s0 < exeBase + 0x2000000 &&
                s1 > exeBase && s1 < exeBase + 0x2000000)
            {
                vtable = v;
                offset = back;
                break;
            }
        }

        if (!vtable) { ++unidentified; continue; }

        Group* g = nullptr;
        for (Group& e : groups)
            if (e.vtable == vtable && e.offset == offset) { g = &e; break; }
        if (!g)
        {
            groups.push_back(Group{vtable, offset, 0, c.addr});
            g = &groups.back();
        }
        ++g->hits;
    }

    AIMP_INFO("=== entity probe: %zu addresses -> %zu distinct class+offset, %d unidentified ===",
              g_candidates.size(), groups.size(), unidentified);

    // Most interesting first: an object whose position sits at a small, fixed
    // offset from its vtable is a transform on a real entity.
    for (size_t i = 0; i < groups.size(); ++i)
        for (size_t j = i + 1; j < groups.size(); ++j)
            if (groups[j].hits > groups[i].hits)
            {
                Group t = groups[i]; groups[i] = groups[j]; groups[j] = t;
            }

    size_t shown = 0;
    for (const Group& g : groups)
    {
        if (shown++ >= 30) break;
        float v[3] = {0, 0, 0};
        ReadFloat3(g.example, v);
        AIMP_INFO("  vtable AI.exe+0x%06X  pos at +0x%-4X  x%-3d  e.g. %08X = (%.2f %.2f %.2f)",
                  (unsigned)(g.vtable - exeBase), g.offset, g.hits,
                  (unsigned)g.example, v[0], v[1], v[2]);
    }
    if (groups.size() > 30)
        AIMP_INFO("  ... and %zu more", groups.size() - 30);
    AIMP_INFO("  The player is a class appearing ONCE, at a small fixed offset. "
              "A class with many hits is a shared pool or a per-instance array.");
}


// --- character enumeration -------------------------------------------------

namespace {

// Identified from the position search: the class whose methods talk about
// 'Character', 'LOGIC_CHARACTER', 'm_sense_set' and the AI_UI_USE_* prompts.
// Our own character object. Everything that means "an NPC" is really "a
// character that is not this one", and identity is the only reliable way to
// express that -- proximity is not, because NPCs stand right next to you.
uintptr_t g_playerCharacter = 0;

// Defined with the other fault-guarded writers further down.
bool WriteFloat3(uintptr_t addr, const float* v);

// The region characters were last found in.
//
// A full sweep costs about a second of frozen game -- fine for a one-off probe,
// unacceptable on a timer, which is what made the tracker stutter every few
// seconds. But characters are not scattered: they sit together in one arena
// (five of them at a uniform 0x42D0 stride within a single allocation). So the
// first sweep records where they live and every later scan looks only there,
// which is a few megabytes instead of the whole address space. A full sweep is
// only repeated when the narrow scan comes back empty -- i.e. on a level
// change, when the arena has genuinely moved.
uintptr_t g_charRegionBase = 0;
size_t    g_charRegionSize = 0;

// Defined further down; declared here because the nearest-NPC search needs to
// know which character is us before it can exclude us.
int CollectCharacters(const float playerPos[3], uintptr_t* out, int maxOut, int* playerIndex);

constexpr uint32_t kCharacterVTableRVA = 0xEF5D80;
constexpr int      kCharacterPosOffset = 0x470;

// The object carries its own name inline. The player's reads "Character: 0",
// which is how we tell instances apart without guessing from position.
constexpr int      kCharacterNameOffset = 0x10;

// Defined further down, alongside the other fault-guarded readers.
bool ReadName(uintptr_t addr, char* out, int cap);

// The behaviour / animation state machine that sits alongside it -- turn and
// fall stages, FollowBehavior, Rag_doll_listener.
constexpr uint32_t kBehaviourVTableRVA = 0xEADC18;
constexpr int      kBehaviourPosOffset = 0x1E0;

bool g_listArmed = false;

// Collect addresses whose first word equals `want`, under SEH for the same
// reason the position sweep needs it: regions can be freed mid-scan.
int FindVTableRefs(uintptr_t base, size_t size, uintptr_t want,
                   uintptr_t* out, int maxOut)
{
    int n = 0;
    __try
    {
        if (size < 4) return 0;
        const uintptr_t end = base + size - 4;
        for (uintptr_t p = base; p <= end && n < maxOut; p += 4)
        {
            if (*reinterpret_cast<const uintptr_t*>(p) == want)
                out[n++] = p;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return n;
}

void ScanForClass(const char* label, uint32_t vtableRva, int posOffset,
                  const float playerPos[3])
{
    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t want = reinterpret_cast<uintptr_t>(exe) + vtableRva;

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    int found = 0, plausible = 0;
    AIMP_INFO("=== %s: instances of vtable AI.exe+0x%06X ===", label, vtableRva);

    while (addr < maxAddr)
    {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    size = mbi.RegionSize;

        if (Readable(mbi) && size >= 4)
        {
            static uintptr_t hits[512];
            const size_t kChunk = 256 * 1024;
            for (size_t off = 0; off < size; off += kChunk)
            {
                const size_t len = (size - off < kChunk) ? (size - off) : kChunk;
                const int n = FindVTableRefs(base + off, len, want, hits,
                                             (int)(sizeof(hits) / sizeof(hits[0])));
                for (int i = 0; i < n && found < 200; ++i)
                {
                    ++found;
                    float p[3];
                    if (!ReadFloat3(hits[i] + posOffset, p)) continue;
                    if (!PlausibleCoord(p[0]) || !PlausibleCoord(p[1]) || !PlausibleCoord(p[2]))
                        continue;
                    const float dx = p[0] - playerPos[0];
                    const float dy = p[1] - playerPos[1];
                    const float dz = p[2] - playerPos[2];
                    const float dist = sqrtf(dx*dx + dy*dy + dz*dz);
                    ++plausible;
                    char name[64] = {};
                    ReadName(hits[i] + kCharacterNameOffset, name, sizeof(name));
                    AIMP_INFO("  %08X  %-24s pos (%8.2f %8.2f %8.2f)  %6.2fm%s",
                              (unsigned)hits[i], name[0] ? name : "(no name)",
                              p[0], p[1], p[2], dist,
                              dist < 1.5f ? "   <- THIS IS YOU" : "");
                }
            }
        }

        if (size == 0) break;
        addr = base + size;
    }

    AIMP_INFO("  %d object(s) with this vtable, %d with a readable position",
              found, plausible);
}

} // namespace

void EntityListStep() { g_listArmed = true; }

void EntityListTick(const float playerPos[3])
{
    if (!g_listArmed) return;
    g_listArmed = false;
    ScanForClass("characters", kCharacterVTableRVA, kCharacterPosOffset, playerPos);
    ScanForClass("behaviour controllers", kBehaviourVTableRVA, kBehaviourPosOffset, playerPos);
}



// --- character pool walk ---------------------------------------------------

namespace {

// Measured, not assumed: the live characters were 0x42D0 apart with no gaps.
constexpr uintptr_t kCharacterStride = 0x42D0;
// Retail Steam build DDE665...: the Character constructor writes its vtable at
// AI.exe+0x3CECBE and resumes at this address. A live write-watch hit here
// validates the offline factory-chain disassembly against the running game.
constexpr uintptr_t kCharacterCtorVTableResumeRVA = 0x3CECC4;

bool g_poolArmed = false;
bool g_spawnWatchArmed = false;

// Copy an inline C string out of a game object, bounded and fault-guarded.
bool ReadName(uintptr_t addr, char* out, int cap)
{
    int n = 0;
    __try
    {
        const char* p = reinterpret_cast<const char*>(addr);
        for (; n < cap - 1; ++n)
        {
            const char ch = p[n];
            if (ch == 0) break;
            // Anything unprintable means this is not a name field.
            if (ch < 32 || static_cast<unsigned char>(ch) > 126) { out[0] = 0; return false; }
            out[n] = ch;
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        out[0] = 0;
        return false;
    }
    out[n] = 0;
    return n > 0;
}

// Read a block of dwords under SEH so an unmapped slot cannot take us down.
int ReadWords(uintptr_t addr, uint32_t* out, int count)
{
    int n = 0;
    __try
    {
        for (; n < count; ++n)
            out[n] = *reinterpret_cast<const uint32_t*>(addr + n * 4);
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
    }
    return n;
}

void DescribeSlot(int index, uintptr_t addr, uintptr_t charVTable,
                  const float playerPos[3])
{
    uint32_t head[4] = {};
    if (ReadWords(addr, head, 4) < 4)
    {
        AIMP_INFO("  slot %+3d  %08X  (unmapped)", index, (unsigned)addr);
        return;
    }

    const bool live = (head[0] == charVTable);

    float p[3] = {0, 0, 0};
    const bool gotPos = ReadFloat3(addr + kCharacterPosOffset, p) &&
                        PlausibleCoord(p[0]) && PlausibleCoord(p[1]) && PlausibleCoord(p[2]);

    float dist = -1.0f;
    if (gotPos)
    {
        const float dx = p[0] - playerPos[0], dy = p[1] - playerPos[1], dz = p[2] - playerPos[2];
        dist = sqrtf(dx*dx + dy*dy + dz*dz);
    }

    if (live)
        AIMP_INFO("  slot %+3d  %08X  LIVE   pos (%8.2f %8.2f %8.2f)  %6.2fm%s",
                  index, (unsigned)addr, p[0], p[1], p[2], dist,
                  dist >= 0.0f && dist < 1.5f ? "   <- you" : "");
    else
        AIMP_INFO("  slot %+3d  %08X  free   head %08X %08X %08X%s",
                  index, (unsigned)addr, head[0], head[1], head[2],
                  head[0] == 0 ? "   (zeroed)" : "");
}

} // namespace

void EntityPoolStep() { g_poolArmed = true; }

void EntitySpawnWatchStep() { g_spawnWatchArmed = true; }

void EntityPoolTick(const float playerPos[3])
{
    if (!g_poolArmed) return;
    g_poolArmed = false;

    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t charVTable = reinterpret_cast<uintptr_t>(exe) + kCharacterVTableRVA;

    // Find the player's slot the same way as before, then treat it as the
    // origin of the array.
    uintptr_t player = 0;
    {
        SYSTEM_INFO si = {};
        GetSystemInfo(&si);
        uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
        const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);
        float best = 1e30f;
        while (addr < maxAddr && !(best < 0.05f))
        {
            MEMORY_BASIC_INFORMATION mbi = {};
            if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
                break;
            const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
            const size_t    size = mbi.RegionSize;
            if (Readable(mbi) && size >= 4)
            {
                static uintptr_t hits[512];
                const size_t kChunk = 256 * 1024;
                for (size_t off = 0; off < size; off += kChunk)
                {
                    const size_t len = (size - off < kChunk) ? (size - off) : kChunk;
                    const int n = FindVTableRefs(base + off, len, charVTable, hits,
                                                 (int)(sizeof(hits) / sizeof(hits[0])));
                    for (int i = 0; i < n; ++i)
                    {
                        float p[3];
                        if (!ReadFloat3(hits[i] + kCharacterPosOffset, p)) continue;
                        const float dx = p[0] - playerPos[0];
                        const float dy = p[1] - playerPos[1];
                        const float dz = p[2] - playerPos[2];
                        const float dsq = dx*dx + dy*dy + dz*dz;
                        if (dsq < best) { best = dsq; player = hits[i]; }
                    }
                }
            }
            if (size == 0) break;
            addr = base + size;
        }
    }

    if (!player)
    {
        AIMP_WARN("entity pool: could not locate your character this pass");
        return;
    }

    AIMP_INFO("=== character pool: your slot at %08X, stride 0x%X ===",
              (unsigned)player, (unsigned)kCharacterStride);

    // Walk both directions. Backwards matters as much as forwards: if the
    // player is genuinely slot 0 there will be nothing below, and if there is,
    // the player is not special in the array's eyes.
    for (int i = -4; i <= 16; ++i)
        DescribeSlot(i, player + static_cast<intptr_t>(i) * kCharacterStride,
                     charVTable, playerPos);

    // The head of the player object, where an entity id or type usually sits.
    uint32_t head[16] = {};
    if (ReadWords(player, head, 16) == 16)
    {
        char line[256] = {};
        int used = 0;
        for (int i = 0; i < 16; ++i)
            used += _snprintf_s(line + used, sizeof(line) - used, _TRUNCATE,
                                "%08X ", head[i]);
        AIMP_INFO("  your object's first 64 bytes: %s", line);
    }
}

void EntitySpawnWatchTick(const float playerPos[3])
{
    if (!g_spawnWatchArmed) return;
    g_spawnWatchArmed = false;

    uintptr_t chars[16] = {};
    int playerIdx = -1;
    const int count = CollectCharacters(playerPos, chars, 16, &playerIdx);
    if (count == 0 || playerIdx < 0)
    {
        AIMP_WARN("spawn watch: could not locate your Character");
        return;
    }

    const uintptr_t player = chars[playerIdx];
    MEMORY_BASIC_INFORMATION playerMbi = {};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(player), &playerMbi,
                     sizeof(playerMbi)) != sizeof(playerMbi))
    {
        AIMP_WARN("spawn watch: could not query the Character arena");
        return;
    }

    const uintptr_t allocation = reinterpret_cast<uintptr_t>(playerMbi.AllocationBase);
    uintptr_t slot = 0;
    int slotIndex = 0;

    // Prefer slots after the live population. Constructors normally consume
    // the next free entry in an arena, and a zero head avoids watching stale or
    // unrelated data. Stay in the same allocation: stride alone is evidence of
    // adjacency, not permission to inspect arbitrary neighbouring mappings.
    for (int i = 1; i <= 32 && !slot; ++i)
    {
        const uintptr_t candidate = player + static_cast<uintptr_t>(i) * kCharacterStride;
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(candidate), &mbi, sizeof(mbi)) != sizeof(mbi))
            continue;
        if (mbi.State != MEM_COMMIT ||
            reinterpret_cast<uintptr_t>(mbi.AllocationBase) != allocation)
            continue;

        uint32_t head = 0xFFFFFFFFu;
        if (ReadWords(candidate, &head, 1) == 1 && head == 0)
        {
            slot = candidate;
            slotIndex = i;
        }
    }

    if (!slot)
    {
        AIMP_WARN("spawn watch: no zeroed slot found in the next 32 Character strides");
        return;
    }

    char label[64] = {};
    _snprintf_s(label, sizeof(label), _TRUNCATE,
                "Character slot +%d", slotIndex);
    AIMP_INFO("spawn watch: slot %+d at %08X; stream/spawn a character now",
              slotIndex, (unsigned)slot);
    AIMP_INFO("spawn watch: known build expects constructor resume at AI.exe+0x%06X",
              (unsigned)kCharacterCtorVTableResumeRVA);
    WriteWatchArm(slot, label);
}



// --- the first write: move an NPC ------------------------------------------

namespace {

bool      g_moveArmed   = false;
bool      g_watchArmed  = false;
uintptr_t g_moveTarget  = 0;     // NPC being watched
float     g_moveWanted[3] = {0, 0, 0};
int       g_moveWatch   = 0;     // frames left to report readback

bool WriteFloat3(uintptr_t addr, const float* v)
{
    __try
    {
        float* p = reinterpret_cast<float*>(addr);
        p[0] = v[0]; p[1] = v[1]; p[2] = v[2];
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// Nearest character that is NOT the player.
uintptr_t FindNearestNpc(const float playerPos[3], float* outDist)
{
    // Identify ourselves only if the tracker has not already done it. This used
    // to re-collect every character on every call, which meant each press of
    // the poke key paid for a fresh sweep and froze the game for a second.
    if (!g_playerCharacter)
    {
        uintptr_t all[16] = {};
        int pi = -1;
        const int n = CollectCharacters(playerPos, all, 16, &pi);
        g_playerCharacter = (pi >= 0 && pi < n) ? all[pi] : 0;
    }

    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t want = reinterpret_cast<uintptr_t>(exe) + kCharacterVTableRVA;

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    uintptr_t best = 0;
    float bestDist = 1e30f;

    while (addr < maxAddr)
    {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    size = mbi.RegionSize;

        if (Readable(mbi) && size >= 4)
        {
            static uintptr_t hits[512];
            const size_t kChunk = 256 * 1024;
            for (size_t off = 0; off < size; off += kChunk)
            {
                const size_t len = (size - off < kChunk) ? (size - off) : kChunk;
                const int n = FindVTableRefs(base + off, len, want, hits,
                                             (int)(sizeof(hits) / sizeof(hits[0])));
                for (int i = 0; i < n; ++i)
                {
                    float p[3];
                    if (!ReadFloat3(hits[i] + kCharacterPosOffset, p)) continue;
                    if (!PlausibleCoord(p[0]) || !PlausibleCoord(p[1]) || !PlausibleCoord(p[2]))
                        continue;
                    const float dx = p[0] - playerPos[0];
                    const float dy = p[1] - playerPos[1];
                    const float dz = p[2] - playerPos[2];
                    const float dist = sqrtf(dx*dx + dy*dy + dz*dz);
                    // Skip the (0,0,0) stack false positives.
                    if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f) continue;
                    // Skip OURSELVES -- by address, not by distance.
                    //
                    // This used to reject anything within 2 metres, which also
                    // rejected whoever you were standing next to: walking up to
                    // a character and poking "the nearest NPC" would silently
                    // target someone 28 metres away instead.
                    if (hits[i] == g_playerCharacter) continue;
                    if (dist < bestDist) { bestDist = dist; best = hits[i]; }
                }
            }
        }
        if (size == 0) break;
        addr = base + size;
    }

    if (outDist) *outDist = bestDist;
    return best;
}

} // namespace

void EntityMoveStep() { g_moveArmed = true; }
void EntityWatchStep() { g_watchArmed = true; }

void EntityMoveTick(const float playerPos[3], float playerYaw)
{
    // Report the readback for a few frames after a write. This is the actual
    // experiment: whether the value we wrote is still there next frame.
    if (g_moveWatch > 0 && g_moveTarget)
    {
        --g_moveWatch;
        float p[3];
        if (ReadFloat3(g_moveTarget + kCharacterPosOffset, p))
        {
            const float dx = p[0] - g_moveWanted[0];
            const float dy = p[1] - g_moveWanted[1];
            const float dz = p[2] - g_moveWanted[2];
            const float drift = sqrtf(dx*dx + dy*dy + dz*dz);
            AIMP_INFO("  readback: (%8.2f %8.2f %8.2f)  %.2fm from what we wrote%s",
                      p[0], p[1], p[2], drift,
                      drift < 0.05f ? "   (held)" : "   <- OVERWRITTEN");
        }
        if (g_moveWatch == 0)
            AIMP_INFO("  If it held, +0x470 drives the character and puppeting is viable. "
                      "If it was overwritten, that field is an output of physics or "
                      "animation and we have to hook whatever produces it.");
    }

    // Ask the CPU who writes the transform, rather than guessing.
    if (g_watchArmed)
    {
        g_watchArmed = false;
        float d = 0.0f;
        const uintptr_t npc = FindNearestNpc(playerPos, &d);
        if (!npc)
        {
            AIMP_WARN("write watch: no NPC found");
        }
        else
        {
            char nm[64] = {};
            ReadName(npc + kCharacterNameOffset, nm, sizeof(nm));
            AIMP_INFO("write watch: target %08X %s at %.1fm",
                      (unsigned)npc, nm[0] ? nm : "(no name)", d);
            WriteWatchArm(npc + kCharacterPosOffset, nm[0] ? nm : "npc");
        }
    }

    if (!g_moveArmed) return;
    g_moveArmed = false;

    float dist = 0.0f;
    const uintptr_t npc = FindNearestNpc(playerPos, &dist);
    if (!npc)
    {
        AIMP_WARN("entity move: no NPC found to move");
        return;
    }

    char name[64] = {};
    ReadName(npc + kCharacterNameOffset, name, sizeof(name));

    float before[3] = {0, 0, 0};
    ReadFloat3(npc + kCharacterPosOffset, before);

    // Put it three metres in front of the player, at the player's height, so
    // it lands somewhere visible rather than inside geometry.
    const float fwd[3] = { sinf(playerYaw), 0.0f, cosf(playerYaw) };
    g_moveWanted[0] = playerPos[0] + fwd[0] * 3.0f;
    g_moveWanted[1] = playerPos[1];
    g_moveWanted[2] = playerPos[2] + fwd[2] * 3.0f;

    AIMP_INFO("=== entity move: %08X %s, %.1fm away ===",
              (unsigned)npc, name[0] ? name : "(no name)", dist);
    AIMP_INFO("  was (%8.2f %8.2f %8.2f)", before[0], before[1], before[2]);
    AIMP_INFO("  writing (%8.2f %8.2f %8.2f)", g_moveWanted[0], g_moveWanted[1], g_moveWanted[2]);

    if (!WriteFloat3(npc + kCharacterPosOffset, g_moveWanted))
    {
        AIMP_ERR("  write faulted -- address no longer valid");
        return;
    }

    g_moveTarget = npc;
    g_moveWatch  = 6;
}



// --- what distinguishes the player from an NPC -----------------------------

namespace {

bool g_diffArmed = false;

constexpr size_t kCharacterSize = 0x42D0;

// Collect every live character, player first.
int CollectCharacters(const float playerPos[3], uintptr_t* out, int maxOut, int* playerIndex)
{
    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t want = reinterpret_cast<uintptr_t>(exe) + kCharacterVTableRVA;

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    // Narrow to the known arena when we have one. This is the difference
    // between a one-second freeze and something unnoticeable.
    const bool narrow = (g_charRegionBase != 0 && g_charRegionSize != 0);
    if (narrow)
    {
        addr = g_charRegionBase;
        maxAddr = g_charRegionBase + g_charRegionSize;
    }

    int n = 0;
    float best = 1e30f;
    *playerIndex = -1;

    while (addr < maxAddr)
    {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    size = mbi.RegionSize;

        uintptr_t scanBegin=0,scanEnd=0;
        if (Readable(mbi) && entity_tracking_native::ScanIntersection(addr,maxAddr,base,size,scanBegin,scanEnd))
        {
            static uintptr_t hits[512];
            const size_t kChunk = 256 * 1024;
            const auto scanSize=scanEnd-scanBegin;
            for (size_t off = 0; off < scanSize && n < maxOut; off += kChunk)
            {
                const size_t len = (scanSize - off < kChunk) ? (scanSize - off) : kChunk;
                const int found = FindVTableRefs(scanBegin + off, len, want, hits,
                                                 (int)(sizeof(hits) / sizeof(hits[0])));
                for (int i = 0; i < found && n < maxOut; ++i)
                {
                    float p[3];
                    if (!ReadFloat3(hits[i] + kCharacterPosOffset, p)) continue;
                    if (!PlausibleCoord(p[0]) || !PlausibleCoord(p[1]) || !PlausibleCoord(p[2]))
                        continue;
                    if (p[0] == 0.0f && p[1] == 0.0f && p[2] == 0.0f) continue;
                    const float dx = p[0] - playerPos[0];
                    const float dy = p[1] - playerPos[1];
                    const float dz = p[2] - playerPos[2];
                    const float dsq = dx*dx + dy*dy + dz*dz;
                    out[n] = hits[i];
                    if (dsq < best) { best = dsq; *playerIndex = n; }
                    ++n;
                }
            }
        }
        if (size == 0) break;
        addr = base + size;
    }

    if (n > 0)
    {
        // Remember the arena for next time.
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(out[0]), &mbi, sizeof(mbi)) == sizeof(mbi))
        {
            g_charRegionBase = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
            // Cover the whole allocation, not just the region the first hit
            // landed in -- characters allocated later may sit further along it.
            g_charRegionSize = mbi.RegionSize +
                               (reinterpret_cast<uintptr_t>(mbi.BaseAddress) - g_charRegionBase);
            if (g_charRegionSize < 0x400000) g_charRegionSize = 0x400000;
        }
    }
    else if (narrow)
    {
        // The arena moved (a level change). Drop the hint so the next call
        // sweeps properly instead of looking in the wrong place forever.
        g_charRegionBase = 0;
        g_charRegionSize = 0;
    }

    return n;
}

} // namespace

void EntityDiffStep() { g_diffArmed = true; }

void EntityDiffTick(const float playerPos[3])
{
    if (!g_diffArmed) return;
    g_diffArmed = false;

    uintptr_t chars[16] = {};
    int playerIdx = -1;
    const int count = CollectCharacters(playerPos, chars, 16, &playerIdx);

    if (count < 3 || playerIdx < 0)
    {
        AIMP_WARN("entity diff: need the player and at least two NPCs, found %d character(s). "
                  "Try somewhere with more people around.", count);
        return;
    }

    const uintptr_t player = chars[playerIdx];
    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t exeBase = reinterpret_cast<uintptr_t>(exe);

    char pname[64] = {};
    ReadName(player + kCharacterNameOffset, pname, sizeof(pname));
    AIMP_INFO("=== entity diff: player %08X (%s) vs %d NPC(s) ===",
              (unsigned)player, pname[0] ? pname : "?", count - 1);

    int reported = 0;
    for (size_t off = 0; off + 4 <= kCharacterSize && reported < 60; off += 4)
    {
        uint32_t pv = 0;
        if (ReadWords(player + off, &pv, 1) != 1) continue;

        // Every NPC must agree with every other NPC, and all must differ from
        // the player. Anything that varies between individuals is excluded by
        // construction, which is what keeps this list short enough to read.
        uint32_t npcVal = 0;
        bool first = true, unanimous = true;
        for (int i = 0; i < count && unanimous; ++i)
        {
            if (i == playerIdx) continue;
            uint32_t v = 0;
            if (ReadWords(chars[i] + off, &v, 1) != 1) { unanimous = false; break; }
            if (first) { npcVal = v; first = false; }
            else if (v != npcVal) unanimous = false;
        }
        if (!unanimous || first) continue;
        if (npcVal == pv) continue;

        // Describe what kind of value it is, since that hints at what it does.
        const char* kind = "";
        if (pv <= 1 && npcVal <= 1)                     kind = "  <- boolean";
        else if (pv < 256 && npcVal < 256)              kind = "  <- small int / enum";
        else if ((pv > exeBase && pv < exeBase + 0x2000000) ||
                 (npcVal > exeBase && npcVal < exeBase + 0x2000000))
                                                        kind = "  <- code pointer (sub-object vtable?)";

        AIMP_INFO("  +0x%04X  player %08X   all NPCs %08X%s",
                  (unsigned)off, pv, npcVal, kind);
        ++reported;
    }

    if (reported == 0)
        AIMP_INFO("  nothing differs consistently -- the player may be identified by "
                  "an external pointer rather than by a field on the object.");
    else
        AIMP_INFO("  %d field(s) where the player differs and all NPCs agree. "
                  "A boolean or small enum here is the likely 'is player' flag.", reported);
}



// --- poke a field on an NPC ------------------------------------------------

namespace {

bool g_pokeArmed = false;
bool g_dumpFieldsArmed = false;

// What we changed, so it can be undone.
struct Poked { uintptr_t addr; uint32_t original; };
Poked g_poked[8];
int   g_pokedCount = 0;
uintptr_t g_pokedNpc = 0;

bool WriteWord(uintptr_t addr, uint32_t v)
{
    __try
    {
        *reinterpret_cast<uint32_t*>(addr) = v;
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

// "0x2E4=1,0x310=1,0x314=1" -- offsets and values, hex or decimal.
int ParsePokeList(const char* spec, uint32_t* offs, uint32_t* vals, int maxOut)
{
    int n = 0;
    const char* p = spec;
    while (*p && n < maxOut)
    {
        while (*p == ' ' || *p == ',') ++p;
        if (!*p) break;
        char* end = nullptr;
        const unsigned long off = strtoul(p, &end, 0);
        if (end == p) break;
        p = end;
        while (*p == ' ') ++p;
        if (*p != '=') break;
        ++p;
        const unsigned long val = strtoul(p, &end, 0);
        if (end == p) break;
        p = end;
        offs[n] = static_cast<uint32_t>(off);
        vals[n] = static_cast<uint32_t>(val);
        ++n;
    }
    return n;
}

} // namespace

// Defined further down, alongside the tracking code it shares helpers with.
// Declared at namespace scope, not inside the anonymous namespace above --
// those are different symbols and the mismatch only shows up at link time.
void EntityDumpFields(const float playerPos[3]);

void EntityPokeStep() { g_pokeArmed = true; }
void EntityDumpFieldsStep() { g_dumpFieldsArmed = true; }

void EntityPokeTick(const float playerPos[3])
{
    if (g_dumpFieldsArmed)
    {
        g_dumpFieldsArmed = false;
        EntityDumpFields(playerPos);
    }

    if (!g_pokeArmed) return;
    g_pokeArmed = false;

    // Second press restores whatever the first press changed.
    if (g_pokedCount > 0)
    {
        AIMP_INFO("=== entity poke: restoring %d field(s) on %08X ===",
                  g_pokedCount, (unsigned)g_pokedNpc);
        for (int i = 0; i < g_pokedCount; ++i)
        {
            uint32_t now = 0;
            ReadWords(g_poked[i].addr, &now, 1);
            const bool ok = WriteWord(g_poked[i].addr, g_poked[i].original);
            AIMP_INFO("  %08X  was %08X while poked, restored to %08X%s",
                      (unsigned)g_poked[i].addr, now, g_poked[i].original,
                      ok ? "" : "  (WRITE FAILED)");
        }
        g_pokedCount = 0;
        g_pokedNpc = 0;
        return;
    }

    const std::string& spec = Config::Get().pokeFields;
    if (spec.empty())
    {
        AIMP_WARN("entity poke: nothing to write. Set poke_fields in aimp.ini, e.g. "
                  "poke_fields = 0x2E4=1,0x310=1,0x314=1   (then F7 to reload)");
        return;
    }

    uint32_t offs[8] = {}, vals[8] = {};
    const int n = ParsePokeList(spec.c_str(), offs, vals, 8);
    if (n == 0)
    {
        AIMP_WARN("entity poke: could not parse poke_fields = '%s'", spec.c_str());
        return;
    }

    float dist = 0.0f;
    const uintptr_t npc = FindNearestNpc(playerPos, &dist);
    if (!npc)
    {
        AIMP_WARN("entity poke: no NPC nearby");
        return;
    }

    char name[64] = {};
    ReadName(npc + kCharacterNameOffset, name, sizeof(name));
    AIMP_INFO("=== entity poke: %08X %s at %.1fm ===",
              (unsigned)npc, name[0] ? name : "(no name)", dist);

    g_pokedNpc = npc;
    g_pokedCount = 0;
    for (int i = 0; i < n; ++i)
    {
        const uintptr_t addr = npc + offs[i];
        uint32_t before = 0;
        if (ReadWords(addr, &before, 1) != 1)
        {
            AIMP_WARN("  +0x%04X unreadable, skipped", offs[i]);
            continue;
        }
        if (!WriteWord(addr, vals[i]))
        {
            AIMP_WARN("  +0x%04X write faulted", offs[i]);
            continue;
        }
        g_poked[g_pokedCount].addr = addr;
        g_poked[g_pokedCount].original = before;
        ++g_pokedCount;
        AIMP_INFO("  +0x%04X  %08X -> %08X", offs[i], before, vals[i]);
    }
    AIMP_INFO("  press the key again to put %d field(s) back.", g_pokedCount);
}



// --- live character tracking -----------------------------------------------

namespace {

struct Tracked
{
    entity_tracking_native::Identity identity;
    uintptr_t addr;
    char      name[32];
    float     lastPos[3];
    float     yaw;
};

constexpr unsigned TrackMarkerCapacity=16; // GameState's reserved 0x9000..0x900F range.
Tracked g_tracked[TrackMarkerCapacity];
int     g_trackedCount = 0;
bool    g_trackScanArmed = false;
uint32_t g_trackGeneration=0;
uintptr_t g_trackPlayer=0;

} // namespace

void EntityTrackScan() { g_trackScanArmed = true; }

// Dump the interpretable fields of the nearest character.
//
// Hunting for something like health means looking at the object rather than
// diffing it -- a health value is per-instance, so the player-vs-NPC filter
// throws it away by design. Printing every field that reads as a plausible
// number gives a shortlist to poke, and round values (100, 1.0) tend to
// announce themselves.
void EntityDumpFields(const float playerPos[3])
{
    float dist = 0.0f;
    const uintptr_t npc = FindNearestNpc(playerPos, &dist);
    if (!npc) { AIMP_WARN("field dump: no character nearby"); return; }

    char name[64] = {};
    ReadName(npc + kCharacterNameOffset, name, sizeof(name));
    AIMP_INFO("=== field dump: %08X %s at %.1fm ===",
              (unsigned)npc, name[0] ? name : "?", dist);

    int shown = 0;
    for (size_t off = 0; off + 4 <= kCharacterSize && shown < 120; off += 4)
    {
        uint32_t w = 0;
        if (ReadWords(npc + off, &w, 1) != 1) continue;
        if (w == 0) continue;

        const float f = *reinterpret_cast<const float*>(&w);
        const bool niceFloat =
            (f > 0.05f && f < 100000.0f) &&
            (f == (float)(int)f || (f > 0.05f && f < 2.5f));
        const bool smallInt = (w >= 1 && w <= 5000);

        if (!niceFloat && !smallInt) continue;

        char note[64] = "";
        if (niceFloat && (f == 100.0f || f == 1.0f || f == 50.0f || f == 200.0f))
            _snprintf_s(note, sizeof(note), _TRUNCATE, "  <- round value");

        AIMP_INFO("  +0x%04X  %08X   int %-6u  float %-12.4f%s",
                  (unsigned)off, w, w, f, note);
        ++shown;
    }
    AIMP_INFO("  %d numeric field(s). Poke candidates with poke_fields + F7.", shown);

    // Second pass: the object graph.
    //
    // Four state fields now write cleanly and change nothing, which suggests
    // this object may be a record of a character rather than the thing being
    // simulated. If so, what actually matters is whatever it POINTS AT -- so
    // list the members that hold heap pointers to objects with a vtable, and
    // name that vtable. Those are the real sub-objects: physics body,
    // behaviour, animation, inventory.
    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t exeBase = reinterpret_cast<uintptr_t>(exe);
    const uintptr_t exeEnd  = exeBase + 0x2000000;

    AIMP_INFO("  --- sub-objects it points at ---");
    int ptrs = 0;
    for (size_t off = 0; off + 4 <= kCharacterSize && ptrs < 60; off += 4)
    {
        uint32_t w = 0;
        if (ReadWords(npc + off, &w, 1) != 1) continue;
        // A heap pointer, not a small integer and not inside the image.
        if (w < 0x00100000u || w >= 0x80000000u) continue;
        if (w >= exeBase && w < exeEnd) continue;
        if (w & 3) continue;

        // Does it look like an object? First word should be a vtable.
        uint32_t vt = 0;
        if (ReadWords(w, &vt, 1) != 1) continue;
        if (vt <= exeBase || vt >= exeEnd) continue;
        uint32_t slot0 = 0;
        if (ReadWords(vt, &slot0, 1) != 1) continue;
        if (slot0 <= exeBase || slot0 >= exeEnd) continue;

        AIMP_INFO("    +0x%04X -> %08X   vtable AI.exe+0x%06X",
                  (unsigned)off, w, (unsigned)(vt - exeBase));
        ++ptrs;
    }
    AIMP_INFO("    %d sub-object(s). A vtable here can be identified the same way "
              "the character class was -- by the strings its methods reference.", ptrs);
}

void EntityTrackTick(const float playerPos[3])
{
    if (!Config::Get().showCharacters)
    {
        GameState::Get().RemoveNpcMarkers();
        g_trackedCount = 0;
        g_trackGeneration=0;g_trackPlayer=0;g_playerCharacter=0;
        return;
    }

    // Present must never perform the legacy heap sweep. The bounded native
    // registry supplies new/retired actors every frame; names and orientation
    // caches survive only the exact body/id/type/link and load generation.
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto read=[](uintptr_t at,uint32_t* value){
        if(!at||at>0xfffffffbu)return false;
        return ReadWords(at,value,1)==1;
    };
    const auto generation=[](){return CharacterSpawnGeneration();};
    entity_tracking_native::Snapshot native;
    const bool requested=g_trackScanArmed;g_trackScanArmed=false;
    LARGE_INTEGER before{},after{},frequency{};
    if(requested){QueryPerformanceFrequency(&frequency);QueryPerformanceCounter(&before);}
    const bool captured=entity_tracking_native::Capture(base,read,generation,native);
    if(requested){
        QueryPerformanceCounter(&after);
        AIMP_INFO("character tracking: bounded registry generation=%u rows=%u captured=%d elapsedUs=%llu; no heap scan",
            generation(),native.count,captured,frequency.QuadPart?static_cast<unsigned long long>(
                (after.QuadPart-before.QuadPart)*1000000/frequency.QuadPart):0);
    }
    if(!captured){
        GameState::Get().RemoveNpcMarkers();g_trackedCount=0;
        g_trackGeneration=0;g_trackPlayer=0;g_playerCharacter=0;return;
    }
    if(native.generation!=g_trackGeneration||native.player!=g_trackPlayer){
        GameState::Get().RemoveNpcMarkers();g_trackedCount=0;
        g_trackGeneration=native.generation;g_trackPlayer=native.player;
    }
    Tracked next[TrackMarkerCapacity]{};int nextCount=0;
    for(unsigned i=0;i<native.count&&unsigned(nextCount)<TrackMarkerCapacity;++i){
        const auto& actor=native.actors[i];if(actor.body==native.player)continue;
        Tracked item{};bool reused=false;
        for(int j=0;j<g_trackedCount;++j)if(entity_tracking_native::Same(g_tracked[j].identity,actor)){
            item=g_tracked[j];reused=true;break;
        }
        item.identity=actor;item.addr=actor.body;
        if(!reused){
            ReadName(actor.body+kCharacterNameOffset,item.name,sizeof(item.name));
            if(!ReadFloat3(actor.body+kCharacterPosOffset,item.lastPos))continue;
        }
        next[nextCount++]=item;
    }
    std::copy(next,next+nextCount,g_tracked);g_trackedCount=nextCount;g_playerCharacter=native.player;
    {
        static int lastCount = -1;
        if (g_trackedCount != lastCount)
        {
            lastCount = g_trackedCount;
            AIMP_INFO("character tracking: %d character(s) besides you", g_trackedCount);
            for (int k = 0; k < g_trackedCount; ++k)
            {
                const float dx = g_tracked[k].lastPos[0] - playerPos[0];
                const float dy = g_tracked[k].lastPos[1] - playerPos[1];
                const float dz = g_tracked[k].lastPos[2] - playerPos[2];
                AIMP_INFO("    %08X %-16s %.1fm", (unsigned)g_tracked[k].addr,
                          g_tracked[k].name[0] ? g_tracked[k].name : "?",
                          sqrtf(dx*dx + dy*dy + dz*dz));
            }
        }
    }

    // Cheap per-frame part: read each cached transform and hand it to the
    // renderer as a marker.
    const double now = NowSeconds();
    for (int i = 0; i < g_trackedCount; ++i)
    {
        Tracked& t = g_tracked[i];
        float p[3];
        if (!ReadFloat3(t.addr + kCharacterPosOffset, p) ||
            !PlausibleCoord(p[0]) || !PlausibleCoord(p[1]) || !PlausibleCoord(p[2]) ||
            !entity_tracking_native::Current(base,t.identity,read,generation)) {
            GameState::Get().RemoveSynthetic(0x9000u + i);
            continue;
        }

        // No orientation field is known yet, so face the direction of travel --
        // which is right often enough to be useful and obviously wrong when the
        // character is standing still.
        const float dx = p[0] - t.lastPos[0], dz = p[2] - t.lastPos[2];
        if (dx*dx + dz*dz > 0.0004f)
            t.yaw = atan2f(dx, dz);
        t.lastPos[0] = p[0]; t.lastPos[1] = p[1]; t.lastPos[2] = p[2];

        PlayerPose pose;
        // The transform is already at eye height, not the feet. Measured, not
        // assumed: the player's camera Y and the character object's +0x470 Y
        // read 9.14 and 9.17 in the same frame. Adding an eye offset on top of
        // that floated every marker a metre and a half above its owner's head.
        pose.position = glm::vec3(p[0], p[1], p[2]);
        pose.yaw   = t.yaw;
        pose.pitch = 0.0f;
        // Ids well clear of the real peer range so these cannot collide with
        // an actual player.
        GameState::Get().UpsertSynthetic(0x9000u + i,
                                         t.name[0] ? t.name : "npc", pose, now);
    }
    // Slots left behind by a smaller scan must not remain frozen forever.
    for (unsigned i = unsigned(g_trackedCount); i < TrackMarkerCapacity; ++i)
        GameState::Get().RemoveSynthetic(0x9000u + i);
    if(generation()!=native.generation||npc_position_native::NativePlayer(base,read)!=native.player){
        GameState::Get().RemoveNpcMarkers();g_trackedCount=0;
        g_trackGeneration=0;g_trackPlayer=0;g_playerCharacter=0;
    }
}



// --- who holds a pointer to the player? ------------------------------------

namespace {

bool g_refsArmed = false;

} // namespace

void EntityRefsStep() { g_refsArmed = true; }

void EntityRefsTick(const float playerPos[3])
{
    if (!g_refsArmed) return;
    g_refsArmed = false;

    // Locate ourselves. This one deliberately sweeps wide rather than using the
    // cached arena, because a stale hint would give a stale address and every
    // reference found afterwards would be meaningless.
    g_charRegionBase = 0;
    g_charRegionSize = 0;

    uintptr_t chars[16] = {};
    int playerIdx = -1;
    const int n = CollectCharacters(playerPos, chars, 16, &playerIdx);
    if (playerIdx < 0 || playerIdx >= n)
    {
        AIMP_WARN("refs: could not find your character");
        return;
    }
    const uintptr_t me = chars[playerIdx];

    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t exeBase = reinterpret_cast<uintptr_t>(exe);
    uintptr_t exeEnd = exeBase + 0x2000000;
    {
        // Real image extent, so "is this a global" is an accurate question.
        auto dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(exe);
        auto nt  = reinterpret_cast<const IMAGE_NT_HEADERS*>(
                       reinterpret_cast<const uint8_t*>(exe) + dos->e_lfanew);
        exeEnd = exeBase + nt->OptionalHeader.SizeOfImage;
    }

    AIMP_INFO("=== refs to your character %08X ===", (unsigned)me);

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    int globals = 0, heapRefs = 0, shown = 0;

    while (addr < maxAddr)
    {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    size = mbi.RegionSize;

        // Note: NOT restricted to MEM_PRIVATE here. A global lives in the
        // image's data section, which is MEM_IMAGE -- excluding it, as the
        // other scans do, would hide exactly the thing we are looking for.
        const bool readable =
            mbi.State == MEM_COMMIT &&
            !(mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
            (mbi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY |
                            PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY |
                            PAGE_READONLY | PAGE_EXECUTE_READ)) != 0;

        if (readable && size >= 4)
        {
            static uintptr_t hits[512];
            const size_t kChunk = 256 * 1024;
            for (size_t off = 0; off < size; off += kChunk)
            {
                const size_t len = (size - off < kChunk) ? (size - off) : kChunk;
                const int found = FindVTableRefs(base + off, len, me, hits,
                                                 (int)(sizeof(hits) / sizeof(hits[0])));
                for (int i = 0; i < found; ++i)
                {
                    const bool isGlobal = (hits[i] >= exeBase && hits[i] < exeEnd);
                    if (isGlobal) ++globals; else ++heapRefs;

                    // Globals are the interesting ones, so they are always
                    // printed; heap references are summarised.
                    if (isGlobal && shown < 40)
                    {
                        AIMP_INFO("  GLOBAL  AI.exe+0x%06X  holds your character",
                                  (unsigned)(hits[i] - exeBase));
                        ++shown;
                    }
                }
            }
        }
        if (size == 0) break;
        addr = base + size;
    }

    AIMP_INFO("  %d global(s) in AI.exe, %d heap reference(s)", globals, heapRefs);
    if (globals == 0)
        AIMP_INFO("  No global holds it -- the player is not tracked by a singleton "
                  "pointer, which is GOOD news for a second player.");
    else if (globals == 1)
        AIMP_INFO("  Exactly one global. That is the singleton, and every "
                  "'is this the player' test in the game almost certainly reads it.");
    else
        AIMP_INFO("  Several globals hold it -- likely one real owner plus cached "
                  "copies in subsystems.");
}



// --- hold a character at the player's position -----------------------------

namespace {

uintptr_t g_dragTarget = 0;
int       g_dragReport = 0;

} // namespace

void EntityDragToggle()
{
    if (g_dragTarget)
    {
        AIMP_INFO("drag: released %08X", (unsigned)g_dragTarget);
        g_dragTarget = 0;
        return;
    }
    g_dragTarget = 1;      // resolved on the next tick, where we have a position
}

bool EntityDragActive() { return g_dragTarget != 0; }

bool EntityPlayerCharacterPosition(float out[3])
{
    return g_playerCharacter != 0 && ReadFloat3(g_playerCharacter + kCharacterPosOffset, out);
}

void EntityDragTick(const float playerPos[3])
{
    if (g_dragTarget == 1)
    {
        float dist = 0.0f;
        const uintptr_t npc = FindNearestNpc(playerPos, &dist);
        if (!npc)
        {
            AIMP_WARN("drag: no character to grab");
            g_dragTarget = 0;
            return;
        }
        char name[64] = {};
        ReadName(npc + kCharacterNameOffset, name, sizeof(name));
        AIMP_INFO("drag: holding %08X %s (was %.1fm away) at your position",
                  (unsigned)npc, name[0] ? name : "?", dist);
        g_dragTarget = npc;
        g_dragReport = 0;
    }

    if (g_dragTarget <= 1) return;

    // Two metres in front, not exactly on top of the camera, so the result is
    // actually visible rather than clipped inside our own view.
    const PlayerPose lp = GameState::Get().LocalPose();
    const float fwd[3] = { sinf(lp.yaw), 0.0f, cosf(lp.yaw) };
    const float want[3] = { playerPos[0] + fwd[0] * 2.0f,
                            playerPos[1],
                            playerPos[2] + fwd[2] * 2.0f };

    float before[3] = {0, 0, 0};
    ReadFloat3(g_dragTarget + kCharacterPosOffset, before);
    WriteFloat3(g_dragTarget + kCharacterPosOffset, want);

    // Report occasionally: whether the character was where we last put it tells
    // us whether we are winning the race with physics or losing it every frame.
    if ((++g_dragReport % 120) == 0)
    {
        const float dx = before[0] - want[0];
        const float dy = before[1] - want[1];
        const float dz = before[2] - want[2];
        const float drift = sqrtf(dx*dx + dy*dy + dz*dz);
        AIMP_INFO("drag: found it %.2fm from where we put it last frame%s",
                  drift, drift < 0.25f ? "   (we are winning)" : "   (physics is winning)");
    }
}



// --- which classes are standing near me ------------------------------------

namespace {

bool g_nearbyArmed = false;

} // namespace

void EntityNearbyStep() { g_nearbyArmed = true; }

void EntityNearbyTick(const float playerPos[3])
{
    if (!g_nearbyArmed) return;
    g_nearbyArmed = false;

    HMODULE exe = GetModuleHandleA(nullptr);
    const uintptr_t exeBase = reinterpret_cast<uintptr_t>(exe);
    const uintptr_t exeEnd  = exeBase + 0x2000000;

    struct Group
    {
        uintptr_t vtable;
        int       offset;
        int       hits;
        float     nearest;
        uintptr_t example;
    };
    static Group groups[128];
    int groupCount = 0;

    // Anything with a position within this radius is worth knowing about. Big
    // enough to catch a Joe across the room, small enough that the whole level
    // does not qualify.
    const float kRadius = 20.0f;

    // Hard ceiling on work per press. Without it the cost scales with how
    // cluttered the room is, and a busy scene locks the game up for seconds.
    const int kMaxExamined = 6000;

    SYSTEM_INFO si = {};
    GetSystemInfo(&si);
    uintptr_t addr = reinterpret_cast<uintptr_t>(si.lpMinimumApplicationAddress);
    const uintptr_t maxAddr = reinterpret_cast<uintptr_t>(si.lpMaximumApplicationAddress);

    int examined = 0;

    while (addr < maxAddr)
    {
        MEMORY_BASIC_INFORMATION mbi = {};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi))
            break;
        const uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const size_t    size = mbi.RegionSize;

        if (Readable(mbi) && size >= 16)
        {
            static Hit hits[4096];
            const size_t kChunk = 64 * 1024;
            for (size_t off = 0; off < size; off += kChunk)
            {
                const size_t len = (size - off < kChunk) ? (size - off) : kChunk;
                const int n = ScanChunk(base + off, len, playerPos, kRadius,
                                        hits, (int)(sizeof(hits) / sizeof(hits[0])));
                for (int i = 0; i < n && examined < kMaxExamined; ++i)
                {
                    ++examined;

                    // Walk back to the object header.
                    //
                    // Bounded at 512 bytes rather than 2048. A 20 metre radius
                    // matches tens of thousands of float triples, and at 2 KB
                    // each that is tens of millions of guarded reads on the
                    // render thread -- which froze the game outright. Most
                    // objects put their transform well within 512 bytes of the
                    // vtable anyway; the character class has it at 0x470.
                    uintptr_t vtable = 0;
                    int fieldOff = 0;
                    for (int back = 4; back <= 512; back += 4)
                    {
                        uintptr_t v = 0;
                        if (!ReadPtr(hits[i].addr - back, &v)) break;
                        if (v <= exeBase + 0x1000 || v >= exeEnd) continue;
                        uintptr_t s0 = 0, s1 = 0;
                        if (!ReadPtr(v, &s0) || !ReadPtr(v + 4, &s1)) continue;
                        if (s0 > exeBase && s0 < exeEnd && s1 > exeBase && s1 < exeEnd)
                        {
                            vtable = v; fieldOff = back; break;
                        }
                    }
                    if (!vtable) continue;

                    const float dx = hits[i].v[0] - playerPos[0];
                    const float dy = hits[i].v[1] - playerPos[1];
                    const float dz = hits[i].v[2] - playerPos[2];
                    const float dist = sqrtf(dx*dx + dy*dy + dz*dz);

                    Group* g = nullptr;
                    for (int k = 0; k < groupCount; ++k)
                        if (groups[k].vtable == vtable && groups[k].offset == fieldOff)
                        { g = &groups[k]; break; }
                    if (!g && groupCount < 128)
                    {
                        g = &groups[groupCount++];
                        g->vtable = vtable; g->offset = fieldOff;
                        g->hits = 0; g->nearest = 1e30f; g->example = hits[i].addr;
                    }
                    if (!g) continue;
                    ++g->hits;
                    if (dist < g->nearest) { g->nearest = dist; g->example = hits[i].addr; }
                }
            }
        }
        if (size == 0) break;
        addr = base + size;
    }

    // Closest first: whatever is standing next to you is the interesting one.
    for (int i = 0; i < groupCount; ++i)
        for (int j = i + 1; j < groupCount; ++j)
            if (groups[j].nearest < groups[i].nearest)
            { Group t = groups[i]; groups[i] = groups[j]; groups[j] = t; }

    AIMP_INFO("=== classes with a position within %.0fm (%d examined%s, %d class+offset) ===",
              kRadius, examined,
              examined >= kMaxExamined ? ", capped" : "", groupCount);
    for (int i = 0; i < groupCount && i < 30; ++i)
    {
        const bool known = (groups[i].vtable - exeBase) == kCharacterVTableRVA;
        AIMP_INFO("  vtable AI.exe+0x%06X  pos at +0x%-4X  x%-3d  nearest %6.2fm  %08X%s",
                  (unsigned)(groups[i].vtable - exeBase), groups[i].offset,
                  groups[i].hits, groups[i].nearest, (unsigned)groups[i].example,
                  known ? "   <- the class we have been probing" : "");
    }
    AIMP_INFO("  A class with an instance a couple of metres away is whatever is "
              "standing next to you.");
}



// --- watch an NPC's AI blackboard ------------------------------------------

namespace {

// The blackboard objects hang off the character here. Found by dumping a
// Working Joe's sub-objects: four consecutive pointers to classes whose methods
// reference CHARACTER_BB_ENTRY_HAVE_CURRENT_TARGET and friends.
constexpr int kBlackboardOffset = 0x3154;
constexpr int kBlackboardCount  = 4;

// How much of each blackboard object to watch. Enough to cover the entries,
// small enough that comparing it every few frames is free.
constexpr int kBbBytes = 0x300;

uintptr_t g_bbCharacter = 0;
uintptr_t g_bbObjects[kBlackboardCount] = {};
uint8_t   g_bbSnapshot[kBlackboardCount][kBbBytes] = {};

// How often each field has changed.
//
// Most blackboard traffic is timers and tick counters -- they move every single
// sample and bury everything else. A perception flag is the opposite: it sits
// still and then flips when the AI notices something. So count changes per
// field and stop reporting the ones that never stop moving; what survives is
// the rare, meaningful events.
uint16_t  g_bbChanges[kBlackboardCount][kBbBytes / 4] = {};
int       g_bbSamples = 0;
constexpr int kBbNoisyAfter = 4;
bool      g_bbHaveSnapshot = false;
int       g_bbCountdown = 0;

bool ReadBytes(uintptr_t addr, uint8_t* out, int count)
{
    __try
    {
        const uint8_t* p = reinterpret_cast<const uint8_t*>(addr);
        for (int i = 0; i < count; ++i) out[i] = p[i];
        return true;
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
}

} // namespace

void EntityBlackboardToggle()
{
    if (g_bbCharacter)
    {
        AIMP_INFO("blackboard: stopped watching %08X", (unsigned)g_bbCharacter);
        g_bbCharacter = 0;
        g_bbHaveSnapshot = false;
        return;
    }
    g_bbCharacter = 1;      // resolved next tick, where a position is available
}

void EntityBlackboardTick(const float playerPos[3])
{
    if (g_bbCharacter == 1)
    {
        float dist = 0.0f;
        const uintptr_t npc = FindNearestNpc(playerPos, &dist);
        if (!npc)
        {
            AIMP_WARN("blackboard: no character nearby");
            g_bbCharacter = 0;
            return;
        }

        char name[64] = {};
        ReadName(npc + kCharacterNameOffset, name, sizeof(name));

        int got = 0;
        for (int i = 0; i < kBlackboardCount; ++i)
        {
            uint32_t p = 0;
            g_bbObjects[i] = 0;
            if (ReadWords(npc + kBlackboardOffset + i * 4, &p, 1) != 1) continue;
            if (p < 0x00100000u || p >= 0x80000000u) continue;
            g_bbObjects[i] = p;
            ++got;
        }

        if (got == 0)
        {
            AIMP_WARN("blackboard: %s has no blackboard pointers at +0x%X",
                      name[0] ? name : "?", kBlackboardOffset);
            g_bbCharacter = 0;
            return;
        }

        AIMP_INFO("=== blackboard watch: %08X %s at %.1fm, %d object(s) ===",
                  (unsigned)npc, name[0] ? name : "?", dist, got);
        for (int i = 0; i < kBlackboardCount; ++i)
            if (g_bbObjects[i])
                AIMP_INFO("    [%d] %08X", i, (unsigned)g_bbObjects[i]);
        AIMP_INFO("  Now walk in and out of its view. Fields that flip are its "
                  "perception of you.");

        g_bbCharacter = npc;
        g_bbHaveSnapshot = false;
        g_bbCountdown = 0;
        g_bbSamples = 0;
        memset(g_bbChanges, 0, sizeof(g_bbChanges));
        return;
    }

    if (g_bbCharacter <= 1) return;

    // Sample a few times a second -- often enough to catch a state change,
    // rarely enough to cost nothing.
    if (--g_bbCountdown > 0) return;
    g_bbCountdown = 15;

    uint8_t now[kBbBytes];
    int reported = 0;

    for (int i = 0; i < kBlackboardCount; ++i)
    {
        if (!g_bbObjects[i]) continue;
        if (!ReadBytes(g_bbObjects[i], now, kBbBytes)) continue;

        if (g_bbHaveSnapshot)
        {
            for (int off = 0; off + 4 <= kBbBytes && reported < 12; off += 4)
            {
                const uint32_t a = *reinterpret_cast<const uint32_t*>(&g_bbSnapshot[i][off]);
                const uint32_t b = *reinterpret_cast<const uint32_t*>(&now[off]);
                if (a == b) continue;

                uint16_t& count = g_bbChanges[i][off / 4];
                if (count < 0xFFFF) ++count;

                // A field that has already changed several times is a clock,
                // not a decision. Report it once as it is retired, then never
                // again -- so the log settles down to only the rare events.
                if (count > kBbNoisyAfter) continue;
                if (count == kBbNoisyAfter)
                {
                    AIMP_INFO("  bb[%d]+0x%03X  changes constantly, ignoring "
                              "(timer or counter)", i, off);
                    ++reported;
                    continue;
                }

                // Show both readings. A heap pointer and a small float are
                // indistinguishable by value -- 0x3D28xxxx is both a plausible
                // pointer and 0.041 as a float -- and guessing wrong made real
                // pointer changes look like nothing happening.
                const float fa = *reinterpret_cast<const float*>(&a);
                const float fb = *reinterpret_cast<const float*>(&b);
                const char* note = "";
                if (a <= 1 && b <= 1)                       note = "   <- boolean";
                else if ((a > 0x01000000u && a < 0x80000000u && (a & 3) == 0) ||
                         (b > 0x01000000u && b < 0x80000000u && (b & 3) == 0))
                                                            note = "   <- maybe a pointer";
                AIMP_INFO("  bb[%d]+0x%03X  %08X -> %08X   (as float %.3f -> %.3f)%s",
                          i, off, a, b, fa, fb, note);
                ++reported;
            }
        }
        memcpy(g_bbSnapshot[i], now, kBbBytes);
    }

    g_bbHaveSnapshot = true;
    ++g_bbSamples;
}


int EntitySnapshot(const float playerPos[3], char* buf, int cap)
{
    uintptr_t chars[32];
    int playerIdx = -1;
    const int n = CollectCharacters(playerPos, chars, 32, &playerIdx);
    int used = 0;
    for (int i = 0; i < n && used < cap - 96; ++i)
    {
        float p[3] = {};
        char name[48] = "?";
        ReadFloat3(chars[i] + kCharacterPosOffset, p);
        ReadName(chars[i], name, sizeof(name));
        used += snprintf(buf + used, cap - used, "%08X %-24s %9.3f %9.3f %9.3f%s\n",
                         (unsigned)chars[i], name, p[0], p[1], p[2],
                         i == playerIdx ? "  (player)" : "");
    }
    return n;
}

} // namespace aimp
