#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <string>

// Where a frame's time goes, for the "frames:" line of aimp.log and a "slow frame" line.
//
// One thread is measured: the one that presents, which also runs the engine's world and the mod's session tick. Its time always belongs to exactly one part
// (a scope inside another takes its time away from the outer one), so the parts add up to the frame. What nobody claims is "game": the engine's own code,
// the mod's small hooks inside it, and any waiting the engine does by itself. Work on the engine's worker threads is not seen.
// Cost: two QueryPerformanceCounter calls a scope; scopes sit around a few dozen calls a frame, never around one that runs per bone or per draw in a player build.
namespace aimp::frame_cost {
enum class Part : uint8_t {
    Game,       // everything not named below
    Picture,    // inside the real Present: waiting for the graphics card or for vsync
    Copy,       // the partner's body: its engine update inside the ownership window
    Players,    // the player channel's tick
    Npcs,       // NPC channel, Alien, senses, voices
    NpcHooks,   // per character and frame: scheduler and AI hooks, the pose of the animation batch
    NpcDraw,    // the check of drawn replicas ([debug] npc_draw_checks; off in a player build)
    Doors,
    World,      // pickups, tools, hiding, story, lifts, scenes, beats, films, objectives
    Network,    // the transport's poll and the handling of what arrived
    Log,        // lines of aimp.log
    Status,     // the developer's status files and the 10 Hz poll beside them
    Overlay,    // the mod's own drawing
    Ledger,     // the watch over the game's allocations (game/catalog_lifetime_ledger.h), inside the engine's own PoolFree
    Other,      // the rest of the mod's tick
    Cap,        // twin testbed: sleeping for its frame cap
    Count
};
constexpr unsigned kParts = unsigned(Part::Count);
inline const char* Name(unsigned part) {
    static const char* const names[kParts] = {"game", "picture", "copy", "players", "npcs", "npcHooks", "npcDraw", "doors", "world", "network", "log", "status", "overlay", "ledger", "other", "cap"};
    return part < kParts ? names[part] : "?";
}
inline const char* Words(unsigned part) {
    static const char* const words[kParts] = {"the game itself", "waiting for the picture", "the partner's body", "players", "NPC sync", "NPC hooks", "NPC draw check", "doors",
        "world sync", "network", "log", "status files", "overlay", "allocation ledger", "other", "frame cap"};
    return part < kParts ? words[part] : "?";
}
inline bool Ours(unsigned part) { return part != unsigned(Part::Game) && part != unsigned(Part::Picture) && part != unsigned(Part::Cap); }

struct Times {
    int64_t part[kParts]{};
    int64_t Sum() const { int64_t s = 0; for (auto v : part) s += v; return s; }
    int64_t Mod() const { int64_t s = 0; for (unsigned i = 0; i < kParts; ++i) if (Ours(i)) s += part[i]; return s; }
    unsigned Biggest() const { unsigned b = 0; for (unsigned i = 1; i < kParts; ++i) if (part[i] > part[b]) b = i; return b; }
    // The biggest of the mod's own.
    unsigned BiggestOurs() const { unsigned b = unsigned(Part::Other); for (unsigned i = 0; i < kParts; ++i) if (Ours(i) && part[i] > part[b]) b = i; return b; }
    void Add(const Times& o) { for (unsigned i = 0; i < kParts; ++i) part[i] += o.part[i]; }
};

// Pure bookkeeping, times passed in (test_frame_cost).
struct Ledger {
    Part current = Part::Game;
    bool running = false;
    int64_t last = 0;
    Times frame, window, total;
    uint32_t windowFrames = 0;
    uint64_t frames = 0;

    void Charge(int64_t now) { if (now > last) { frame.part[unsigned(current)] += now - last; last = now; } }
    Part Enter(Part part, int64_t now) { const Part before = current; Charge(now); current = part; return before; }
    void Leave(Part before, int64_t now) { Charge(now); current = before; }
    // Time of the running part that belongs to another one: for calls too many and too short for a scope, timed now and then and counted for all.
    void Shift(Part to, int64_t ticks) { frame.part[unsigned(current)] -= ticks; frame.part[unsigned(to)] += ticks; }
    // A frame ends and the next begins. False for the first call, which only starts the clock.
    bool Frame(int64_t now, Times& finished) {
        if (!running) { running = true; last = now; frame = {}; return false; }
        Charge(now); finished = frame; frame = {};
        window.Add(finished); total.Add(finished); ++windowFrames; ++frames;
        return true;
    }
    Times TakeWindow(uint32_t& count) { const Times w = window; count = windowFrames; window = {}; windowFrames = 0; return w; }
};

inline Ledger& Clock() { static Ledger ledger; return ledger; }        // the measured thread only
inline std::atomic<uint32_t> g_thread{0};
inline bool Measured() { const auto t = g_thread.load(std::memory_order_relaxed); return t && t == GetCurrentThreadId(); }
inline int64_t Now() { LARGE_INTEGER v; QueryPerformanceCounter(&v); return v.QuadPart; }
inline double Ms(int64_t ticks) {
    static const double unit = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f.QuadPart ? 1000.0 / double(f.QuadPart) : 0.0; }();
    return double(ticks) * unit;
}

class Scope {
public:
    explicit Scope(Part part) : on_(Measured()) { if (on_) before_ = Clock().Enter(part, Now()); }
    ~Scope() { if (on_) Clock().Leave(before_, Now()); }
    // The same scope goes on as another part.
    void To(Part part) { if (on_) Clock().Enter(part, Now()); }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
private:
    bool on_;
    Part before_ = Part::Game;
};

// Start of the Present hook. True when a whole frame was measured.
inline bool FrameEnds(Times& finished) {
    const uint32_t self = GetCurrentThreadId();
    if (g_thread.load(std::memory_order_relaxed) != self) { Clock() = Ledger{}; g_thread.store(self, std::memory_order_relaxed); }
    return Clock().Frame(Now(), finished);
}

constexpr double kSlowFrameMs = 50;
constexpr uint32_t kSlowEveryMs = 1000;
// At most one line a second; the ones between are counted in the next.
struct SlowGate {
    uint32_t saidAt = 0, skipped = 0; bool said = false;
    bool Take(double ms, uint32_t now, uint32_t& before) {
        if (ms <= kSlowFrameMs) return false;
        if (said && now - saidAt < kSlowEveryMs) { ++skipped; return false; }
        said = true; saidAt = now; before = skipped; skipped = 0; return true;
    }
};

// "the game itself 9.1, waiting for the picture 0.4, the mod 1.9 (NPC hooks 0.8, players 0.4, ...)": ms, divided by `frames`.
inline std::string Text(const Times& t, uint32_t frames) {
    if (!frames) return "no frames";
    char text[420]; int n = _snprintf_s(text, sizeof(text), _TRUNCATE, "%s %.1f, %s %.1f, the mod %.2f (", Words(0), Ms(t.part[0]) / frames, Words(1), Ms(t.part[1]) / frames, Ms(t.Mod()) / frames);
    bool used[kParts]{}, any = false;
    for (unsigned round = 0; round < 6 && n > 0; ++round) {
        unsigned best = kParts;
        for (unsigned i = 0; i < kParts; ++i) if (Ours(i) && !used[i] && t.part[i] > 0 && (best == kParts || t.part[i] > t.part[best])) best = i;
        if (best == kParts || Ms(t.part[best]) / frames < 0.005) break;
        used[best] = true;
        const int m = _snprintf_s(text + n, sizeof(text) - n, _TRUNCATE, "%s%s %.2f", any ? ", " : "", Words(best), Ms(t.part[best]) / frames);
        if (m < 0) break; n += m; any = true;
    }
    return std::string(text) + ")";
}
// status.json "frameCost": totals since the start, so that two readings give any stretch.
inline std::string Json() {
    if (!Measured()) return "null";
    const auto& c = Clock(); char b[64]; _snprintf_s(b, sizeof(b), _TRUNCATE, "{\"frames\":%llu,\"totalMs\":{", static_cast<unsigned long long>(c.frames));
    std::string s = b;
    for (unsigned i = 0; i < kParts; ++i) { _snprintf_s(b, sizeof(b), _TRUNCATE, "%s\"%s\":%.3f", i ? "," : "", Name(i), Ms(c.total.part[i])); s += b; }
    return s + "}}";
}
}
