#include "game/device_screens.h"
#include "game/beat_relay.h"
#include "game/entity_path.h"
#include "game/full_player_copy.h"
#include "game/gfx_value.h"
#include "game/npc_position_native.h"
#include "game/spectate_gate.h"
#include "game/trigger_policy.h"
#include "net/device_screen_wire.h"
#include "net/transport.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <vector>

namespace aimp { namespace {
namespace ds = device_screens;
constexpr uint32_t kUi = 0x134A78C, kHud = 0x12F0DE8, kUse = 0x27084, kUpdate = 0x44AA30, kHackUpdate = 0x44B330, kTerminalUpdate = 0x44D630, kReactionUpdate = 0x44C960, kRewireUpdate = 0x44CD50, kCallOut = 0x43A0A0, kRewireHum = 0x41BCA0,
    kInvoke = 0xAE6BA0, kCreate = 0x8EFB70, kLoad = 0x40FE60, kUnload = 0x41F8F0, kEnter = 0x3764F0, kOwner = 0x8E5B30, kSection = 0x134EF48, kManager = 0x134EF40;
constexpr uint32_t kActive = 0xC, kLoaded = 0x28, kLeaving = 0x29, kMovieAt = 8, kRoot = 0x68, kNameAt = 0x34, kOn = 0x24, kOff = 0x28;       // the last two: its table
constexpr uint32_t kShown = 0x0FF02876, kTrigger = 0xD9D0CA29, kEntered = 0xA3583F63, kIdle = 0x049D285E;      // VDU_20_25cm_Terminal: SetString_1, SetString_2, their output and pin
constexpr float kNearM = 14.f, kNearerM = 12.f;
constexpr uint32_t kOwnHoldMs = 6000, kCheckMs = 500, kFindMs = 500, kGiveUpFaults = 3, kWallUnit = 1, kKeypadDisplay = 3, kKeypadKeys = 4, kTerminal = 5, kRewire = 6, kMapSlowMs = 8000;
static_assert(ds::kMovies[kRewire].once && ds::kMovies[kRewire].use == 3 && ds::kMovies[kTerminal].use == 6 && ds::kMovies[kKeypadDisplay].use == ds::kKeypad && ds::kMovies[kKeypadKeys].use == ds::kKeypad);

uintptr_t image = 0;
std::atomic<bool> installed{false}, armed{false}, busy{false};       // busy: somebody is at a device, or something is still to be given back
std::atomic<uint32_t> screens[ds::kMovieCount]{};
std::atomic<uint32_t> mirrored{0};           // bit: movie
std::atomic<uint32_t> forMirror{0};          // the screen of a movie that is good for one use a load, while it is there only for the mirror
std::atomic<bool> partnersTerminal{false};   // the terminal movie is here because of the mirror: from before it is asked for until it runs no more
std::atomic<uint32_t> aimsKept{0};           // steps of this player at which the game asked for it: a raised tracker or weapon would have gone down
SRWLOCK lock = SRWLOCK_INIT;                 // taken after the UI's own section, never before it
struct Lock { Lock() { AcquireSRWLockExclusive(&lock); } ~Lock() { ReleaseSRWLockExclusive(&lock); } };
struct UiSection {
    CRITICAL_SECTION* s;
    explicit UiSection(uintptr_t ui) : s(reinterpret_cast<CRITICAL_SECTION*>(ui + 4)) { EnterCriticalSection(s); }
    ~UiSection() { LeaveCriticalSection(s); }
};
thread_local bool ours = false;              // this module's own load, unload or pin
thread_local bool inMovie = false;           // the lock is held and a movie is worked on: what it calls back into the game comes here again
bool Copy(uintptr_t at, void* out, size_t n) {
    if (at < 0x10000) return false;
    __try { std::memcpy(out, reinterpret_cast<const void*>(at), n); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Read(uintptr_t at, uint32_t* out) { return Copy(at, out, 4); }
uint32_t Word(uintptr_t at) { uint32_t v = 0; return Read(at, &v) ? v : 0; }
uint8_t Byte(uintptr_t at) { uint8_t v = 0; return Copy(at, &v, 1) ? v : uint8_t(0); }

using UpdateFn = void(__fastcall*)(void*, void*, float);
using NameFn = void(__fastcall*)(void*, void*, const char*);
using EnterFn = void(__fastcall*)(void*, void*, uint32_t);
using CallOutFn = void(__fastcall*)(void*, void*, uint32_t, const char*, const void*, uint32_t);
UpdateFn originalUpdate = nullptr, originalHack = nullptr, originalTerminal = nullptr, originalReaction = nullptr, originalRewire = nullptr;
CallOutFn originalCallOut = nullptr;
using InvokeFn = bool(__fastcall*)(void*, void*, uint32_t, void*, const char*, const gfx::Value*, uint32_t, bool);
InvokeFn originalInvoke = nullptr;
NameFn originalLoad = nullptr;
EnterFn originalEnter = nullptr;

// All below: lock held.
uint64_t peers[4]{};
unsigned peerCount = 0;
bool live = false, isNear = false;
uint32_t faults = 0;
using Bytes = std::vector<uint8_t>;
std::vector<Bytes> outbox;
struct Own {
    uint8_t kind = 0;
    uint32_t use = 0, glass = 0, at = 0, sampledAt[ds::kMovieCount]{}, samples = 0, leftAt = 0;
    bool all[ds::kMovieCount]{}, unsure[ds::kMovieCount]{};
    uint8_t turned[ds::kMovieCount]{};        // samples that still read the marked-up text too
    ds::Values told[ds::kMovieCount];
} own;
uint32_t useSerial = 0;
struct Partner {
    uint8_t kind = 0;
    uint32_t use = 0, ended = 0, glass = 0, at = 0;
    ds::Values values[ds::kMovieCount];
    uint8_t dirty[ds::kMovieCount][ds::kNodesMost]{};
    unsigned open[ds::kMovieCount]{};
    bool any[ds::kMovieCount]{}, fresh[ds::kMovieCount]{};
} partner;
struct Mirror {
    bool on = false, lit = false, asked = false;
    uint32_t askedAt = 0, againAt = 0, checkedAt = 0, triedAt = 0, applied = 0;
    ds::Values before;
} mirror[ds::kMovieCount];
ds::OnceMovie rewireMovie;
// The Rewire map: what the game asked of this machine's own one (`ops`: all that counts, `news`: not told yet), what the partner's was asked, and how far the mirrored one is.
struct OwnMap { uint32_t movie = 0; bool there = false; ds::MapOps ops, news; } ownMap;
struct PartnerMap { ds::MapOps ops, news; bool reload = false; } partnerMap;
struct MirrorMap { bool asked = false, there = false, slow = false; uint32_t askedAt = 0, base = 0; } mirrorMap;
std::atomic<bool> usedMap{false};            // this machine's own player got a movie that had the partner's map in it: until its own is there no call but the one for it does anything, as in the game
ds::HeldCalls held[ds::kMovieCount];         // keypads: what this machine's own script asked of a movie while it showed the partner's
bool KeypadOn() { return Config::Get().remoteKeypadScreen; }
bool MapOn() { return Config::Get().remoteRewireMap; }
uint8_t holdUse = 0;                         // the own player is about to use a device of this kind
uint32_t holdUntil = 0, glassOn = 0, glassTriedAt = 0;
ds::Values shownNow[ds::kMovieCount], ownNow[ds::kMovieCount];       // what the mirrored movie, and what the own one, really shows
struct Stats {
    uint32_t uses = 0, sent = 0, bytes = 0, heard = 0, rejected = 0, sendFailed = 0, begun = 0, ended = 0, sets = 0, healed = 0, missing = 0, yielded = 0, loads = 0, unloads = 0, handed = 0, glass = 0, steps = 0, worstUs = 0, heldCalls = 0, replayed = 0, mapTold = 0, mapHeard = 0, mapLoads = 0, mapCleared = 0, mapLeft = 0, mapMs = 0;
    uint64_t us = 0;
    const char *last = "idle", *glassSaid = "";
} stats;

// Twins only: when a state was told and when it was shown (one clock for both games of this PC), to measure the way between: by movie, the Rewire map last.
struct Marks {
    struct { uint32_t what, at; } last[16]{}; uint32_t count = 0;
    void Add(uint32_t what) {
        if (!twin::Active() || (count && last[(count - 1) % 16].what == what)) return;
        LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); last[count++ % 16] = {what, uint32_t(t.QuadPart / (f.QuadPart / 1000))}; }
} toldAt[ds::kMovieCount + 1], shownAt[ds::kMovieCount + 1];
uint32_t Mix(uint32_t h, const void* p, size_t n) { for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<const uint8_t*>(p)[i]) * 16777619u; return h; }
uint32_t Digest(const ds::Movie& m, const ds::Values& v) {
    uint32_t h = 2166136261u;
    for (unsigned n = 0; n < m.count; ++n) { const auto& r = v.rows[n]; h = Mix(h, &r.known, 1); if (r.known & ds::Frame) h = Mix(h, &r.frame, 2); if (r.known & ds::Visible) h = Mix(h, &r.visible, 1); if (r.known & (ds::Text | ds::Html)) h = Mix(h, r.text.data(), r.text.size()); }
    return h; }
uint32_t Digest(const std::vector<ds::MapOp>& ops) { uint32_t h = 2166136261u; for (const auto& o : ops) { h = Mix(h, &o.fn, 1); h = Mix(h, o.n, 8); h = Mix(h, &o.kind, 2); h = Mix(h, o.a.data(), o.a.size()); h = Mix(h, o.b.data(), o.b.size()); } return h; }
// Twins only: what this module adds to a frame while nobody is at a device, in ticks of the performance counter.
std::atomic<uint64_t> idleTicks{0};
std::atomic<uint32_t> idleFrames{0}, callsCut{0};
struct Idle {
    LARGE_INTEGER t0{}; bool on;
    Idle() : on(twin::Active() && !busy.load(std::memory_order_relaxed)) { if (on) QueryPerformanceCounter(&t0); }
    ~Idle() { if (!on) return; LARGE_INTEGER t1; QueryPerformanceCounter(&t1); idleTicks.fetch_add(uint64_t(t1.QuadPart - t0.QuadPart), std::memory_order_relaxed); }
};
uint32_t OwnUse() { const auto hud = Word(image + kHud); return hud ? Word(hud + kUse) : 0; }
bool Due(uint32_t at, uint32_t ms, uint32_t now) { return !at || now - at >= ms; }
bool Holds(uint32_t use, uint32_t now) { return holdUse && int32_t(holdUntil - now) > 0 && ds::SameGlass(holdUse, uint8_t(use)); }
int IndexOf(const void* self) {
    const auto s = uint32_t(reinterpret_cast<uintptr_t>(self));
    for (unsigned i = 0; s && i < ds::kMovieCount; ++i) if (screens[i].load(std::memory_order_relaxed) == s) return int(i);
    return -1;
}
uint8_t FirstMovie(uint8_t use) { for (uint8_t i = 0; i < ds::kMovieCount; ++i) if (ds::kMovies[i].use == use) return i; return 0; }
bool Ready(uint32_t s) { return s && Byte(s + kLoaded) && !Byte(s + kLeaving) && Word(s + kMovieAt) && Word(s + kRoot) && Word(Word(s + kRoot)); }
void Vcall(uint32_t s, uint32_t slot) { reinterpret_cast<void(__thiscall*)(uint32_t)>(Word(Word(s) + slot))(s); }

// ---- The movie's elements. No destructors on the way: a fault ends in Guarded.
struct Walk { gfx::Value at[ds::kNodesMost], x; };
void Prepare(uint32_t s) {                   // as every call of the game into a movie begins (4081E0)
    const auto movie = uintptr_t(Word(s + kMovieAt)), table = *reinterpret_cast<uintptr_t*>(movie);
    (*reinterpret_cast<void(__thiscall**)(uintptr_t, uint32_t)>(table + 0x6C))(movie, GetCurrentThreadId());
    const auto owner = (*reinterpret_cast<uintptr_t(__thiscall**)(uintptr_t)>(table + 0xC0))(movie);
    reinterpret_cast<void(__thiscall*)(uintptr_t)>(image + kOwner)(owner);
}
const gfx::Value& Element(const ds::Movie& m, const gfx::Value& root, Walk& w, unsigned n) {
    if (!n) return root;
    const auto& node = m.nodes[n];
    const auto& up = node.parent ? w.at[node.parent] : root;
    if (!gfx::Object(up)) return w.at[n];
    if (!gfx::Get(up, node.name, w.at[n]) || !gfx::Object(w.at[n])) { const auto name = gfx::Text(node.name); gfx::Call(up, "getChildByName", &name, 1, w.at[n]); }
    return w.at[n];
}
void DropAll(const ds::Movie& m, Walk& w) { gfx::Drop(w.x); for (unsigned n = m.count; n-- > 1;) gfx::Drop(w.at[n]); }
const char* const kNames[] = {"currentFrame", "text", "htmlText", "rotation", "visible", "y", "width"};
struct Job {
    uint32_t screen = 0;
    const ds::Movie* movie = nullptr;
    Walk walk;
    ds::Values* values = nullptr;
    uint8_t* dirty = nullptr;
    bool marked = true, framesSet = false, idle = false;
    uint32_t sets = 0, missing = 0;
    const std::vector<ds::MapOp>* ops = nullptr;          // the Rewire map
    bool there = false;
    uint32_t left = 0, base = 0;             // children of the map that are not ours
};
void ReadMovie(Job& j) {
    const auto& root = *reinterpret_cast<const gfx::Value*>(uintptr_t(Word(j.screen + kRoot)));
    auto& w = j.walk;
    for (unsigned n = 0; n < j.movie->count; ++n) {
        auto& r = j.values->rows[n]; r.known = 0;
        const auto& e = Element(*j.movie, root, w, n); if (!gfx::Object(e)) continue;
        for (unsigned bit = 0; bit < 7; ++bit) {
            const auto prop = uint8_t(1u << bit);
            if (!(j.movie->nodes[n].props & prop) || (prop == ds::Html && !j.marked) || !gfx::Get(e, kNames[bit], w.x)) continue;
            double v = 0;
            if (ds::HasText(prop)) { const auto* t = gfx::String(w.x); if (!t) continue; r.text.assign(t, strnlen(t, ds::kTextMost)); }
            else if (prop == ds::Visible) { if ((w.x.type & gfx::kKind) != gfx::kBool) continue; r.visible = (w.x.v.word & 0xFF) != 0; }
            else if (!gfx::Numeric(w.x, v) || !(v > -32000 && v < 32000)) continue;
            else if (prop == ds::Frame) { r.frame = ds::Settled(*j.movie, uint8_t(n), uint16_t(v), r.frame, r.raw); r.raw = uint16_t(v); }
            else ds::Number(r, prop) = int16_t(std::lround(v));
            r.known |= prop;
        }
    }
    DropAll(*j.movie, w);
}
void WriteMovie(Job& j) {
    const auto& m = *j.movie;
    const auto& root = *reinterpret_cast<const gfx::Value*>(uintptr_t(Word(j.screen + kRoot)));
    auto& w = j.walk;
    bool again[ds::kNodesMost]{};
    for (unsigned n = 0; n < m.count; ++n) {
        const auto& r = j.values->rows[n];
        if (n && again[m.nodes[n].parent]) { again[n] = true; j.dirty[n] |= r.known; }        // its clip shows another frame: it may be a new one
        const auto& e = Element(m, root, w, n);
        auto& dirty = j.dirty[n]; dirty &= r.known; if (!dirty) continue;
        if (!gfx::Object(e)) { ++j.missing; continue; }
        for (unsigned bit = 0; bit < 7; ++bit) {
            const auto prop = uint8_t(1u << bit); if (!(dirty & prop)) continue;
            if (prop == ds::Frame) {
                const auto frame = gfx::Number(ds::FrameToShow(m, uint8_t(n), r.frame));
                gfx::Call(e, ds::Plays(m, uint8_t(n), r.frame) ? "gotoAndPlay" : "gotoAndStop", &frame, 1, w.x); again[n] = j.framesSet = true;
            } else {
                const auto x = ds::HasText(prop) ? gfx::Text(r.text.c_str()) : prop == ds::Visible ? gfx::Flag(r.visible) : gfx::Number(ds::Number(r, prop));
                gfx::Set(e, kNames[bit], x);
            }
            dirty &= uint8_t(~prop); ++j.sets;
        }
    }
    if (j.idle) gfx::Call(root, "GoToIdleState", nullptr, 0, w.x);
    DropAll(m, w);
}

// ---- The map on the right glass of a Rewire box: what the game asked of the partner's, done here. The lists the movie's own script keeps of rooms, systems and boxes are left alone,
// because nothing takes anything out of them again and the next to use the movie may be this machine's own player: the clips are made and set from here.
//   map_component_mc: a background, m_zoom_root > m_pan_root > the map (and the systems), the loader.
struct MapParts { gfx::Value *component, *zoom, *pan, *map; bool there = false; };
double NumberOf(const gfx::Value& o, const char* name, gfx::Value& x) { double v = 0; return gfx::Get(o, name, x) && gfx::Numeric(x, v) ? v : 0.0; }
void ChildAt(const gfx::Value& o, uint32_t k, gfx::Value& out) { const auto at = gfx::Number(k); gfx::Call(o, "getChildAt", &at, 1, out); }
MapParts FindMap(Job& j) {
    const auto& root = *reinterpret_cast<const gfx::Value*>(uintptr_t(Word(j.screen + kRoot))); auto& w = j.walk;
    MapParts p{&w.at[1], &w.at[2], &w.at[3], &w.at[4]};
    if (!gfx::Get(root, "map_component_mc", *p.component) || !gfx::Object(*p.component)) return p;
    const auto n = uint32_t(NumberOf(*p.component, "numChildren", w.x));
    for (uint32_t k = 0; k < n && k < 8; ++k) {
        ChildAt(*p.component, k, *p.zoom); if (!gfx::Object(*p.zoom) || NumberOf(*p.zoom, "numChildren", w.x) != 1) continue;
        ChildAt(*p.zoom, 0, *p.pan); if (!gfx::Object(*p.pan)) continue;
        if (NumberOf(*p.pan, "numChildren", w.x) >= 1) { ChildAt(*p.pan, 0, *p.map); p.there = gfx::Object(*p.map); }
        return p; }
    gfx::Drop(*p.pan); return p;
}
void DropMap(Job& j) { gfx::Drop(j.walk.x); for (unsigned n = 8; n >= 1; --n) gfx::Drop(j.walk.at[n]); }
void MapLoad(Job& j) {                       // the only one of its functions that is used as it is: it forgets the map before
    const auto& root = *reinterpret_cast<const gfx::Value*>(uintptr_t(Word(j.screen + kRoot)));
    const auto name = gfx::Text(j.ops->front().a.c_str()); gfx::Call(root, ds::kMapCalls[unsigned(ds::MapFn::Load)].name, &name, 1, j.walk.x); gfx::Drop(j.walk.x);
}
void MapThere(Job& j) { const auto p = FindMap(j); j.there = p.there; if (p.there) j.base = uint32_t(NumberOf(*p.map, "numChildren", j.walk.x)); DropMap(j); }
bool NewClip(uint32_t screen, const char* what, gfx::Value& out) {
    gfx::Drop(out); reinterpret_cast<void(__thiscall*)(uintptr_t, gfx::Value*, const char*, const gfx::Value*, uint32_t)>(image + kCreate)(Word(screen + kMovieAt), &out, what, nullptr, 0); return gfx::Object(out); }
void MapCalls(Job& j) {
    static const char* const kinds[] = {"MAIN_LIGHTING", "DOOR_SYSTEM", "VENT_ACCESS", "SECURITY_CAMERAS", "TANNOY", "ALARMS", "SPRINKLERS", "RELEASE_VALVE", "GAS_LEAK", "AIR_CONDITIONING", "UNSTABLE_SYSTEM"};
    const auto& root = *reinterpret_cast<const gfx::Value*>(uintptr_t(Word(j.screen + kRoot))); auto& w = j.walk; auto &x = w.x, &clip = w.at[5], &part = w.at[6];
    const auto p = FindMap(j); if (!p.there) { DropMap(j); return; }
    const auto dim = gfx::Number(0.2), full = gfx::Number(1), yes = gfx::Flag(true), idle = gfx::Text("idle"), blinks = gfx::Text("highlighted_flash");
    double originX = NumberOf(*p.map, "x", x), originY = NumberOf(*p.map, "y", x);
    if (gfx::Get(*p.map, "startmarker_mc", clip) && gfx::Object(clip)) { originX += NumberOf(clip, "x", x); originY += NumberOf(clip, "y", x); }
    bool icons = false;
    for (const auto& o : *j.ops) {
        ++j.sets;
        const auto room = [&] { const auto name = gfx::Text(o.a.c_str()); return gfx::Call(*p.map, "getChildByName", &name, 1, clip) && gfx::Object(clip); };
        const auto place = [&](const gfx::Value& on) {
            gfx::Set(clip, "x", gfx::Number(originX + o.n[0] * 960.0)); gfx::Set(clip, "y", gfx::Number(originY + o.n[1] * 540.0)); gfx::Call(on, "addChild", &clip, 1, x); icons = true; };
        const auto systems = [&](auto&& each) { const auto n = uint32_t(NumberOf(*p.pan, "numChildren", x)); for (uint32_t k = 1; k < n && k < 300; ++k) { ChildAt(*p.pan, k, clip); if (gfx::Object(clip)) each(int(k) - 1); } };
        switch (o.fn) {
        case ds::MapFn::Player: case ds::MapFn::Focus: { const gfx::Value at[2] = {gfx::Number(o.n[0]), gfx::Number(o.n[1])}; gfx::Call(root, ds::kMapCalls[unsigned(o.fn)].name, at, 2, x); break; }
        case ds::MapFn::Zoom: { const auto v = gfx::Number(o.n[0]); gfx::Call(root, ds::kMapCalls[unsigned(o.fn)].name, &v, 1, x); icons = true; break; }
        case ds::MapFn::Element:
            if (!room()) { ++j.left; break; }
            gfx::Set(clip, "alpha", dim); gfx::Set(clip, "visible", yes);
            if (gfx::Get(clip, "txt", part) && gfx::Object(part)) { gfx::Set(part, "visible", yes); gfx::Set(part, "text", gfx::Text(o.b.c_str())); }
            break;
        case ds::MapFn::RoomOn: {            // only a room that was named is on the map
            bool named = false; for (const auto& e : partnerMap.ops.ops) named |= e.fn == ds::MapFn::Element && e.a == o.a;
            if (named && room()) { gfx::Set(clip, "visible", yes); gfx::Set(clip, "alpha", full); } break; }
        case ds::MapFn::RoomOff: if (room()) { gfx::Set(clip, "alpha", dim); gfx::Set(clip, "visible", yes); } break;
        case ds::MapFn::System: {
            if (!NewClip(j.screen, "mc_system", clip)) { ++j.left; break; }
            gfx::Set(clip, "system_name", gfx::Text(o.a.c_str())); place(*p.pan);
            const auto kind = gfx::Text(kinds[o.kind >= 0 && o.kind < int(std::size(kinds)) ? o.kind : 0]);
            if (gfx::Get(clip, "symbol_child_mc", part) && gfx::Object(part)) gfx::Call(part, "gotoAndStop", &kind, 1, x);
            break; }
        case ds::MapFn::OwnPoint: if (NewClip(j.screen, "mc_access_point_active", clip)) place(*p.map); else ++j.left; break;
        case ds::MapFn::Point: if (NewClip(j.screen, "mc_access_point", clip)) place(*p.map); else ++j.left; break;
        case ds::MapFn::LitOn: systems([&](int k) { gfx::Call(clip, k == int(o.n[0]) ? "gotoAndPlay" : "gotoAndStop", k == int(o.n[0]) ? &blinks : &idle, 1, x); }); break;
        case ds::MapFn::LitOff: systems([&](int) { if (gfx::Get(clip, "system_name", x) && gfx::String(x) && o.b == gfx::String(x)) gfx::Call(clip, "gotoAndStop", &idle, 1, x); }); break;
        default: break;
        }
    }
    if (icons) {                             // icons keep their size when the map grows
        const double scale = NumberOf(*p.zoom, "scaleX", x); const auto v = gfx::Number(scale > 0.01 ? 1.0 / scale : 1.0);
        const auto size = [&](const gfx::Value& of, uint32_t from) { const auto n = uint32_t(NumberOf(of, "numChildren", x)); for (uint32_t k = from; k < n && k < 400; ++k) { ChildAt(of, k, clip); if (gfx::Object(clip)) { gfx::Set(clip, "scaleX", v); gfx::Set(clip, "scaleY", v); } } };
        size(*p.pan, 1); size(*p.map, j.base);
        // The movie measures these two by the width of the map as it is at that moment, icons and all; the game asks for them in every frame.
        for (const auto& o : partnerMap.ops.ops) if (o.fn == ds::MapFn::Player || o.fn == ds::MapFn::Focus) { const gfx::Value at[2] = {gfx::Number(o.n[0]), gfx::Number(o.n[1])}; gfx::Call(root, ds::kMapCalls[unsigned(o.fn)].name, at, 2, x); } }
    DropMap(j);
}
// As it came from the file: no map in it, neither moved nor scaled.
void MapClear(Job& j) {
    const auto p = FindMap(j); auto& x = j.walk.x; const auto first = gfx::Number(0), one = gfx::Number(1), third = gfx::Number(2);
    if (gfx::Object(*p.pan)) {
        for (unsigned k = 0; k < 400 && NumberOf(*p.pan, "numChildren", x) > 0; ++k) gfx::Call(*p.pan, "removeChildAt", &first, 1, x);
        j.left += uint32_t(NumberOf(*p.pan, "numChildren", x));
        gfx::Set(*p.pan, "x", first); gfx::Set(*p.pan, "y", first); gfx::Set(*p.zoom, "scaleX", one); gfx::Set(*p.zoom, "scaleY", one);
        for (unsigned k = 0; k < 8 && NumberOf(*p.component, "numChildren", x) > 2; ++k) gfx::Call(*p.component, "removeChildAt", &third, 1, x); }        // the loader
    DropMap(j);
}
// Twins only: what a Rewire map really shows, to compare both machines. A clip without a name of its own has another number on every machine; the chosen system blinks.
struct MapSeen { bool any = false; uint32_t children = 0, shown = 0, lit = 0, systems = 0, hash = 0, unnamed = 0; int chosen = -1, x = 0, y = 0, zoom = 0; char name[64]{}; } ownSeen, mirrorSeen;
MapSeen* seeInto = nullptr;
void MapSee(Job& j) {
    auto& w = j.walk; auto &x = w.x, &clip = w.at[5], &part = w.at[6]; auto& out = *seeInto; out = {}; out.hash = 2166136261u;
    const auto mix = [&](int k) { out.hash = (out.hash ^ uint32_t(k)) * 16777619u; }; const auto words = [&](const char* t) { for (; t && *t; ++t) mix(uint8_t(*t)); };
    const auto p = FindMap(j); if (!p.there) { DropMap(j); return; }
    out.any = true; out.zoom = int(std::lround(NumberOf(*p.zoom, "scaleX", x) * 1000)); mix(out.zoom); mix(int(std::lround(NumberOf(*p.pan, "x", x)))); mix(int(std::lround(NumberOf(*p.pan, "y", x))));
    const auto n = uint32_t(NumberOf(*p.pan, "numChildren", x));
    for (uint32_t k = 1; k < n && k < 300; ++k) {
        ChildAt(*p.pan, k, clip); if (!gfx::Object(clip)) continue;
        words(gfx::Get(clip, "system_name", x) ? gfx::String(x) : nullptr); mix(int(std::lround(NumberOf(clip, "x", x)))); mix(int(std::lround(NumberOf(clip, "y", x)))); mix(int(std::lround(NumberOf(clip, "scaleX", x) * 100)));
        if (gfx::Get(clip, "symbol_child_mc", part) && gfx::Object(part)) mix(int(NumberOf(part, "currentFrame", x)));
        if (NumberOf(clip, "currentFrame", x) > 1) out.chosen = int(k) - 1;
        ++out.systems; }
    out.children = uint32_t(NumberOf(*p.map, "numChildren", x));
    for (uint32_t k = 0; k < out.children && k < 300; ++k) {
        ChildAt(*p.map, k, clip); if (!gfx::Object(clip)) continue;
        const char* name = gfx::Get(clip, "name", x) ? gfx::String(x) : nullptr;
        if (!name || !std::strncmp(name, "instance", 8)) { ++out.unnamed; out.x += int(std::lround(NumberOf(clip, "x", x))); out.y += int(std::lround(NumberOf(clip, "y", x))); continue; }
        words(name); const bool shown = gfx::Get(clip, "visible", x) && (x.v.word & 0xFF); const int alpha = int(std::lround(NumberOf(clip, "alpha", x) * 10));
        out.shown += shown; out.lit += shown && alpha > 5; mix(shown); mix(alpha);
        if (shown && gfx::Get(clip, "txt", part) && gfx::Object(part) && gfx::Get(part, "text", x)) words(gfx::String(x)); }
    DropMap(j);
}
bool Guarded(void (*work)(Job&), Job& j) { __try { Prepare(j.screen); work(j); return true; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; } }
bool Run(void (*work)(Job&), Job& j) {
    inMovie = true; const bool ok = Guarded(work, j); inMovie = false; if (ok) return true;
    if (++faults == kGiveUpFaults) armed = false;
    AIMP_WARN("device screens: %s could not be %s (%u)%s", j.movie->name, work == &ReadMovie ? "read" : "set", faults, faults < kGiveUpFaults ? "" : "; left alone from now on");
    stats.last = "fault"; return false;
}
thread_local Job job;                        // 3 KB of values: not on the game's stack
Job& Fresh(unsigned i, uint32_t s, ds::Values* values) { job = Job{}; job.screen = s; job.movie = &ds::kMovies[i]; job.values = values; return job; }

// ---- This player's own device.
void Queue(const ds::Header& h) { Bytes o(ds::kHeader); ds::PutHeader(h, o.data()); outbox.push_back(std::move(o)); }
void End() {
    if (!own.kind) return;
    ds::Header h; h.kind = ds::Kind::End; h.use = own.use; h.movie = FirstMovie(own.kind);
    if (peerCount) Queue(h);
    AIMP_INFO("device screens: the own use %u (%u) is over, %u samples", own.use, own.kind, own.samples);
    if (own.kind == ds::kMovies[kRewire].use) { ownMap = {}; usedMap = false; }        // its movie goes now
    own.kind = 0;
}
void Follow(uint32_t now) {
    const auto use = OwnUse(); const uint8_t kind = ds::Followed(use) && (use != ds::kKeypad || KeypadOn()) && !spectate_gate::downed.load(std::memory_order_relaxed) ? uint8_t(use) : uint8_t(0);
    if (kind == own.kind) { own.leftAt = 0; return; }
    if (own.kind == ds::kKeypad && !kind && !spectate_gate::downed.load(std::memory_order_relaxed)) {        // its display still says whether the code was right
        if (!own.leftAt) own.leftAt = now | 1;
        if (now - own.leftAt < ds::kKeypadAfterMs) return; }
    own.leftAt = 0;
    End(); if (!kind) return;
    if (!useSerial) useSerial = now;          // not from 1: a friend whose game came back is not taken for the one before
    if (!++useSerial) ++useSerial;
    own.kind = kind; own.use = useSerial; own.at = now | 1; own.samples = 0; ++stats.uses; busy = true;
    for (unsigned i = 0; i < ds::kMovieCount; ++i) { own.all[i] = true; own.unsure[i] = false; own.turned[i] = 0; own.sampledAt[i] = 0; own.told[i].Clear(); ownNow[i].Clear(); }
    AIMP_INFO("device screens: the own player is at a device (%u), use %u", kind, own.use);
}
// The own map: everything to one who has just come, else what is new.
void TellMap(bool all) {
    if (!MapOn() || !peerCount || !ownMap.ops.HasMap()) return;
    const auto& ops = all ? ownMap.ops.ops : ownMap.news.ops; if (ops.empty()) return;
    ds::Header h; h.movie = uint8_t(kRewire); h.use = own.use; stats.mapTold += uint32_t(ops.size());
    ds::EncodeMap(h, ops, [](const uint8_t* bytes, unsigned size) { if (outbox.size() < 256) outbox.emplace_back(bytes, bytes + size); });
    ownMap.news.ops.clear(); toldAt[ds::kMovieCount].Add(Digest(ownMap.ops.ops));
}
void SeeMap(uint32_t s, MapSeen& out, const ds::MapOps& ops) {
    if (!twin::Active()) return;
    seeInto = &out; Run(&MapSee, Fresh(kRewire, s, nullptr)); seeInto = nullptr;
    if (ops.HasMap()) strncpy_s(out.name, ops.ops.front().a.c_str(), _TRUNCATE);
}
void Sample(unsigned i, uint32_t s, uint32_t now) {
    if (ds::kMovies[i].use != own.kind || !Byte(s + kActive) || !Due(own.sampledAt[i], own.unsure[i] ? ds::kUnsureMs : ds::kSampleMs, now)) return;
    own.sampledAt[i] = now | 1; ++own.samples;
    bool marked = own.all[i] || own.samples % 5 == 0 || own.turned[i];
    { auto& j = Fresh(i, s, &ownNow[i]); j.marked = marked; if (!Run(&ReadMovie, j)) return; }
    own.unsure[i] = ds::Unsure(ds::kMovies[i], ownNow[i]);
    if (own.turned[i]) --own.turned[i];
    if (peerCount && ds::Turned(ds::kMovies[i], own.told[i], ownNow[i])) {
        own.turned[i] = 2;                    // a script may fill the page in a frame later
        if (!marked) { auto& j = Fresh(i, s, &ownNow[i]); j.marked = true; if (!Run(&ReadMovie, j)) return; }
    }
    if (i == kRewire) { TellMap(own.all[i]); if (own.samples % 8 == 0) SeeMap(s, ownSeen, ownMap.ops); }
    if (!peerCount) return;
    ds::Header h; h.movie = uint8_t(i); h.use = own.use; h.glass = own.kind == 6 ? own.glass : 0;
    ds::EncodeChanges(h, own.told[i], ownNow[i], own.all[i], [](const uint8_t* bytes, unsigned size) { if (outbox.size() < 256) outbox.emplace_back(bytes, bytes + size); });
    if (twin::Active()) toldAt[i].Add(Digest(ds::kMovies[i], own.told[i]));
    own.all[i] = false;
}

// ---- The partner's.
bool Wanted(unsigned i, uint32_t now) {
    return live && faults < kGiveUpFaults && isNear && ds::Followed(partner.kind) && (partner.kind != ds::kKeypad || KeypadOn()) && ds::kMovies[i].use == partner.kind && partner.any[i] && (partner.kind != 6 || partner.glass) &&
        !ds::SameGlass(OwnUse(), partner.kind) && !Holds(partner.kind, now);
}
// The movie as it was before: the next one to use it is this machine's own player, or it goes.
void GiveBack(unsigned i, uint32_t s, const char* why) {
    auto& m = mirror[i]; if (!m.on) return;
    m.on = false; mirrored.fetch_and(~(1u << i));
    if (i == kRewire) {
        if (mirrorMap.asked && Ready(s)) { auto& j = Fresh(i, s, nullptr); Run(&MapClear, j); ++stats.mapCleared; stats.mapLeft += j.left; }
        mirrorMap = {}; mirrorSeen = {}; }
    if (Ready(s)) {
        m.before.rows[0].frame = ds::Rest(ds::kMovies[i], m.before.rows[0].frame);
        uint8_t dirty[ds::kNodesMost]; for (unsigned n = 0; n < ds::kNodesMost; ++n) dirty[n] = m.before.rows[n].known;
        auto& j = Fresh(i, s, &m.before); j.dirty = dirty; j.idle = i == kWallUnit; Run(&WriteMovie, j);
        if (m.lit) Vcall(s, kOff);
    } else held[i].calls.clear();
    m.lit = false; shownNow[i].Clear(); ++stats.ended; stats.last = why;
    AIMP_INFO("device screens: %s is this machine's own again (%s), %u elements were set", ds::kMovies[i].name, why, m.applied);
}
// The partner's map: its movie is asked for first and takes a moment; then all that was asked of theirs, then what comes.
void ShowMap(uint32_t s, uint32_t now) {
    if (!MapOn() || !partnerMap.ops.HasMap()) return;
    auto& m = mirrorMap;
    if (!m.asked || partnerMap.reload) {
        if (m.asked) { auto& j = Fresh(kRewire, s, nullptr); if (!Run(&MapClear, j)) return; }
        partnerMap.reload = false; const std::vector<ds::MapOp> load{partnerMap.ops.ops.front()};
        m = {}; m.asked = true; m.askedAt = now; ++stats.mapLoads; auto& j = Fresh(kRewire, s, nullptr); j.ops = &load; if (!Run(&MapLoad, j)) return;
    }
    if (!m.there) {
        auto& j = Fresh(kRewire, s, nullptr); if (!Run(&MapThere, j)) return;
        if (!j.there) { if (!m.slow && now - m.askedAt > kMapSlowMs) { m.slow = true; AIMP_WARN("device screens: the map %s is not there after %u ms", partnerMap.ops.ops.front().a.c_str(), now - m.askedAt); } return; }
        m.there = true; m.base = j.base; stats.mapMs = now - m.askedAt; partnerMap.news.ops.assign(partnerMap.ops.ops.begin() + 1, partnerMap.ops.ops.end());
        AIMP_INFO("device screens: the partner's map %s is shown after %u ms, %zu calls", partnerMap.ops.ops.front().a.c_str(), stats.mapMs, partnerMap.news.ops.size());
    }
    if (!partnerMap.news.ops.empty()) { auto& j = Fresh(kRewire, s, nullptr); j.ops = &partnerMap.news.ops; j.base = m.base; const bool ok = Run(&MapCalls, j); stats.mapLeft += j.left; partnerMap.news.ops.clear(); if (!ok) return; shownAt[ds::kMovieCount].Add(Digest(partnerMap.ops.ops)); }
    static uint32_t seenAt = 0; if (Due(seenAt, 500, now)) { seenAt = now | 1; SeeMap(s, mirrorSeen, partnerMap.ops); }
}
void Show(unsigned i, uint32_t s, uint32_t now) {
    auto& m = mirror[i]; const auto& movie = ds::kMovies[i];
    if (!m.on) {
        m.before.Clear(); auto& j = Fresh(i, s, &m.before); if (!Run(&ReadMovie, j)) return;
        m.on = true; m.applied = m.againAt = m.checkedAt = m.triedAt = 0; partner.fresh[i] = true; mirrored.fetch_or(1u << i); ++stats.begun; stats.last = "shown";
        if (!Byte(s + kActive)) { Vcall(s, kOn); m.lit = true; }
        held[i].calls.clear();
        for (unsigned n = 0; n < ds::kNodesMost; ++n) partner.dirty[i][n] = partner.values[i].rows[n].known;
        AIMP_INFO("device screens: %s shows what the partner sees (use %u)", movie.name, partner.use);
    }
    if (m.againAt && int32_t(now - m.againAt) >= 0) m.againAt = m.checkedAt = 0;
    if (Due(m.checkedAt, kCheckMs, now)) {   // what the movie's own scripts changed after a frame was set
        m.checkedAt = now | 1;
        auto& j = Fresh(i, s, &shownNow[i]); if (!Run(&ReadMovie, j)) return;
        for (unsigned n = 0; n < movie.count; ++n) {
            auto want = partner.values[i].rows[n]; want.frame = ds::FrameToShow(movie, uint8_t(n), want.frame);
            for (unsigned b = 0; b < 7; ++b) {
                const auto prop = uint8_t(1u << b);         // marked-up text comes back in the library's own words: not compared
                if (prop == ds::Html || !(want.known & shownNow[i].rows[n].known & prop) || (partner.dirty[i][n] & prop) || !ds::Differs(shownNow[i].rows[n], want, prop)) continue;
                partner.dirty[i][n] |= prop; partner.fresh[i] = true; ++stats.healed;
            }
        }
    }
    bool any = false; for (unsigned n = 0; n < movie.count && !any; ++n) any = partner.dirty[i][n] != 0;
    if (!any || (!partner.fresh[i] && !Due(m.triedAt, kCheckMs, now))) return;                  // an element that is not in this frame is asked for again now and then
    partner.fresh[i] = false; m.triedAt = now | 1;
    auto& j = Fresh(i, s, &partner.values[i]); j.dirty = partner.dirty[i]; if (!Run(&WriteMovie, j)) return;
    if (twin::Active()) shownAt[i].Add(Digest(movie, partner.values[i]));
    m.applied += j.sets; stats.sets += j.sets; stats.missing += j.missing; if (j.framesSet) m.againAt = (now + 200) | 1;
}
// What this machine's own script asked of a keypad while it showed the partner's is done now, as the game does it, with none of this module's locks held (the UI's own is).
bool CallHeld(uint32_t s, const ds::HeldCall* const* call) {
    __try {
        const auto& c = **call; const auto& root = *reinterpret_cast<const gfx::Value*>(uintptr_t(Word(s + kRoot)));
        gfx::Value args[4], out; unsigned n = 0;
        for (const auto& a : c.args) args[n++] = a.kind == gfx::kString ? gfx::Text(a.text.c_str()) : a.kind == gfx::kBool ? gfx::Flag(a.number != 0) : gfx::Number(a.number);
        Prepare(s); gfx::Call(root, c.name.c_str(), args, n, out); gfx::Drop(out); return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Replay(unsigned i, uint32_t s) {
    std::vector<ds::HeldCall> calls;
    { Lock l; if (mirror[i].on || held[i].calls.empty()) return; calls.swap(held[i].calls); stats.replayed += uint32_t(calls.size()); }
    if (!Ready(s)) return;
    AIMP_INFO("device screens: %s gets what its own script asked meanwhile, %zu, last %s", ds::kMovies[i].name, calls.size(), calls.back().name.c_str());
    for (const auto& c : calls) { const auto* p = &c; if (!CallHeld(s, &p)) { Lock l; ++faults; return; } }
}
// Every call of the game into a movie (the library's own object interface, 1085500 +18): object, result, name, values.
uint32_t RootObject(unsigned i) { const auto s = screens[i].load(std::memory_order_relaxed), root = s ? Word(s + kRoot) : 0; return root ? Word(root + 8) : 0; }
void Find();
// The own Rewire map is asked something. true: it is not for the movie as it is (it is here for the partner's map).
bool MapCallMade(uint32_t object, const char* name, const gfx::Value* args, uint32_t count) {
    static uint32_t lookedAt = 0;
    if (RootObject(kRewire) != object) { const auto now = GetTickCount(); if (!Due(lookedAt, 500, now)) return false; lookedAt = now | 1; Find(); if (RootObject(kRewire) != object) return false; }
    const auto s = screens[kRewire].load(); if (forMirror.load(std::memory_order_relaxed) == s) return true;
    ds::MapOp o; o.fn = ds::MapFnOf(name); if (o.fn == ds::MapFn::None) return false;
    const bool early = usedMap.load(std::memory_order_relaxed) && o.fn != ds::MapFn::Load;
    unsigned n = 0, t = 0, k = 0;
    for (const char* want = ds::kMapCalls[unsigned(o.fn)].args; *want; ++want, ++k) {
        gfx::Value v; if (k >= count || !Copy(reinterpret_cast<uintptr_t>(args + k), &v, sizeof(v))) return early;
        if (*want == 's') { const auto* text = gfx::String(v); char copy[ds::kMapTextMost + 1]{}; if (!text) return false; for (size_t c = 0; c < ds::kMapTextMost && (copy[c] = char(Byte(reinterpret_cast<uintptr_t>(text) + c))); ++c) {} (t++ ? o.b : o.a) = copy; }
        else { double x = 0; if (!gfx::Numeric(v, x)) return false; if (*want == 'i') o.kind = int16_t(x); else o.n[n++] = float(x); }
    }
    Lock l; const auto movie = Word(s + kMovieAt);
    if (ownMap.movie != movie) { ownMap = {}; ownMap.movie = movie; ownSeen = {}; }
    if (o.fn == ds::MapFn::Load) { if (!ds::MapNameGood(o.a)) return false; ownMap.there = false; } else if (!ownMap.there) return early;
    if (ownMap.ops.Add(o)) ownMap.news.Add(o);
    return false;
}
void KeepCall(unsigned i, const char* name, const gfx::Value* args, uint32_t count) {
    ds::HeldCall c; c.name = name;
    for (uint32_t k = 0; k < count && k < 4; ++k) {
        gfx::Value v; if (!Copy(reinterpret_cast<uintptr_t>(args + k), &v, sizeof(v))) return;
        ds::Argument a; a.kind = uint8_t(v.type & gfx::kKind);
        if (const auto* text = gfx::String(v)) { for (uintptr_t at = reinterpret_cast<uintptr_t>(text); a.text.size() < 200 && Byte(at); ++at) a.text += char(Byte(at)); }
        else if (a.kind == gfx::kBool) a.number = (v.v.word & 0xFF) != 0;
        else if (!gfx::Numeric(v, a.number)) return;
        c.args.push_back(std::move(a));
    }
    Lock l; if (mirror[i].on) { held[i].Add(std::move(c)); ++stats.heldCalls; }
}
bool __fastcall Invoke(void* self, void* edx, uint32_t object, void* out, const char* name, const gfx::Value* args, uint32_t count, bool display) {
    if (!inMovie && name) {
        if (const auto bits = mirrored.load(std::memory_order_relaxed) & (1u << kKeypadDisplay | 1u << kKeypadKeys))
            for (const unsigned i : {kKeypadDisplay, kKeypadKeys}) if ((bits >> i & 1) && RootObject(i) == object) { KeepCall(i, name, args, count); return true; }
        if (name[0] == 'M' && !std::strncmp(name, "Map_", 4) && MapCallMade(object, name, args, count)) return true;
    }
    return originalInvoke(self, edx, object, out, name, args, count, display);
}
void Step(unsigned i, uint32_t s) {
    const auto ui = uintptr_t(Word(image + kUi)); if (!ui) return;
    UiSection section(ui); struct After { unsigned i; uint32_t s; ~After() { Replay(i, s); } } after{i, s}; Lock l;
    LARGE_INTEGER t0, t1, f; QueryPerformanceCounter(&t0);
    const auto now = GetTickCount(); const bool ready = Ready(s), wanted = Wanted(i, now) && (i != kRewire || rewireMovie.asked);
    if (mirror[i].on && (!ready || !wanted)) GiveBack(i, s, !live ? "nobody_here" : !partner.kind ? "partner_left_it" : ds::SameGlass(OwnUse(), partner.kind) ? "own_device" : "away");
    else if (ready && wanted) { Show(i, s, now); if (i == kRewire && mirror[i].on) ShowMap(s, now); }
    if (ready && own.kind && !mirror[i].on) Sample(i, s, now);
    QueryPerformanceCounter(&t1); QueryPerformanceFrequency(&f); const auto us = uint32_t((t1.QuadPart - t0.QuadPart) * 1000000 / f.QuadPart);
    ++stats.steps; stats.us += us; if (us > stats.worstUs) stats.worstUs = us;
}
// The own player takes a device of this kind now: at once, on the caller's thread.
void GiveWay(uint32_t use) {
    if (ours || inMovie || !mirrored.load(std::memory_order_relaxed)) return;
    const auto ui = uintptr_t(Word(image + kUi)); if (!ui) return;
    UiSection section(ui); struct After { ~After() { for (const unsigned i : {kKeypadDisplay, kKeypadKeys}) Replay(i, screens[i].load()); } } after; Lock l;
    holdUse = uint8_t(use); holdUntil = GetTickCount() + kOwnHoldMs;
    for (unsigned i = 0; i < ds::kMovieCount; ++i) if (mirror[i].on && ds::SameGlass(use, ds::kMovies[i].use)) { ++stats.yielded; GiveBack(i, screens[i].load(), "own_device"); }
}

// The hum of a box without power left: the movie begins it with its first frame (0 left until its rooms are known) and says so once. That call was cut off.
void Hum(uint32_t s) {
    const uint32_t call[4] = {s, 0, 0, 0};
    __try { reinterpret_cast<void(__cdecl*)(const uint32_t*)>(image + kRewireHum)(call); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// This machine's own player opens a Rewire box while its movie is here for the partner's: they get it as it came from the file, and our load is theirs.
bool HandOver() {
    const auto ui = uintptr_t(Word(image + kUi)); if (!ui) return false;
    UiSection section(ui); Lock l; const auto s = screens[kRewire].load(); bool there = false;
    if (rewireMovie.asked) {
        holdUse = ds::kMovies[kRewire].use; holdUntil = GetTickCount() + kOwnHoldMs;
        usedMap = mirrorMap.asked;
        if (mirror[kRewire].on) { ++stats.yielded; GiveBack(kRewire, s, "own_device"); }
        there = rewireMovie.HandOver(Ready(s)); stats.handed += there;
    }
    forMirror = 0;                               // not before: its frames call
    if (there) Hum(s);
    return there;
}

// The class's own work besides the movie: not for a mirrored one.
void Watched(UpdateFn original, void* self, void* edx, float dt) {
    if (const auto bits = mirrored.load(std::memory_order_relaxed)) {
        const int i = IndexOf(self);
        if (i >= 0 && (bits >> i & 1)) { reinterpret_cast<UpdateFn>(image + kUpdate)(self, edx, dt); return; }
    }
    original(self, edx, dt);
}
void __fastcall HackUpdate(void* self, void* edx, float dt) { Watched(originalHack, self, edx, dt); }
void __fastcall TerminalUpdate(void* self, void* edx, float dt) { Watched(originalTerminal, self, edx, dt); }
void __fastcall ReactionUpdate(void* self, void* edx, float dt) { Watched(originalReaction, self, edx, dt); }
void __fastcall RewireUpdate(void* self, void* edx, float dt) {
    const auto held = forMirror.load(std::memory_order_relaxed);
    if (held && held == uint32_t(reinterpret_cast<uintptr_t>(self))) reinterpret_cast<UpdateFn>(image + kUpdate)(self, edx, dt); else originalRewire(self, edx, dt);
}
// Every call of a movie into the game (its ExternalInterface) passes here: movie, what it calls, with what. The Rewire movie calls from its own frames and every frame (sounds, a
// light in the level, "the box is shut", the keys it wants): none of it as long as it is here only for the mirror. What it only asks for it is told.
void __fastcall CallOut(void* self, void* edx, uint32_t movie, const char* name, const void* args, uint32_t count) {
    const auto held = forMirror.load(std::memory_order_relaxed);
    if (held && movie && Word(held + kMovieAt) == movie && !(name && !std::strcmp(name, "callback_get_power_in_resevoir"))) { callsCut.fetch_add(1, std::memory_order_relaxed); return; }
    if (const auto bits = mirrored.load(std::memory_order_relaxed) & (1u << kKeypadDisplay | 1u << kKeypadKeys)) for (const unsigned i : {kKeypadDisplay, kKeypadKeys})
        if ((bits >> i & 1) && movie && Word(screens[i].load() + kMovieAt) == movie) { callsCut.fetch_add(1, std::memory_order_relaxed); return; }
    if (name && !inMovie && !std::strcmp(name, "Map_Load_Completed")) {      // from here on what is asked of the map counts; the game answers this call with the first of it
        Lock l; if (movie && ownMap.movie == movie) { ownMap.there = true; usedMap = false; } }
    originalCallOut(self, edx, movie, name, args, count);
}
void __fastcall Update(void* self, void* edx, float dt) {
    originalUpdate(self, edx, dt);
    const Idle idle;
    if (!armed.load(std::memory_order_relaxed) || !busy.load(std::memory_order_relaxed)) return;
    if (const int i = IndexOf(self); i >= 0) Step(unsigned(i), uint32_t(reinterpret_cast<uintptr_t>(self)));
}
void __fastcall Load(void* self, void* edx, const char* name) {
    if (!ours && name && !std::strcmp(name, ds::kMovies[kRewire].name) && HandOver()) return;
    if (!ours && name && mirrored.load(std::memory_order_relaxed)) for (const auto& m : ds::kMovies) if (m.load && m.use != ds::kKeypad && !std::strcmp(name, m.name)) GiveWay(m.use);       // a keypad's come when somebody is near
    originalLoad(self, edx, name);
}
void __fastcall Enter(void* self, void* edx, uint32_t use) { if (ds::Followed(use) || use == 7) GiveWay(use); originalEnter(self, edx, use); }

bool Near(bool was) {
    FullPlayerNativeContext c; if (!FullPlayerCopyContext(c, true)) return false;
    float a[3]{}, b[3]{}; const auto mine = npc_position_native::NativePlayer(image, Read);
    if (!mine || !Copy(mine + 0x70, a, sizeof(a)) || !Copy(c.body + 0x70, b, sizeof(b))) return false;
    const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return std::sqrt(x * x + y * y + z * z) <= (was ? kNearM : kNearerM);
}
void Find() {                                // the registry's list read without its lock on the game thread, as running_screens.cpp
    const auto ui = Word(image + kUi), list = ui ? Word(ui + 0x38) : 0, count = ui ? Word(ui + 0x3C) : 0;
    uint32_t found[ds::kMovieCount]{};
    for (uint32_t k = 0; list && k < count && k < 128; ++k) {
        const auto s = Word(list + 4 * k); char name[32]{};
        if (!s || !Copy(Word(s + kNameAt), name, sizeof(name) - 1)) continue;
        for (unsigned i = 0; i < ds::kMovieCount; ++i) if (!std::strcmp(name, ds::kMovies[i].name)) found[i] = s;
    }
    for (unsigned i = 0; i < ds::kMovieCount; ++i) if (screens[i].load() != found[i]) { mirrored.fetch_and(~(1u << i)); { Lock l; mirror[i] = {}; held[i].calls.clear(); if (i == kRewire) { rewireMovie = {}; forMirror = 0; mirrorMap = {}; ownMap = {}; } else if (i == kTerminal) partnersTerminal = false; } screens[i] = found[i]; }
}
bool Asked() { bool any = rewireMovie.asked || rewireMovie.owed || partnersTerminal.load(); for (const auto& m : mirror) any |= m.on || m.asked; return any; }       // lock held
void AskGame(uintptr_t ui, const char* name, bool in) {
    __try { if (in) originalLoad(reinterpret_cast<void*>(ui), nullptr, name); else reinterpret_cast<NameFn>(image + kUnload)(reinterpret_cast<void*>(ui), nullptr, name); }
    __except (EXCEPTION_EXECUTE_HANDLER) {}
}
void Ask(unsigned i, bool in) { const auto ui = uintptr_t(Word(image + kUi)); if (!ui) return; ours = true; AskGame(ui, ds::kMovies[i].name, in); ours = false; }
bool Hook(uint32_t at, const uint8_t* bytes, size_t n, void* detour, void** original) {
    uint8_t now[16]{};
    if (!Copy(image + at, now, n) || std::memcmp(now, bytes, n)) { AIMP_WARN("device screens: retail code at %06X not recognised; the partner's screens stay as they were", at); return false; }
    return HookFunction(reinterpret_cast<void*>(image + at), detour, original);
}
}  // namespace

void DeviceScreensInstall(uintptr_t base) {
    if (installed.load() || image || !base || !Config::Get().remoteDeviceScreens) return;
    image = base;
    const uint8_t update[] = {0x56, 0x8B, 0xF1, 0x80, 0x7E, 0x29, 0x00, 0x0F, 0x85}, hack[] = {0xF3, 0x0F, 0x10, 0x44, 0x24, 0x04, 0x83, 0xEC, 0x0C, 0x53},
        terminal[] = {0x56, 0x6A, 0x00, 0x8B, 0xF1, 0xE8}, reaction[] = {0x56, 0x8B, 0xF1, 0x80, 0x7E, 0x0C, 0x00}, load[] = {0x6A, 0xFF, 0x68},
        rewire[] = {0xF3, 0x0F, 0x10, 0x44, 0x24, 0x04, 0x83, 0xEC, 0x18, 0x53}, call[] = {0x83, 0xEC, 0x10, 0x83, 0x79, 0x0C, 0x00, 0x57},
        enter[] = {0x8B, 0x44, 0x24, 0x04, 0x89, 0x81, 0x84, 0x70, 0x02, 0x00}, invoke[] = {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x7C, 0x8B, 0x41, 0x04};
    const uint8_t create[] = {0x55, 0x8B, 0xEC, 0x8B, 0x49, 0x0C, 0x8B, 0x01, 0x8B, 0x80, 0xB8}; uint8_t has[sizeof(create)]{};
    if (!Copy(base + kCreate, has, sizeof(has)) || std::memcmp(has, create, sizeof(has))) { AIMP_WARN("device screens: retail code at %06X not recognised", kCreate); return; }
    const uint8_t hum[] = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x89, 0x98}; uint8_t now[sizeof(hum)]{};
    if (!Copy(base + kRewireHum + 6, now, sizeof(now)) || std::memcmp(now, hum, sizeof(now))) { AIMP_WARN("device screens: retail code at %06X not recognised", kRewireHum); return; }
    uint8_t unload[3]{};
    if (!Copy(base + kUnload, unload, 3) || std::memcmp(unload, load, 3)) { AIMP_WARN("device screens: retail code at %06X not recognised", kUnload); return; }
    installed = Hook(kUpdate, update, sizeof(update), reinterpret_cast<void*>(&Update), reinterpret_cast<void**>(&originalUpdate)) &&
        Hook(kHackUpdate, hack, sizeof(hack), reinterpret_cast<void*>(&HackUpdate), reinterpret_cast<void**>(&originalHack)) &&
        Hook(kTerminalUpdate, terminal, sizeof(terminal), reinterpret_cast<void*>(&TerminalUpdate), reinterpret_cast<void**>(&originalTerminal)) &&
        Hook(kReactionUpdate, reaction, sizeof(reaction), reinterpret_cast<void*>(&ReactionUpdate), reinterpret_cast<void**>(&originalReaction)) &&
        Hook(kRewireUpdate, rewire, sizeof(rewire), reinterpret_cast<void*>(&RewireUpdate), reinterpret_cast<void**>(&originalRewire)) &&
        Hook(kCallOut, call, sizeof(call), reinterpret_cast<void*>(&CallOut), reinterpret_cast<void**>(&originalCallOut)) &&
        Hook(kInvoke, invoke, sizeof(invoke), reinterpret_cast<void*>(&Invoke), reinterpret_cast<void**>(&originalInvoke)) &&
        Hook(kLoad, load, sizeof(load), reinterpret_cast<void*>(&Load), reinterpret_cast<void**>(&originalLoad)) &&
        Hook(kEnter, enter, sizeof(enter), reinterpret_cast<void*>(&Enter), reinterpret_cast<void**>(&originalEnter));
    if (installed) AIMP_INFO("device screens: the partner's device shows what they see (movie update 44AA30, load 40FE60, use 3764F0)");
}
void DeviceScreensOutput(uintptr_t base, uintptr_t entity, uint32_t key) {
    if (key != kShown || ours || inMovie || !entity || base != image || !armed.load(std::memory_order_relaxed)) return;
    const auto leaf = Word(entity + 0xC); if (leaf != kEntered && leaf != kIdle) return;
    entity_path::Path path; uint32_t pair[2]{};
    if (!entity_path::Capture(entity, Read, path) || path.count < 3 || !trigger_policy::PathPair(path.ids.data(), path.count, pair)) return;
    Lock l; if (leaf == kEntered) own.glass = pair[1]; else if (own.glass == pair[1]) own.glass = 0;
}
bool DeviceScreensPartnersTerminal() {
    if (!partnersTerminal.load(std::memory_order_relaxed) || OwnUse() == ds::kMovies[kTerminal].use) return false;
    aimsKept.fetch_add(1, std::memory_order_relaxed); return true;
}
void DeviceScreensReset() { Lock l; peerCount = 0; live = false; outbox.clear(); partner.kind = 0; partner.use = partner.ended = 0; own.kind = 0; }
void DeviceScreensTick(uint64_t authority, const uint64_t* admitted, unsigned count, bool gameplay) {
    if (!installed.load()) return;
    const Idle idle; if (idle.on) ++idleFrames;
    const auto self = SteamTransport::Get().SelfSteamId();
    std::vector<Bytes> send; uint64_t to[std::size(peers)]{}; unsigned n = 0; const auto now = GetTickCount();
    {
        Lock l; uint64_t before[std::size(peers)]; std::memcpy(before, peers, sizeof(before)); const auto had = peerCount; peerCount = 0;
        if (authority && self && gameplay) {
            if (authority != self) peers[peerCount++] = authority;
            else for (unsigned i = 0; i < count && peerCount < std::size(peers); ++i) if (admitted && admitted[i] && admitted[i] != self) peers[peerCount++] = admitted[i];
        }
        live = peerCount != 0;
        armed = (live && faults < kGiveUpFaults) || mirrored.load() || glassOn || Asked();       // what is still here is given back first
        if (peerCount != had || std::memcmp(before, peers, sizeof(uint64_t) * peerCount)) for (auto& all : own.all) all = true;        // somebody has come: they get it all
        if (!live) partner.kind = own.kind = 0;
        if (partner.kind && now - partner.at > ds::kSilentMs) {
            AIMP_INFO("device screens: nothing more of the partner's use %u: over", partner.use); partner.ended = partner.use; partner.kind = 0; }
        if (live) Follow(now); else outbox.clear();
        if (own.kind && outbox.empty() && Due(own.at, ds::kAliveMs, now)) { ds::Header h; h.use = own.use; h.glass = own.kind == 6 ? own.glass : 0; h.movie = FirstMovie(own.kind); Queue(h); }
        if (!outbox.empty()) own.at = now | 1;
        send.swap(outbox); n = peerCount; std::memcpy(to, peers, sizeof(to));
    }
    uint32_t sent = 0, bytes = 0, failed = 0;
    for (const auto& o : send) for (unsigned i = 0; i < n; ++i) {
        if (SteamTransport::Get().Send(to[i], o.data(), uint32_t(o.size()), P2PSend::Reliable)) { ++sent; bytes += uint32_t(o.size()); } else ++failed; }
    if (sent || failed) { Lock l; stats.sent += sent; stats.bytes += bytes; stats.sendFailed += failed; }
}
bool DeviceScreensReceive(uint64_t, const uint8_t* data, unsigned size) {
    uint32_t magic = 0; if (!data || size < 4) return false;
    std::memcpy(&magic, data, 4); if (magic != ds::Magic) return false;
    ds::Header h; Lock l;
    if (!installed.load() || !ds::GetHeader(data, size, h)) { ++stats.rejected; return true; }
    ++stats.heard;
    if (h.kind == ds::Kind::End) { partner.ended = h.use; if (partner.use == h.use) partner.kind = 0; return true; }
    if (h.use == partner.ended) return true;
    const auto kind = ds::kMovies[h.movie].use;
    if (partner.use != h.use || partner.kind != kind) {
        for (unsigned i = 0; i < ds::kMovieCount; ++i) { partner.values[i].Clear(); partner.any[i] = false; partner.open[i] = 0; std::memset(partner.dirty[i], 0, sizeof(partner.dirty[i])); }
        partnerMap = {}; partner.use = h.use; partner.kind = kind; busy = true; AIMP_INFO("device screens: the partner is at a device (%u), use %u", kind, h.use);
    }
    partner.glass = h.glass; partner.at = GetTickCount();
    if (size == ds::kHeader) return true;
    if (h.kind == ds::Kind::Map) {
        std::vector<ds::MapOp> ops; if (!ds::DecodeMap(data, size, ops)) { ++stats.rejected; return true; }
        for (const auto& o : ops) {
            if (o.fn != ds::MapFn::Load && !partnerMap.ops.HasMap()) continue;
            if (!partnerMap.ops.Add(o)) continue;
            ++stats.mapHeard; if (o.fn == ds::MapFn::Load) { partnerMap.reload = true; partnerMap.news.ops.clear(); } else partnerMap.news.Add(o); }
        return true;
    }
    if (!ds::DecodeChanges(data, size, h, partner.values[h.movie], partner.dirty[h.movie], partner.open[h.movie])) { ++stats.rejected; return true; }
    partner.any[h.movie] = partner.fresh[h.movie] = true; return true;
}
void DeviceScreensPhase(uintptr_t base, void* manager, unsigned mode) {
    if (mode == 1 || mode == 2 || !base || base != image) return;
    { const Idle idle; if (!armed.load() || !busy.load()) return; }
    static uint32_t foundAt = 0, nearAt = 0; const auto now = GetTickCount();
    if (Due(foundAt, kFindMs, now)) { foundAt = now | 1; Find(); }
    if (Due(nearAt, 200, now)) { nearAt = now | 1; bool was; { Lock l; was = isNear; } const bool is = Near(was); Lock l; isNear = is; }
    // The movies that are there only while somebody uses them.
    for (unsigned i = 0; i < ds::kMovieCount; ++i) {
        if (!ds::kMovies[i].load || !screens[i].load()) continue;
        int todo = 0; const bool ready = Ready(screens[i].load());
        if (i == kRewire) {
            Lock l; const auto s = screens[i].load(); const bool loaded = Byte(s + kLoaded) != 0;
            const auto next = rewireMovie.Step(Wanted(i, now) || mirror[i].on, loaded, ds::SameGlass(OwnUse(), ds::kMovies[i].use) || Holds(ds::kMovies[i].use, now), now);
            if (next == ds::OnceMovie::Do::Load) { todo = 1; ++stats.loads; forMirror = s; }
            else if (next == ds::OnceMovie::Do::Unload) { todo = -1; ++stats.unloads; }
            else if (!rewireMovie.asked && !loaded) forMirror = 0;
        } else {
            Lock l; auto& m = mirror[i]; const bool want = Wanted(i, now), late = now - m.askedAt > 10000;
            if (want && !m.asked && (ds::kMovies[i].use != ds::kKeypad || !ready)) { m.asked = true; m.askedAt = now; todo = 1; ++stats.loads; }
            else if (want && !m.on && !ready && late) m.asked = false;               // the game has given it back meanwhile
            else if (!want && m.asked && !m.on && !ds::SameGlass(OwnUse(), ds::kMovies[i].use) && !Holds(ds::kMovies[i].use, now)) {
                if (ready) { m.asked = false; todo = -1; ++stats.unloads; } else if (late) m.asked = false; }
            if (i == kTerminal) {                // before the movie is asked for, and until it is gone (it still runs for a moment after)
                const auto s = screens[i].load();
                partnersTerminal = ds::PartnersAlone(partnersTerminal.load(), m.asked || m.on, OwnUse() == ds::kMovies[i].use, Byte(s + kActive) && Byte(s + kLoaded)); }
        }
        if (todo) Ask(i, todo > 0);
    }
    {
        Lock l; const bool left = own.kind || partner.kind || mirrored.load() || glassOn || Asked() || forMirror.load();
        if (!left) { busy = false; return; }
    }
    // The partner's terminal: its own display changes from the waiting page to the movie, and back.
    uint32_t want = 0, is = 0;
    { Lock l; want = mirror[kTerminal].on && mirror[kTerminal].applied ? partner.glass : 0; is = glassOn; if (want == is || !Due(glassTriedAt, 500, now)) return; glassTriedAt = now | 1; }
    auto* section = reinterpret_cast<CRITICAL_SECTION*>(base + kSection); EnterCriticalSection(section);
    if (Word(base + kManager) == uint32_t(reinterpret_cast<uintptr_t>(manager))) {
        const auto parent = is ? is : want;
        ours = true; const char* why = BeatRelayCallPin(manager, is ? kIdle : kEntered, parent, kTrigger); ours = false;
        Lock l; glassOn = is || why ? 0 : want; ++stats.glass; stats.glassSaid = why ? why : is ? "idle" : "entered"; if (is) glassTriedAt = 0;
        AIMP_INFO("device screens: the partner's terminal %08X %s%s%s", parent, is ? "waits again" : "shows the pages", why ? ": " : "", why ? why : "");
    }
    LeaveCriticalSection(section);
}
namespace {
void Describe(std::string& out, const char* name, const ds::Values* values, bool asShown) {
    out += ",\""; out += name; out += "\":{"; bool first = true; char t[48];
    for (unsigned i = 0; i < ds::kMovieCount; ++i) {
        const auto& m = ds::kMovies[i]; bool any = false;
        for (unsigned n = 0; n < m.count && !any; ++n) any = values[i].rows[n].known != 0;
        if (!any) continue;
        out += first ? "\"" : ",\""; first = false; out += m.name; out += "\":\"";
        for (unsigned n = 0; n < m.count; ++n) {
            const auto& r = values[i].rows[n];
            const auto put = [&](char c, int v) { std::snprintf(t, sizeof(t), "%u%c%d ", n, c, v); out += t; };
            if (r.known & ds::Frame) put('f', asShown ? ds::FrameToShow(m, uint8_t(n), r.frame) : r.frame);
            if (r.known & ds::Visible) put('v', r.visible);
            if (r.known & ds::Rotation) put('r', r.rotation);
            if (r.known & ds::Y) put('y', r.y);
            if (r.known & ds::Width) put('w', r.width);
            if (r.known & ds::Text) { uint32_t x = 2166136261u; for (const char c : r.text) x = (x ^ uint8_t(c)) * 16777619u; put('t', int(x)); }
        }
        out += "\"";
    }
    out += "}";
}
}  // namespace
std::string DeviceScreensJson() {
    const auto use = image ? OwnUse() : 0; Lock l; const auto now = GetTickCount(); char out[1400];
    std::snprintf(out, sizeof(out), "{\"enabled\":%s,\"installed\":%s,\"live\":%s,\"near\":%s,\"use\":%u,\"own\":%u,\"ownUse\":%u,\"ownGlass\":\"%08X\",\"partner\":%u,\"partnerUse\":%u,\"partnerGlass\":\"%08X\",\"partnerAgeMs\":%u,"
        "\"mirrored\":%u,\"glassOn\":\"%08X\",\"glassSaid\":\"%s\",\"uses\":%u,\"sent\":%u,\"bytes\":%u,\"heard\":%u,\"rejected\":%u,\"sendFailed\":%u,\"begun\":%u,\"ended\":%u,\"sets\":%u,\"healed\":%u,\"missing\":%u,"
        "\"yielded\":%u,\"loads\":%u,\"unloads\":%u,\"handed\":%u,\"forMirror\":%s,\"callsCut\":%u,\"busy\":%s,\"steps\":%u,\"us\":%llu,\"worstUs\":%u,\"faults\":%u,\"partnersTerminal\":%s,\"aimsKept\":%u,\"last\":\"%s\"",
        Config::Get().remoteDeviceScreens ? "true" : "false", installed.load() ? "true" : "false", live ? "true" : "false", isNear ? "true" : "false", use, own.kind, own.use, own.glass, partner.kind, partner.use,
        partner.glass, partner.kind ? now - partner.at : 0, mirrored.load(), glassOn, stats.glassSaid, stats.uses, stats.sent, stats.bytes, stats.heard, stats.rejected, stats.sendFailed, stats.begun, stats.ended, stats.sets,
        stats.healed, stats.missing, stats.yielded, stats.loads, stats.unloads, stats.handed, forMirror.load() ? "true" : "false", callsCut.load(), busy.load() ? "true" : "false", stats.steps, static_cast<unsigned long long>(stats.us), stats.worstUs, faults,
        partnersTerminal.load() ? "true" : "false", aimsKept.load(), stats.last);
    std::string json(out);
    std::snprintf(out, sizeof(out), ",\"keypad\":{\"on\":%s,\"kept\":%u,\"replayed\":%u},\"map\":{\"on\":%s,\"own\":%zu,\"told\":%u,\"heard\":%u,\"partner\":%zu,\"asked\":%s,\"there\":%s,\"loads\":%u,\"loadMs\":%u,\"cleared\":%u,\"left\":%u}",
        KeypadOn() ? "true" : "false", stats.heldCalls, stats.replayed, MapOn() ? "true" : "false", ownMap.ops.ops.size(), stats.mapTold, stats.mapHeard, partnerMap.ops.ops.size(), mirrorMap.asked ? "true" : "false",
        mirrorMap.there ? "true" : "false", stats.mapLoads, stats.mapMs, stats.mapCleared, stats.mapLeft); json += out;
    if (twin::Active()) for (const auto* m : {&ownSeen, &mirrorSeen}) {
        std::snprintf(out, sizeof(out), ",\"%s\":{\"name\":\"%s\",\"any\":%s,\"children\":%u,\"unnamed\":%u,\"shown\":%u,\"lit\":%u,\"systems\":%u,\"chosen\":%d,\"x\":%d,\"y\":%d,\"zoom\":%d,\"hash\":\"%08X\"}",
            m == &ownSeen ? "ownMap" : "mirrorMap", m->name, m->any ? "true" : "false", m->children, m->unnamed, m->shown, m->lit, m->systems, m->chosen, m->x, m->y, m->zoom, m->hash); json += out; }
    if (twin::Active()) { Describe(json, "ownShows", ownNow, false); Describe(json, "partnerShows", partner.values, true); Describe(json, "mirrorShows", shownNow, false); }
    if (twin::Active()) for (const auto* marks : {toldAt, shownAt}) {
        json += marks == toldAt ? ",\"toldAt\":{" : ",\"shownAt\":{"; bool first = true;
        for (unsigned i = 0; i <= ds::kMovieCount; ++i) if (const auto& m = marks[i]; m.count) {
            json += first ? "\"" : ",\""; first = false; json += i < ds::kMovieCount ? ds::kMovies[i].name : "map"; json += "\":\"";
            for (uint32_t k = m.count > 16 ? m.count - 16 : 0; k < m.count; ++k) { std::snprintf(out, sizeof(out), "%08X:%u ", m.last[k % 16].what, m.last[k % 16].at); json += out; }
            json += "\""; }
        json += "}"; }
    if (twin::Active()) {
        LARGE_INTEGER f; QueryPerformanceFrequency(&f); const auto frames = idleFrames.load();
        std::snprintf(out, sizeof(out), ",\"idleFrames\":%u,\"idleUsPerFrame\":%.3f", frames, frames ? double(idleTicks.load()) * 1e6 / double(f.QuadPart) / frames : 0.0); json += out; }
    return json + "}";
}
}  // namespace aimp
